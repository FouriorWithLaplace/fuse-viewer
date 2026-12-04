#pragma once

#include "Command/CommandStack.hpp"
#include "Contracts/EditorContracts.hpp"
#include "VSC/VscSession.hpp"
#include <boost/signals2/signal.hpp>
#include <optional>

namespace fuse {
class EditorBridge {
public:
    void newProject();
    void openProject(const Path&);
    void saveProject(const Path&);
    void createActor(ActorShape);
    void setActorVisibility(ActorId, bool visible);
    const World& world() const;
    GraphCatalog prepareGraphCatalog();
    GraphView graphView(NodeId selection) const;
    NodeId editGraph(const GraphEdit&);
    void copyNode(NodeId);
    NodeId pasteNode(NodeId parent, Position);
    void runNode(NodeId);
    void drawPlotNode(NodeId);
    boost::signals2::signal<void()> graphChangedSignal;
    void undo();
    void redo();

    boost::signals2::signal<void(const Path&, const std::vector<ActorView>&)> projectActivatedSignal;
    boost::signals2::signal<void(const Path&)> projectPathChangedSignal;
    boost::signals2::signal<void(ActorUpdate)> actorsChangedSignal;
    boost::signals2::signal<void(HistoryState)> historyChangedSignal;

private:
    struct Project {
        Path path;
        World world;
        CommandStack stack;
    };

    Project& active();
    void activate(Project);
    void publish(DocumentChange);
    NodeId commitGraphEdit(GraphEditResult);
    VscSession vsc_;
    std::optional<GraphMetadata> graphMetadata_;
    GraphRuntime graphRuntime_;
    NodeId nextGraphId_ = 1;
    GraphDocument nodeClipboard_;
    const GraphMetadata& graphMetadata() const;
    void publishHistory();

    std::optional<Project> project_;
};
}
