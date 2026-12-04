#pragma once
#include "Contracts/GraphContracts.hpp"
#include "Model/NodeGraph.hpp"
#include <functional>

namespace fuse {
struct ContourSpec {
    std::string field, label;
    std::vector<double> levels;
    double scale;
    std::uint32_t color;
    float weight;
    bool visible;
};

struct NodeDefinition {
    NodePorts ports;
    PinValue::Fields defaults;
    std::map<std::string, PinValue::Fields> presets;
    GraphDocument layout;
};
struct GraphMetadata {
    GraphCatalog catalog;
    std::map<std::pair<Configuration, NodeKind>, NodeDefinition> definitions;
    std::map<Configuration, std::vector<ContourSpec>> contours;
    const NodeDefinition& definition(const GraphNode&) const;
    NodePorts ports(const GraphNode&) const;
};
struct GraphEditResult { GraphDocument document; NodeId focus; };
inline bool isComposite(NodeKind kind) {
    return kind == NodeKind::Point || kind == NodeKind::Popcon || kind == NodeKind::Group;
}
void validatePlotSnapshot(const PlotSnapshot&);
void validatePinValue(const PinValue&, const PinDescriptor&, const std::string&);
void validateGraph(const GraphMetadata&, const NodeGraph&);
GraphEditResult editGraphDocument(const GraphMetadata&, const NodeGraph&, const GraphEdit&, NodeId&);
GraphDocument copyGraphNode(const NodeGraph&, NodeId);
GraphEditResult pasteGraphNode(const GraphMetadata&, const NodeGraph&, const NodeGraph& clipboard,
                               NodeId parent, Position, NodeId& nextId);

class GraphRuntime {
public:
    using Solver = std::function<PinValue::Fields(NodeKind, Configuration, const PinValue::Fields&)>;
    void clear() { results_.clear(); errors_.clear(); }
    void edited() { errors_.clear(); }
    GraphView view(const GraphMetadata&, const NodeGraph&, NodeId) const;
    void run(const GraphMetadata&, const NodeGraph&, NodeId, const Solver&);
    PlotSnapshotPtr drawPlot(const GraphMetadata&, const NodeGraph&, NodeId) const;
private:
    struct Result {
        Configuration config;
        std::uint64_t revision, count;
        PinValue::Fields outputs, inputs;
        std::map<NodeId, std::pair<Configuration, PinValue::Fields>> parameterChildren;
        std::vector<NodeLink> wiring;
        std::vector<PinMapping> inputMappings;
        std::vector<PinMapping> mappings;
        std::vector<std::pair<NodeId, std::uint64_t>> children;
    };
    friend class GraphEvaluation;
    std::map<NodeId, Result> results_;
    std::map<NodeId, std::string> errors_;
    std::uint64_t revision_ = 0;
};
}
