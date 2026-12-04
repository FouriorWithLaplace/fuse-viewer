#pragma once

#include "Contracts/GraphTypes.hpp"
#include "Contracts/PlotTypes.hpp"
#include <filesystem>

namespace fuse {
struct CreateNode {
    NodeKind kind;
    NodeId parent;
    Position position;
    Configuration config = Configuration::Unconfigured;
    std::string preset;
};
struct DeleteNode { NodeId id; };
struct RenameNode { NodeId id; std::string name; };
struct ConfigureNode { NodeId id; Configuration config; };
struct SetPreset { NodeId id; std::string preset; };
struct SetGeometryVariant { NodeId id; GeometryVariant mode; };
struct NodeMove { NodeId id; Position position; };
struct MoveNodes { std::vector<NodeMove> nodes; };
struct SetPin { PinEndpoint target; PinValue value; };
struct ResetPin { PinEndpoint target; };
struct EmbedFile { PinEndpoint target; std::filesystem::path path; };
struct ConnectPins { PinEndpoint from, to; bool replace = false; };
struct DisconnectPin { PinEndpoint to; };
struct AddMapping { PinMapping mapping; };
struct RemoveMapping { PinMapping mapping; };
struct ExposePin { PinMapping mapping; };
struct RemoveInterfacePin { NodeId parent; Direction direction; std::string pin; };
struct SetPlotSnapshot { NodeId id; PlotSnapshotPtr snapshot; };

using GraphEdit = std::variant<CreateNode, DeleteNode, RenameNode, ConfigureNode, SetPreset, SetGeometryVariant,
    MoveNodes, SetPin, ResetPin, EmbedFile, ConnectPins, DisconnectPin,
    AddMapping, RemoveMapping, ExposePin, RemoveInterfacePin, SetPlotSnapshot>;

struct NodeView {
    NodeId id;
    NodeKind kind;
    Configuration config;
    std::string preset;
    NodeId parent;
    Position position;
    NodePorts custom;
    NodePorts pins;
    RunStatus status;
    std::string error;
    std::uint64_t runs;
    std::string displayName;
    PlotSnapshotPtr plotSnapshot;
};
struct PinDetail {
    PinValue value;
    std::string source;
    bool hasInputSource = false;
};
struct GraphView {
    std::vector<NodeView> nodes;
    std::vector<NodeLink> links;
    std::vector<PinMapping> mappings;
    NodeId selected = 0;
    std::map<std::string, PinDetail> detail;
    PinValue::Fields results;
};
struct ConfigurationOptions {
    Configuration config;
    std::vector<NodeKind> kinds;
    std::vector<std::string> presets;
};
struct GraphCatalog {
    std::vector<NodeKind> kinds;
    std::vector<ConfigurationOptions> configurations;
};
}
