#include "Persistence/ProjectFile.hpp"
#include "VSC/VscSession.hpp"
#include "Serialization/GraphJson.hpp"
#include <boost/version.hpp>
#include <cerrno>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <system_error>
#include <unistd.h>

namespace fuse {
namespace json = boost::json;
namespace fs = std::filesystem;

static ActorSnapshot decode(const json::object& item) {
    const auto& idValue = item.at("id");
    const Actor actor{idValue.to_number<ActorId>()};
    VisibilityComponent visibility;
    if (const auto* value = item.if_contains("visible")) visibility.visible = value->as_bool();
    const auto& typeValue = item.at("type");
    const auto& type = typeValue.as_string();
    if (type == "cube") return {actor, Cube{}, visibility};
    if (type == "sphere") return {actor, Sphere{}, visibility};
    if (type == "triangular_pyramid") return {actor, TriangularPyramid{}, visibility};
    throw std::runtime_error("Unknown actor type.");
}

World loadWorld(const fs::path& path, const GraphMetadata* metadata, VscSession* session) {
    std::ifstream input(path, std::ios::binary);
    if (!input) throw std::runtime_error("Cannot open the project file.");
    std::ostringstream buffer;
    buffer << input.rdbuf();
    if (input.bad() || !buffer) throw std::runtime_error("Cannot read the project file.");
    const auto bytes = buffer.str();
    json::parse_options options;
#if BOOST_VERSION >= 108300
    options.numbers = json::number_precision::precise;
#endif
    const auto document = json::parse(bytes, {}, options);
    const int version = document.at("version").to_number<int>();
    if (version != 1 && version != 2 && version != 3 && version != 4)
        throw std::runtime_error("Unsupported project file version.");
    World::Actors actors;
    const auto& world = document.at("world");
    const auto& actorValues = world.at("actors");
    for (const auto& value : actorValues.as_array()) {
        const auto& item = value.as_object();
        auto actor = decode(item);
        const auto result = actors.emplace(actor.actor.id, actor);
        if (!result.second)
            throw std::runtime_error("Duplicate actor ID in project.");
    }
    GraphDocument graph = emptyGraph();
    if (version >= 3) {
        const auto& value = world.at("graph").as_object();
        if (value != graphJson::encode(*graph)) {
            if (session && !metadata)
                throw std::runtime_error("VSC metadata is unavailable. Retry VSC initialization before opening a graph.");
            VscSession fallback;
            auto& vsc = session ? *session : fallback;
            graph = version == 3 ? vsc.migrateGraphDocument(graphJson::decodeValue(value)) : graphJson::decode(value);
            if (metadata) validateGraph(*metadata, *graph);
            else validateGraph(vsc.prepare(), *graph);
        }
    }
    return World(std::move(actors), std::move(graph));
}

static json::object encode(const ActorSnapshot& actor) {
    json::object item{{"id", actor.actor.id}, {"visible", actor.visibility.visible}};
    if (std::holds_alternative<Cube>(actor.data)) item["type"] = "cube";
    else if (std::holds_alternative<Sphere>(actor.data)) item["type"] = "sphere";
    else item["type"] = "triangular_pyramid";
    return item;
}

static void fileError(const char* action) {
    throw std::system_error(errno, std::generic_category(), action);
}

void writeWorld(const fs::path& path, const World& world, SaveMode mode) {
    if (path.filename().empty()) throw std::runtime_error("Choose a project filename.");
    json::array actors;
    for (const auto& item : world.actors()) {
        auto encoded = encode(item.second);
        actors.push_back(std::move(encoded));
    }

    json::object worldObject{{"actors", std::move(actors)}, {"graph", graphJson::encode(*world.graph())}};
    json::object root{{"version", 4}, {"world", std::move(worldObject)}};
    auto bytes = json::serialize(root) + "\n";

    // Publish a fully written sibling file. link() makes new-project creation
    // exclusive even if another process creates the destination concurrently.
    const auto temporaryPath = path.parent_path() / ".fuse-XXXXXX";
    auto temp = temporaryPath.string();
    int fd = ::mkstemp(temp.data());
    if (fd < 0) fileError("Cannot create temporary project file");
    try {
        std::size_t offset = 0;
        while (offset < bytes.size()) {
            auto count = ::write(fd, bytes.data() + offset, bytes.size() - offset);
            if (count < 0 && errno == EINTR) continue;
            if (count <= 0) fileError("Cannot write project");
            offset += static_cast<std::size_t>(count);
        }
        if (::fsync(fd) < 0) fileError("Cannot flush project");
        int result = ::close(fd);
        fd = -1;
        if (result < 0) fileError("Cannot close project");
        if (mode == SaveMode::Create) {
            if (::link(temp.c_str(), path.c_str()) < 0) fileError("Cannot create project");
            ::unlink(temp.c_str());
        } else if (::rename(temp.c_str(), path.c_str()) < 0) fileError("Cannot save project");
    } catch (...) {
        if (fd >= 0) ::close(fd);
        ::unlink(temp.c_str());
        throw;
    }
}
}
