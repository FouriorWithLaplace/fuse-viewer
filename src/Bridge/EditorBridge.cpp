#include "Bridge/EditorBridge.hpp"
#include "Persistence/ProjectFile.hpp"
#include <stdexcept>
#include <utility>

namespace fuse {
namespace {
ActorView actorView(const ActorSnapshot& actor) {
    return {actor.actor.id, actor.data, actor.visibility.visible};
}
}

EditorBridge::Project& EditorBridge::active() {
    if (!project_) throw std::logic_error("Open or create a project first.");
    return *project_;
}

const World& EditorBridge::world() const {
    if (!project_) throw std::logic_error("Open or create a project first.");
    return project_->world;
}

void EditorBridge::activate(Project project) {
    project_ = std::move(project);
    graphRuntime_.clear();
    nextGraphId_ = 1;
    for (const auto& node : world().graph()->nodes) nextGraphId_ = std::max(nextGraphId_, node.id + 1);
    const auto& current = active();
    std::vector<ActorView> actors;
    for (const auto& entry : current.world.actors()) actors.push_back(actorView(entry.second));
    projectActivatedSignal(current.path, actors);
    publishHistory();
}

void EditorBridge::publishHistory() {
    const auto& stack = active().stack;
    const HistoryState history{stack.canUndo(), stack.canRedo(), stack.dirty()};
    historyChangedSignal(history);
}

void EditorBridge::publish(DocumentChange change) {
    if (const auto* actor = std::get_if<Change>(&change)) actorsChangedSignal({actor->kind, actorView(actor->actor)});
    else {
        graphRuntime_.edited();
        graphChangedSignal();
    }
    publishHistory();
}

void EditorBridge::newProject() {
    Project project;
    activate(std::move(project));
}

void EditorBridge::openProject(const Path& path) {
    auto absolute = std::filesystem::absolute(path);
    auto world = loadWorld(absolute, graphMetadata_ ? &*graphMetadata_ : nullptr, &vsc_);
    Project project{std::move(absolute), std::move(world), {}};
    activate(std::move(project));
}

void EditorBridge::saveProject(const Path& path) {
    auto& project = active();
    if (project.path.empty()) {
        if (path.empty()) throw std::invalid_argument("Choose a project filename.");
        auto absolute = std::filesystem::absolute(path);
        writeWorld(absolute, project.world, SaveMode::Create);
        project.path = std::move(absolute);
        project.stack.markSaved();
        projectPathChangedSignal(project.path);
    } else {
        if (!path.empty()) throw std::invalid_argument("Project already has a filename.");
        writeWorld(project.path, project.world, SaveMode::Replace);
        project.stack.markSaved();
    }
    publishHistory();
}

void EditorBridge::createActor(ActorShape data) {
    auto& project = active();
    const Actor actor{project.world.nextId()};
    ActorSnapshot snapshot{actor, std::move(data)};
    CreateActorCommand command{std::move(snapshot)};
    const auto change = project.stack.execute(project.world, std::move(command));
    publish(change);
}

void EditorBridge::setActorVisibility(ActorId id, bool visible) {
    auto& project = active();
    const auto actor = project.world.snapshot(id);
    if (actor.visibility.visible == visible) return;
    const SetActorVisibilityCommand command{id, actor.visibility.visible, visible};
    const auto change = project.stack.execute(project.world, command);
    publish(change);
}

const GraphMetadata& EditorBridge::graphMetadata() const {
    if (!graphMetadata_) throw std::logic_error("VSC metadata is unavailable. Retry VSC initialization.");
    return *graphMetadata_;
}

GraphCatalog EditorBridge::prepareGraphCatalog() {
    if (!graphMetadata_) graphMetadata_.emplace(vsc_.prepare());
    return graphMetadata().catalog;
}

GraphView EditorBridge::graphView(NodeId selection) const {
    if (!project_ || !graphMetadata_) return {};
    return graphRuntime_.view(*graphMetadata_, *world().graph(), selection);
}

NodeId EditorBridge::editGraph(const GraphEdit& action) {
    return commitGraphEdit(editGraphDocument(graphMetadata(), *world().graph(), action, nextGraphId_));
}

void EditorBridge::copyNode(NodeId id) {
    nodeClipboard_ = copyGraphNode(*world().graph(), id);
}

NodeId EditorBridge::pasteNode(NodeId parent, Position position) {
    if (!nodeClipboard_) return 0;
    return commitGraphEdit(pasteGraphNode(graphMetadata(), *world().graph(), *nodeClipboard_,
                                          parent, position, nextGraphId_));
}

NodeId EditorBridge::commitGraphEdit(GraphEditResult response) {
    auto& project = active();
    const auto before = project.world.graph();
    if (*before != *response.document)
        publish(project.stack.execute(project.world, EditGraphCommand{before, std::move(response.document)}));
    return response.focus;
}

void EditorBridge::runNode(NodeId id) {
    try {
        graphRuntime_.run(graphMetadata(), *world().graph(), id,
                          [this](NodeKind kind, Configuration config, const PinValue::Fields& inputs) {
                              return vsc_.calculate(kind, config, inputs);
                          });
    } catch (...) {
        graphChangedSignal();
        throw;
    }
    graphChangedSignal();
}

void EditorBridge::drawPlotNode(NodeId id) {
    auto snapshot = graphRuntime_.drawPlot(graphMetadata(), *world().graph(), id);
    editGraph(SetPlotSnapshot{id, std::move(snapshot)});
}

void EditorBridge::undo() {
    auto& project = active();
    if (!project.stack.canUndo()) return;

    const auto change = project.stack.undo(project.world);
    publish(change);
}

void EditorBridge::redo() {
    auto& project = active();
    if (!project.stack.canRedo()) return;

    const auto change = project.stack.redo(project.world);
    publish(change);
}
}
