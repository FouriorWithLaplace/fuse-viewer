#include "VSC/VscSession.hpp"
#include <array>
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>

namespace fuse {
void VscSession::start() {
    int channel[2];
    if (::socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, channel) < 0)
        throw std::runtime_error("Cannot open local VSC communication channel.");
    const char* interpreter = std::getenv("FUSE_VSC_PYTHON");
    if (!interpreter || !*interpreter) interpreter = FUSE_VSC_PYTHON;
    pid_ = ::fork();
    if (pid_ == 0) {
        ::close(channel[0]);
        if (::dup2(channel[1], STDIN_FILENO) < 0 || ::dup2(channel[1], STDOUT_FILENO) < 0)
            ::_exit(126);
        ::close(channel[1]);
        ::execlp(interpreter, interpreter, "-B", FUSE_VSC_WORKER, static_cast<char*>(nullptr));
        ::_exit(127);
    }
    ::close(channel[1]);
    if (pid_ < 0) {
        ::close(channel[0]);
        throw std::runtime_error("Cannot start local VSC interpreter.");
    }
    socket_ = channel[0];
}

void VscSession::stop() {
    if (socket_ >= 0) ::close(socket_);
    socket_ = -1;
    if (pid_ > 0) {
        while (::waitpid(pid_, nullptr, 0) < 0 && errno == EINTR) {}
    }
    pid_ = -1;
}
VscSession::~VscSession() { stop(); }

namespace {
using Fields = PinValue::Fields;
using Array = PinValue::Array;
const Fields& fields(const PinValue& v) { return std::get<Fields>(v.data); }
const Array& array(const PinValue& v) { return std::get<Array>(v.data); }
const std::string& string(const PinValue& v) { return std::get<std::string>(v.data); }
NodeId id(const PinValue& v) {
    if (const auto* n = std::get_if<std::uint64_t>(&v.data)) return *n;
    return static_cast<NodeId>(std::get<std::int64_t>(v.data));
}

template<class T> void writeBits(std::string& bytes, T n) {
    for (std::size_t i = 0; i < sizeof(T); ++i) bytes.push_back(static_cast<char>(n >> (8 * i)));
}
void writeSize(std::string& bytes, std::size_t size) {
    if (size > UINT32_MAX) throw std::length_error("VSC message too large");
    writeBits(bytes, static_cast<std::uint32_t>(size));
}
void encode(std::string& bytes, const PinValue& value) {
    std::visit([&](const auto& item) {
        using T = std::decay_t<decltype(item)>;
        if constexpr (std::is_same_v<T, std::monostate>) bytes += 'n';
        else if constexpr (std::is_same_v<T, bool>) bytes += item ? 't' : 'f';
        else if constexpr (std::is_integral_v<T>) {
            bytes += std::is_signed_v<T> ? 'i' : 'u';
            writeBits(bytes, static_cast<std::uint64_t>(item));
        } else if constexpr (std::is_same_v<T, double>) {
            bytes += 'd';
            std::uint64_t bits;
            static_assert(sizeof bits == sizeof item);
            std::memcpy(&bits, &item, sizeof bits);
            writeBits(bytes, bits);
        } else if constexpr (std::is_same_v<T, std::string>) {
            bytes += 's'; writeSize(bytes, item.size()); bytes += item;
        } else if constexpr (std::is_same_v<T, Array>) {
            bytes += 'a'; writeSize(bytes, item.size());
            for (const auto& v : item) encode(bytes, v);
        } else {
            bytes += 'o'; writeSize(bytes, item.size());
            for (const auto& [key, v] : item) { encode(bytes, key); encode(bytes, v); }
        }
    }, value.data);
}
struct WorkerStopped : std::runtime_error { using std::runtime_error::runtime_error; };
class Reader {
public:
    explicit Reader(int fd) : fd_(fd) {}
    PinValue value() {
        switch (byte()) {
        case 'n': return {};
        case 't': return true;
        case 'f': return false;
        case 'i': {
            const auto bits = integer(8);
            std::int64_t n;
            std::memcpy(&n, &bits, sizeof n);
            return n;
        }
        case 'u': return integer(8);
        case 'd': {
            const auto bits = integer(8);
            double n;
            std::memcpy(&n, &bits, sizeof n);
            return n;
        }
        case 's': {
            std::string s(integer(4), '\0');
            for (auto& c : s) c = static_cast<char>(byte());
            return s;
        }
        case 'a': {
            Array items;
            const auto size = integer(4);
            items.reserve(size);
            for (std::uint64_t i = 0; i < size; ++i) items.push_back(value());
            return items;
        }
        case 'o': {
            Fields items;
            const auto size = integer(4);
            for (std::uint64_t i = 0; i < size; ++i) {
                auto key = std::get<std::string>(value().data);
                items.emplace(std::move(key), value());
            }
            return items;
        }
        default: throw WorkerStopped("Invalid VSC response");
        }
    }
private:
    unsigned char byte() {
        if (cursor_ == end_) {
            ssize_t received;
            do { received = ::recv(fd_, buffer_.data(), buffer_.size(), 0); }
            while (received < 0 && errno == EINTR);
            if (received <= 0) throw WorkerStopped("VSC worker stopped. Check FUSE_VSC_PYTHON and Python dependencies.");
            cursor_ = 0; end_ = static_cast<std::size_t>(received);
        }
        return buffer_[cursor_++];
    }
    std::uint64_t integer(unsigned size) {
        std::uint64_t value = 0;
        for (unsigned i = 0; i < size; ++i) value |= std::uint64_t(byte()) << (i * 8);
        return value;
    }
    int fd_;
    std::array<unsigned char, 32768> buffer_;
    std::size_t cursor_ = 0, end_ = 0;
};

Pins decodePins(const PinValue& value) {
    Pins pins;
    for (const auto& [key, value] : fields(value)) {
        const auto& pin = fields(value);
        auto type = PinType::Number;
        while (string(pin.at("type")) != name(type)) {
            if (type == PinType::BooleanMatrix) throw std::invalid_argument("Unknown VSC pin type");
            type = static_cast<PinType>(static_cast<int>(type) + 1);
        }
        pins.emplace(key, PinDescriptor{type, string(pin.at("unit")), string(pin.at("quantity")), string(pin.at("description"))});
    }
    return pins;
}
PinEndpoint endpoint(const PinValue& value) {
    const auto& a = array(value);
    return {id(a.at(0)), string(a.at(1))};
}
GraphDocument decodeDocument(const PinValue& value) {
    const auto& doc = fields(value);
    NodeGraph graph;
    for (const auto& item : array(doc.at("nodes"))) {
        const auto& n = fields(item);
        const auto& p = array(n.at("position"));
        NodePorts ports;
        if (auto port = n.find("ports"); port != n.end()) {
            for (const auto& [direction, value] : fields(port->second)) {
                if (direction == "input") ports.inputs = decodePins(value);
                else if (direction == "output") ports.outputs = decodePins(value);
                else throw std::invalid_argument("Unknown pin direction");
            }
        }
        graph.nodes.push_back({id(n.at("id")), nodeKind(string(n.at("kind"))), configuration(string(n.at("config"))),
            string(n.at("preset")), id(n.at("parent")), {p.at(0).number(), p.at(1).number()}, fields(n.at("values")), std::move(ports)});
        if (auto title = n.find("name"); title != n.end()) graph.nodes.back().label = string(title->second);
    }
    for (const auto& item : array(doc.at("links"))) {
        const auto& link = fields(item);
        graph.links.push_back({endpoint(link.at("from")), endpoint(link.at("to")),
                               link.count("fallback") && std::get<bool>(link.at("fallback").data),
                               link.count("auto_match") && std::get<bool>(link.at("auto_match").data)});
    }
    for (const auto& item : array(doc.at("mappings"))) {
        const auto& m = fields(item);
        graph.mappings.push_back({id(m.at("parent")), string(m.at("direction")) == "input" ? Direction::Input : Direction::Output,
                                  string(m.at("pin")), endpoint(m.at("child"))});
    }
    return std::make_shared<const NodeGraph>(std::move(graph));
}
}

PinValue VscSession::exchange(const PinValue::Fields& request) {
    if (socket_ < 0) start();
    std::string bytes;
    encode(bytes, request);
    try {
        std::size_t offset = 0;
        while (offset < bytes.size()) {
            const auto n = ::send(socket_, bytes.data() + offset, bytes.size() - offset, MSG_NOSIGNAL);
            if (n < 0 && errno == EINTR) continue;
            if (n <= 0) throw WorkerStopped("Cannot send VSC request. Check FUSE_VSC_PYTHON and Python dependencies.");
            offset += static_cast<std::size_t>(n);
        }
        auto reply = std::get<Fields>(Reader(socket_).value().data);
        if (const auto error = reply.find("error"); error != reply.end()) throw std::runtime_error(string(error->second));
        return std::move(reply.at("result"));
    } catch (const WorkerStopped&) {
        stop();
        throw;
    }
}
GraphMetadata VscSession::prepare() {
    const auto response = exchange({{"op", "prepare"}});
    const auto& root = fields(response);
    GraphMetadata meta;
    for (const auto& kind : array(root.at("kinds"))) meta.catalog.kinds.push_back(nodeKind(string(kind)));
    for (const auto& configValue : array(root.at("configurations"))) {
        const auto& entry = fields(configValue);
        const auto config = configuration(string(entry.at("config")));
        auto& contours = meta.contours[config];
        for (const auto& value : array(entry.at("contours"))) {
            const auto& item = fields(value);
            std::vector<double> levels;
            for (const auto& level : array(item.at("levels"))) levels.push_back(level.number());
            contours.push_back({string(item.at("field")), string(item.at("label")), std::move(levels),
                item.at("scale").number(), static_cast<std::uint32_t>(item.at("color").number()),
                static_cast<float>(item.at("weight").number()), std::get<bool>(item.at("visible").data)});
        }
        ConfigurationOptions options{config, {}, {}};
        for (const auto& p : array(entry.at("presets"))) options.presets.push_back(string(p));
        const auto& definitions = fields(entry.at("definitions"));
        for (const auto kind : meta.catalog.kinds) {
            const auto iter = definitions.find(name(kind));
            if (iter == definitions.end()) continue;
            options.kinds.push_back(kind);
            const auto& item = fields(iter->second);
            NodeDefinition def{{decodePins(item.at("inputs")), decodePins(item.at("outputs"))},
                fields(item.at("defaults")), {}, decodeDocument(item.at("template"))};
            def.presets.emplace("", Fields{});
            for (const auto& [key, value] : fields(item.at("presets"))) def.presets.emplace(key, fields(value));
            meta.definitions.emplace(std::make_pair(config, kind), std::move(def));
        }
        meta.catalog.configurations.push_back(std::move(options));
    }
    for (const auto& entry : meta.definitions) validateGraph(meta, *entry.second.layout);
    return meta;
}
PinValue::Fields VscSession::calculate(NodeKind kind, Configuration config, const PinValue::Fields& inputs) {
    auto result = exchange({{"op", "calculate"}, {"kind", name(kind)}, {"config", name(config)}, {"inputs", inputs}});
    return std::get<Fields>(std::move(result.data));
}
GraphDocument VscSession::migrateGraphDocument(PinValue legacyDocument) {
    return decodeDocument(exchange({{"op", "migrate_v3"}, {"document", std::move(legacyDocument)}}));
}
}
