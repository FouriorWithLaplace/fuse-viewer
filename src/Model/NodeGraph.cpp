#include "Model/NodeGraph.hpp"
#include <tuple>

namespace fuse {
std::string GraphNode::displayName() const {
    return label.empty() ? std::string(name(kind)) + " #" + std::to_string(id) : label;
}

bool GraphNode::operator==(const GraphNode& other) const {
    return std::tie(id, kind, config, preset, parent, position, values, ports, manualInputs, label)
        == std::tie(other.id, other.kind, other.config, other.preset, other.parent, other.position,
                    other.values, other.ports, other.manualInputs, other.label)
        && (plotSnapshot == other.plotSnapshot ||
            (plotSnapshot && other.plotSnapshot && *plotSnapshot == *other.plotSnapshot));
}
bool NodeGraph::operator==(const NodeGraph& other) const {
    return std::tie(nodes, links, mappings) == std::tie(other.nodes, other.links, other.mappings);
}
}
