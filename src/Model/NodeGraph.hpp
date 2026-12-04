#pragma once

#include "Contracts/GraphTypes.hpp"
#include "Contracts/PlotTypes.hpp"
#include <memory>
#include <set>

namespace fuse {
struct GraphNode {
    NodeId id = 0;
    NodeKind kind = NodeKind::Parameters;
    Configuration config = Configuration::Unconfigured;
    std::string preset;
    NodeId parent = 0;
    Position position;
    PinValue::Fields values;
    NodePorts ports;
    std::set<std::string> manualInputs;
    std::string label;
    PlotSnapshotPtr plotSnapshot;
    std::string displayName() const;
    bool operator==(const GraphNode&) const;
};
struct NodeGraph {
    std::vector<GraphNode> nodes;
    std::vector<NodeLink> links;
    std::vector<PinMapping> mappings;
    bool operator==(const NodeGraph&) const;
    bool operator!=(const NodeGraph& other) const { return !(*this == other); }
};

// Immutable document snapshots are shared by World and its undo history.
using GraphDocument = std::shared_ptr<const NodeGraph>;
inline GraphDocument emptyGraph() {
    static const auto empty = std::make_shared<const NodeGraph>();
    return empty;
}
}
