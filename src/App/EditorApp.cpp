#include "App/EditorApp.hpp"
#include "Serialization/PinValueText.hpp"

namespace fuse {
EditorApp::EditorApp() {
    connections.emplace_back(mainProxy.graph.parseValueSignal.connect(parsePinValueText));
    connections.emplace_back(mainProxy.graph.formatValueSignal.connect(serializePinValueText));
    connections.emplace_back(mainProxy.viewport.renderSignal.connect(
        [this](int width, int height) { return offscreenRenderer.render(width, height); }));
    connections.emplace_back(mainProxy.graph.prepareCatalogSignal.connect([this] { return editorBridge.prepareGraphCatalog(); }));
    connections.emplace_back(mainProxy.graph.viewSignal.connect([this](NodeId id) { return editorBridge.graphView(id); }));
    connections.emplace_back(mainProxy.graph.editSignal.connect([this](const GraphEdit& edit) {
        return editorBridge.editGraph(edit);
    }));
    connections.emplace_back(mainProxy.graph.copyNodeSignal.connect([this](NodeId id) {
        editorBridge.copyNode(id);
    }));
    connections.emplace_back(mainProxy.graph.pasteNodeSignal.connect([this](NodeId parent, Position position) {
        return editorBridge.pasteNode(parent, position);
    }));
    connections.emplace_back(mainProxy.graph.playSignal.connect([this](NodeId id) { editorBridge.runNode(id); }));
    connections.emplace_back(mainProxy.graph.drawPlotSignal.connect([this](NodeId id) { editorBridge.drawPlotNode(id); }));
    connections.emplace_back(editorBridge.graphChangedSignal.connect([this] { mainProxy.graph.invalidate(); }));
    connections.emplace_back(mainProxy.project.newProjectSignal.connect(
        [this] { editorBridge.newProject(); }));

    connections.emplace_back(mainProxy.project.openProjectSignal.connect(
        [this](const Path& path) { editorBridge.openProject(path); }));

    connections.emplace_back(mainProxy.project.saveProjectSignal.connect(
        [this](const Path& path) { editorBridge.saveProject(path); }));

    connections.emplace_back(mainProxy.project.undoSignal.connect(
        [this] { editorBridge.undo(); }));

    connections.emplace_back(mainProxy.project.redoSignal.connect(
        [this] { editorBridge.redo(); }));

    connections.emplace_back(mainProxy.createActor.createSignal.connect(
        [this](ActorShape data) { editorBridge.createActor(std::move(data)); }));

    connections.emplace_back(mainProxy.actorList.setVisibilitySignal.connect(
        [this](ActorId id, bool visible) { editorBridge.setActorVisibility(id, visible); }));

    connections.emplace_back(editorBridge.projectActivatedSignal.connect(
        [this](const Path& path, const std::vector<ActorView>& actors) {
            mainProxy.project.setProject(path);
            mainProxy.graph.activate();
            ui.resetProject();
            offscreenRenderer.focusActor(std::nullopt);
            mainProxy.actorList.setActors(actors);
        }));
    connections.emplace_back(editorBridge.projectPathChangedSignal.connect(
        [this](const Path& path) { mainProxy.project.setProject(path); }));

    connections.emplace_back(editorBridge.actorsChangedSignal.connect(
        [this](ActorUpdate change) { mainProxy.actorList.apply(change); }));

    connections.emplace_back(editorBridge.historyChangedSignal.connect(
        [this](HistoryState state) { mainProxy.project.setHistory(state); }));

    connections.emplace_back(mainProxy.actorList.selectedActorChangedSignal.connect(
        [this](const std::optional<ActorView>& actor) {
            offscreenRenderer.focusActor(actor);
        }));
    mainProxy.graph.prepareCatalog();
}
}
