#include "Bridge/EditorBridge.hpp"
#include <boost/signals2/connection.hpp>
#include "UIProxy/ProjectUIProxy.hpp"
#include "UIProxy/ActorListUIProxy.hpp"
#include "UIProxy/CreateActorUIProxy.hpp"
#include "Persistence/ProjectFile.hpp"
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <utility>

namespace {
using namespace fuse;
void check(bool ok, const char* detail) {
    if (!ok) throw std::runtime_error(detail);
}
template<class F> void rejects(F run) {
    try { run(); }
    catch (const std::exception&) { return; }
    throw std::runtime_error("Expected the operation to fail");
}
struct Scratch {
    Path dir;
    Scratch() {
        const auto temporaryDirectory = std::filesystem::temp_directory_path();
        const auto pattern = temporaryDirectory / "fuse-test-XXXXXX";
        auto temp = pattern.string();
        if (!::mkdtemp(temp.data())) throw std::runtime_error("Cannot create test directory");
        dir = temp;
    }
    ~Scratch() { std::error_code ec; std::filesystem::remove_all(dir, ec); }
};
void workflow(const Path& dir) {
    ProjectUIProxy project;
    CreateActorUIProxy creation;
    ActorListUIProxy actors;
    EditorBridge bridge;
    boost::signals2::scoped_connection newProjectConnection = project.newProjectSignal.connect(
        [&bridge] { bridge.newProject(); });

    boost::signals2::scoped_connection openProjectConnection = project.openProjectSignal.connect(
        [&bridge](const Path& path) { bridge.openProject(path); });

    boost::signals2::scoped_connection saveProjectConnection = project.saveProjectSignal.connect(
        [&bridge](const Path& path) { bridge.saveProject(path); });

    boost::signals2::scoped_connection undoConnection = project.undoSignal.connect(
        [&bridge] { bridge.undo(); });

    boost::signals2::scoped_connection redoConnection = project.redoSignal.connect(
        [&bridge] { bridge.redo(); });

    boost::signals2::scoped_connection createConnection = creation.createSignal.connect(
        [&bridge](DataComponent data) { bridge.createActor(std::move(data)); });

    boost::signals2::scoped_connection projectActivatedConnection = bridge.projectActivatedSignal.connect(
        [&project, &actors](const Path& path, const std::vector<ActorView>& world) {
            project.setProject(path);
            actors.setActors(world);
        });
    boost::signals2::scoped_connection projectPathChangedConnection = bridge.projectPathChangedSignal.connect(
        [&project](const Path& path) { project.setProject(path); });

    boost::signals2::scoped_connection worldChangedConnection = bridge.actorsChangedSignal.connect(
        [&actors](ActorUpdate change) { actors.apply(change); });

    boost::signals2::scoped_connection historyChangedConnection = bridge.historyChangedSignal.connect(
        [&project](HistoryState state) { project.setHistory(state); });

    rejects([&] { creation.createSignal(Cube{}); });
    const auto path = dir/"shapes.fuse";
    project.newProjectSignal();
    check(project.hasProject() && project.path().empty() && actors.actors().empty(),
          "New project is active without a filename");
    check(std::filesystem::is_empty(dir), "New project does not create a file");
    rejects([&] { project.saveProjectSignal({}); });
    creation.createSignal(Cube{});
    const TriangularPyramid pyramid{};
    creation.createSignal(pyramid);
    creation.createSignal(Sphere{});
    auto sphere = *actors.selectedActor();
    check(sphere.id == 3, "Creation automatically selects the new actor");
    const auto occupied = dir/"occupied.fuse";
    std::ofstream(occupied) << "existing file";
    rejects([&] { project.saveProjectSignal(occupied); });
    check(project.path().empty() && project.history().dirty && actors.selectedActor()->id == sphere.id,
          "Failed first save preserves the in-memory project");
    project.saveProjectSignal(path);
    check(project.path() == path && project.history().canUndo && !project.history().dirty &&
          actors.selectedActor()->id == sphere.id, "First save sets the path and preserves history and selection");
    auto saved = loadWorld(path);
    check(saved.actors().size() == 3, "Complete world persisted");
    const auto& storedActors = saved.actors();
    for (const auto& actor : actors.actors()) {
        const auto& stored = storedActors.at(actor.id);
        const bool matches = actor.shape.index() == stored.data.index();
        check(matches, "Shape round trip");
    }

    project.undoSignal();
    check(actors.selectedActor()->id == 1 && actors.actors().size() == 2, "Undo creation switches away from removed actor");
    project.redoSignal();
    check(actors.selectedActor()->id == sphere.id && std::holds_alternative<Sphere>(actors.selectedActor()->shape), "Redo preserves identity");
    creation.createSignal(Cube{});
    check(!project.history().canRedo && project.history().dirty, "Branch after undo invalidates saved redo branch");
    auto current = actors.selectedActor()->id;
    auto broken = dir/"bad.fuse";
    for (const auto* invalid : {"{", R"({"version":3,"world":{"actors":[]}})",
        R"({"version":1,"world":{"actors":[{"id":1,"type":"unknown"}]}})",
        R"({"version":1,"world":{"actors":[{"id":1,"type":"cube","parameters":{"edge":2}},{"id":1,"type":"cube","parameters":{"edge":3}}]}})"}) {
        std::ofstream(broken) << invalid;
        rejects([&] { project.openProjectSignal(broken); });
        check(project.path()==path && actors.selectedActor()->id==current && project.history().canUndo, "Failed open preserved live project");
    }
    project.openProjectSignal(path);
    check(actors.selectedActor()->id == 1 && actors.actors().size()==3 && !project.history().canUndo && !project.history().dirty,
          "Opening restores first selection and starts fresh history");
    const auto sphereId = sphere.id;
    bridge.setActorVisibility(sphereId, false);
    check(!bridge.world().snapshot(sphereId).visibility.visible && project.history().dirty,
          "Hiding an unselected actor updates the ECS and history");
    project.undoSignal();
    check(bridge.world().snapshot(sphereId).visibility.visible, "Undo restores visibility");
    project.redoSignal();
    check(!bridge.world().snapshot(sphereId).visibility.visible, "Redo hides the actor");
    project.saveProjectSignal({});
    project.openProjectSignal(path);
    check(!bridge.world().snapshot(sphereId).visibility.visible, "Visibility survives save and reopen");
    const auto legacyPath = dir / "legacy.fuse";
    std::ofstream(legacyPath) << R"({"version":1,"world":{"actors":[{"id":1,"type":"cube","parameters":{"edge":2}}]}})";
    const auto legacy = loadWorld(legacyPath);
    const auto legacyActor = legacy.snapshot(1);
    check(legacyActor.visibility.visible && std::holds_alternative<Cube>(legacyActor.data),
          "Legacy actors keep their shape and default to visible");
    project.newProjectSignal();
    check(!actors.selectedActor() && actors.actors().empty(), "Switching to empty project clears viewport");
    creation.createSignal(Cube{});
    project.undoSignal();
    check(!actors.selectedActor(), "Undo last actor clears viewport");
}
}
int main() {
    try { Scratch scratch; workflow(scratch.dir); }
    catch (const std::exception& e) { std::cerr << e.what() << '\n'; return 1; }
}
