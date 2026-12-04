#include "Model/GraphEngine.hpp"
#include <cmath>
#include <fstream>
#include <iterator>
#include <optional>
#include <set>
#include <type_traits>

namespace fuse {
namespace {
using Endpoint = std::pair<NodeId, std::string>;
constexpr NodeId nodeLimit = NodeId{1} << 60;
Endpoint key(const PinEndpoint& pin) { return {pin.node, pin.pin}; }

void require(bool condition, const std::string& message) {
    if (!condition) throw std::invalid_argument(message);
}

bool numeric(const PinValue& value) {
    if (const auto* number = std::get_if<double>(&value.data)) return std::isfinite(*number);
    return std::holds_alternative<std::int64_t>(value.data) || std::holds_alternative<std::uint64_t>(value.data);
}

template<class Predicate>
bool arrayOf(const PinValue& value, Predicate predicate) {
    const auto* array = std::get_if<PinValue::Array>(&value.data);
    return array && std::all_of(array->begin(), array->end(), predicate);
}

constexpr std::string_view alphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
bool validBase64(std::string_view encoded) {
    if (encoded.size() % 4) return false;
    const auto padding = encoded.find('=');
    if (padding != encoded.npos && (encoded.size() - padding > 2 || encoded.find_first_not_of('=', padding) != encoded.npos))
        return false;
    return encoded.substr(0, padding).find_first_not_of(alphabet) == encoded.npos;
}

bool matches(const PinValue& value, PinType type) {
    switch (type) {
    case PinType::Number: return numeric(value);
    case PinType::Integer:
        return numeric(value) && std::trunc(value.number()) == value.number();
    case PinType::String: return std::holds_alternative<std::string>(value.data);
    case PinType::Object: return std::holds_alternative<PinValue::Fields>(value.data);
    case PinType::File: {
        const auto* fields = std::get_if<PinValue::Fields>(&value.data);
        if (!fields) return false;
        const auto filename = fields->find("name"), data = fields->find("base64");
        if (filename == fields->end() || data == fields->end()) return false;
        const auto* encoded = std::get_if<std::string>(&data->second.data);
        return std::holds_alternative<std::string>(filename->second.data) && encoded && validBase64(*encoded);
    }
    case PinType::Vector: return arrayOf(value, numeric);
    case PinType::Tensor3:
        return arrayOf(value, [](const PinValue& matrix) {
            return arrayOf(matrix, [](const PinValue& row) { return arrayOf(row, numeric); });
        });
    case PinType::Matrix:
    case PinType::BooleanMatrix: {
        std::optional<std::size_t> width;
        return arrayOf(value, [&](const PinValue& row) {
            const auto* cells = std::get_if<PinValue::Array>(&row.data);
            if (!cells || (width && *width != cells->size())) return false;
            width = cells->size();
            return arrayOf(row, [type](const PinValue& cell) {
                return type == PinType::Matrix ? numeric(cell) || cell.unset() : std::holds_alternative<bool>(cell.data);
            });
        });
    }
    }
    return false;
}

GraphNode& nodeAt(NodeGraph& graph, NodeId id) {
    auto it = std::find_if(graph.nodes.begin(), graph.nodes.end(), [id](const auto& node) { return node.id == id; });
    require(it != graph.nodes.end(), "Unknown node: " + std::to_string(id));
    return *it;
}

PinDescriptor pinAt(const NodePorts& ports, const PinEndpoint& endpoint, Direction direction) {
    const auto& pins = ports.at(direction);
    auto it = pins.find(endpoint.pin);
    require(it != pins.end(), "Unknown " + std::string(name(direction)) + " pin: #" + std::to_string(endpoint.node) + "." + endpoint.pin);
    return it->second;
}

template<class T, class Predicate>
void eraseMatching(std::vector<T>& elements, Predicate predicate) {
    elements.erase(std::remove_if(elements.begin(), elements.end(), predicate), elements.end());
}

std::set<NodeId> subtree(const NodeGraph& graph, NodeId root) {
    std::set<NodeId> nodes{root};
    auto previous = std::size_t{0};
    while (previous != nodes.size()) {
        previous = nodes.size();
        for (const auto& node : graph.nodes)
            if (nodes.count(node.parent)) nodes.insert(node.id);
    }
    return nodes;
}

void removeNode(NodeGraph& graph, NodeId root) {
    nodeAt(graph, root);
    const auto removed = subtree(graph, root);
    eraseMatching(graph.nodes, [&](const auto& node) { return removed.count(node.id); });
    eraseMatching(graph.links, [&](const auto& link) { return removed.count(link.from.node) || removed.count(link.to.node); });
    eraseMatching(graph.mappings, [&](const auto& map) { return removed.count(map.parent) || removed.count(map.child.node); });
}

std::string availableNodeName(const NodeGraph& graph, const GraphNode& node) {
    std::set<std::string> occupied;
    for (const auto& sibling : graph.nodes)
        if (sibling.parent == node.parent && sibling.id != node.id) occupied.insert(sibling.displayName());

    const auto prefix = std::string(name(node.kind)) + " #";
    for (std::size_t number = 1;; ++number) {
        auto candidate = prefix + std::to_string(number);
        if (!occupied.count(candidate)) return candidate;
    }
}

void appendConnections(NodeGraph& graph, const NodeGraph& source, const std::map<NodeId, NodeId>& ids) {
    for (auto link : source.links) {
        const auto from = ids.find(link.from.node), to = ids.find(link.to.node);
        if (from == ids.end() || to == ids.end()) continue;
        link.from.node = from->second;
        link.to.node = to->second;
        graph.links.push_back(std::move(link));
    }
    for (auto mapping : source.mappings) {
        const auto parent = ids.find(mapping.parent), child = ids.find(mapping.child.node);
        if (parent == ids.end() || child == ids.end()) continue;
        mapping.parent = parent->second;
        mapping.child.node = child->second;
        graph.mappings.push_back(std::move(mapping));
    }
}

void insertNode(const GraphMetadata& metadata, NodeGraph& graph, GraphNode root, NodeId& nextId) {
    const auto& definition = metadata.definition(root);
    graph.nodes.push_back(root);
    if (!definition.layout || definition.layout->nodes.size() <= 1) return;
    const auto& layout = *definition.layout;
    std::map<NodeId, NodeId> ids{{layout.nodes.front().id, root.id}};
    for (auto it = std::next(layout.nodes.begin()); it != layout.nodes.end(); ++it) ids.emplace(it->id, nextId++);
    for (auto it = std::next(layout.nodes.begin()); it != layout.nodes.end(); ++it) {
        auto child = *it;
        child.id = ids.at(child.id);
        child.parent = ids.at(child.parent);
        if (root.kind == NodeKind::Popcon && child.parent == root.id) child.preset = root.preset;
        child.label = availableNodeName(graph, child);
        graph.nodes.push_back(std::move(child));
    }
    appendConnections(graph, layout, ids);
}

PinValue embedFile(const std::filesystem::path& path) {
    std::ifstream stream(path, std::ios::binary);
    require(stream.is_open(), "Cannot open file: " + path.string());
    std::string encoded;
    unsigned bits = 0;
    int remaining = 0;
    for (char byte; stream.get(byte);) {
        bits = (bits << 8) | static_cast<unsigned char>(byte);
        remaining += 8;
        while (remaining >= 6) {
            remaining -= 6;
            encoded.push_back(alphabet[(bits >> remaining) & 63]);
        }
    }
    require(stream.eof(), "Cannot read file: " + path.string());
    if (remaining) encoded.push_back(alphabet[(bits << (6 - remaining)) & 63]);
    while (encoded.size() % 4) encoded.push_back('=');
    return PinValue::Fields{{"name", path.filename().string()}, {"base64", std::move(encoded)}};
}

void setGeometry(const GraphMetadata& metadata, GraphNode& node, GeometryVariant mode) {
    require(node.config == Configuration::Stellarator, "Geometry variants apply to stellarators");
    const auto& definition = metadata.definition(node);
    const PinValue* variants = nullptr;
    for (const auto* values : {&definition.defaults, &definition.presets.at(node.preset), &std::as_const(node.values)}) {
        if (auto it = values->find("geometry_variants"); it != values->end()) variants = &it->second;
    }
    const auto* choices = variants ? std::get_if<PinValue::Fields>(&variants->data) : nullptr;
    require(choices && choices->count(name(mode)), "No " + std::string(name(mode)) + " geometry variant for this preset");
    const auto* variant = std::get_if<PinValue::Fields>(&choices->at(name(mode)).data);
    require(variant != nullptr, "Invalid geometry variant");
    for (const auto* pin : {"shape", "equilibrium", "rc", "zs", "delta_h", "iota", "Vp_override", "Sw_override"}) node.values[pin] = {};
    for (const auto* pin : {"rc", "zs", "delta_h", "etabar", "shape", "iota", "Vp_override", "Sw_override"})
        if (auto it = variant->find(pin); it != variant->end()) node.values[pin] = it->second;
}
}

const NodeDefinition& GraphMetadata::definition(const GraphNode& node) const {
    static const NodeDefinition unconfigured;
    if (node.config == Configuration::Unconfigured) return unconfigured;
    auto it = definitions.find({node.config, node.kind});
    require(it != definitions.end(), "Unsupported configuration for node kind: " + std::string(name(node.kind)) + "/" + name(node.config));
    return it->second;
}

NodePorts GraphMetadata::ports(const GraphNode& node) const {
    auto pins = definition(node).ports;
    pins.inputs.insert(node.ports.inputs.begin(), node.ports.inputs.end());
    pins.outputs.insert(node.ports.outputs.begin(), node.ports.outputs.end());
    return pins;
}

void validatePinValue(const PinValue& value, const PinDescriptor& descriptor, const std::string& pin) {
    require(matches(value, descriptor.type), pin + ": expected " + name(descriptor.type));
}

void validateGraph(const GraphMetadata& metadata, const NodeGraph& graph) {
    std::map<NodeId, const GraphNode*> nodes;
    std::map<NodeId, NodePorts> ports;
    std::set<std::pair<NodeId, std::string>> names;
    for (const auto& node : graph.nodes) {
        require(node.id > 0 && node.id < nodeLimit, "Invalid node ID");
        require(nodes.emplace(node.id, &node).second, "Duplicate node ID");
        const auto displayName = node.displayName();
        require(names.emplace(node.parent, displayName).second, "Node name already used in this graph: " + displayName);
        const auto& definition = metadata.definition(node);
        if (node.config == Configuration::Unconfigured) {
            require(node.preset.empty() && node.values.empty() && node.ports == NodePorts{},
                    "Unconfigured nodes cannot store a preset, values or pins");
        } else {
            require(definition.presets.count(node.preset), "Unknown preset: " + node.preset);
        }
        require(!node.plotSnapshot || (isPlot(node.kind) && node.config != Configuration::Unconfigured),
                "Plot snapshots require a configured plot node");
        for (auto direction : {Direction::Input, Direction::Output}) {
            for (const auto& [name, descriptor] : node.ports.at(direction)) {
                require(isComposite(node.kind), "Only subgraphs can declare interface pins");
                require(!name.empty() && !definition.ports.at(direction).count(name), "Duplicate interface pin");
            }
        }
        require(std::isfinite(node.position.x) && std::isfinite(node.position.y), "Invalid canvas position");
        const auto& nodePorts = ports.emplace(node.id, metadata.ports(node)).first->second;
        const auto direction = node.kind == NodeKind::Parameters ? Direction::Output : Direction::Input;
        for (const auto& [pin, value] : node.values) {
            const auto descriptor = pinAt(nodePorts, {node.id, pin}, direction);
            if (!value.unset()) validatePinValue(value, descriptor, pin);
        }
        for (const auto& pin : node.manualInputs) {
            require(nodePorts.inputs.count(pin) && node.values.count(pin), "Invalid manual input: " + pin);
        }
    }
    for (const auto& node : graph.nodes) {
        std::set<NodeId> lineage{node.id};
        for (auto parent = node.parent; parent;) {
            auto it = nodes.find(parent);
            require(it != nodes.end() && isComposite(it->second->kind) && it->second->config != Configuration::Unconfigured,
                    "Invalid subgraph owner");
            require(lineage.insert(parent).second, "Recursive subgraph");
            parent = it->second->parent;
        }
    }
    const auto descriptor = [&](const PinEndpoint& endpoint, Direction direction) {
        require(!endpoint.composite, "Composite endpoints are only valid for graph connection edits");
        auto it = ports.find(endpoint.node);
        require(it != ports.end(), "Unknown endpoint node: " + std::to_string(endpoint.node));
        return pinAt(it->second, endpoint, direction);
    };
    std::set<Endpoint> connected, inlets, outlets;
    std::map<NodeId, std::vector<NodeId>> dependencies;
    for (const auto& link : graph.links) {
        require(connected.insert(key(link.to)).second, "An input accepts only one connection");
        const auto from = descriptor(link.from, Direction::Output), to = descriptor(link.to, Direction::Input);
        require(nodes.at(link.from.node)->parent == nodes.at(link.to.node)->parent,
                "Use a parent pin mapping to cross a subgraph boundary");
        require(from.compatibleWith(to), "Incompatible pins: " + link.from.pin + " -> " + link.to.pin);
        dependencies[link.to.node].push_back(link.from.node);
    }
    for (const auto& mapping : graph.mappings) {
        const PinEndpoint parent{mapping.parent, mapping.pin};
        const auto from = descriptor(parent, mapping.direction), to = descriptor(mapping.child, mapping.direction);
        require(nodes.at(mapping.child.node)->parent == mapping.parent && from.compatibleWith(to), "Invalid parent/child pin mapping");
        if (mapping.direction == Direction::Input) {
            require(!connected.count(key(mapping.child)), "Mapped child input already connected");
            require(inlets.insert(key(mapping.child)).second, "Duplicate parent mapping");
        } else {
            require(outlets.insert(key(parent)).second, "Duplicate parent mapping");
        }
    }
    std::set<NodeId> active, ordered;
    const auto visit = [&](const auto& recurse, NodeId id) -> void {
        if (ordered.count(id)) return;
        require(active.insert(id).second, "Computational cycle");
        if (auto it = dependencies.find(id); it != dependencies.end())
            for (auto source : it->second) recurse(recurse, source);
        active.erase(id);
        ordered.insert(id);
    };
    for (const auto& node : graph.nodes) visit(visit, node.id);
}

GraphEditResult editGraphDocument(const GraphMetadata& metadata, const NodeGraph& graph, const GraphEdit& action, NodeId& nextId) {
    auto draft = std::make_shared<NodeGraph>(graph);
    auto& doc = *draft;
    auto available = nextId;
    NodeId focus = 0;
    const auto disconnect = [&](const PinEndpoint& target) {
        eraseMatching(doc.links, [&](const auto& link) { return link.to == target; });
    };
    std::visit([&](const auto& edit) {
        using Edit = std::decay_t<decltype(edit)>;
        if constexpr (std::is_same_v<Edit, CreateNode>) {
            focus = available++;
            GraphNode root{focus, edit.kind, edit.config, edit.preset, edit.parent, edit.position, {}, {}};
            root.label = availableNodeName(doc, root);
            insertNode(metadata, doc, std::move(root), available);
        } else if constexpr (std::is_same_v<Edit, DeleteNode>) {
            removeNode(doc, edit.id);
        } else if constexpr (std::is_same_v<Edit, RenameNode>) {
            focus = edit.id;
            const auto first = edit.name.find_first_not_of(" \t\r\n");
            auto& target = nodeAt(doc, edit.id);
            target.label = first == std::string::npos ? availableNodeName(doc, target) :
                edit.name.substr(first, edit.name.find_last_not_of(" \t\r\n") - first + 1);
        } else if constexpr (std::is_same_v<Edit, ConfigureNode>) {
            auto& old = nodeAt(doc, edit.id);
            focus = old.id;
            if (old.config == edit.config) return;
            const auto index = &old - doc.nodes.data();
            GraphNode root{old.id, old.kind, edit.config, {}, old.parent, old.position, {}, {}};
            root.label = old.label;
            removeNode(doc, edit.id);
            const auto appended = doc.nodes.size();
            insertNode(metadata, doc, std::move(root), available);
            auto start = doc.nodes.begin() + std::min<std::size_t>(index, appended);
            std::rotate(start, doc.nodes.begin() + appended, doc.nodes.begin() + appended + 1);
        } else if constexpr (std::is_same_v<Edit, SetPreset>) {
            focus = edit.id;
            nodeAt(doc, edit.id).preset = edit.preset;
        } else if constexpr (std::is_same_v<Edit, SetGeometryVariant>) {
            focus = edit.id;
            setGeometry(metadata, nodeAt(doc, edit.id), edit.mode);
        } else if constexpr (std::is_same_v<Edit, MoveNodes>) {
            for (const auto& move : edit.nodes) nodeAt(doc, move.id).position = move.position;
        } else if constexpr (std::is_same_v<Edit, SetPin> || std::is_same_v<Edit, ResetPin> || std::is_same_v<Edit, EmbedFile>) {
            focus = edit.target.node;
            auto& node = nodeAt(doc, focus);
            if constexpr (std::is_same_v<Edit, ResetPin>) {
                node.values.erase(edit.target.pin);
                node.manualInputs.erase(edit.target.pin);
            } else if constexpr (std::is_same_v<Edit, SetPin>) {
                node.values[edit.target.pin] = edit.value;
                if (node.kind != NodeKind::Parameters) node.manualInputs.insert(edit.target.pin);
            } else {
                const auto direction = node.kind == NodeKind::Parameters ? Direction::Output : Direction::Input;
                require(pinAt(metadata.ports(node), edit.target, direction).type == PinType::File, "Choose a file pin");
                node.values[edit.target.pin] = embedFile(edit.path);
                if (node.kind != NodeKind::Parameters) node.manualInputs.insert(edit.target.pin);
            }
        } else if constexpr (std::is_same_v<Edit, ConnectPins>) {
            require(edit.from.composite == edit.to.composite,
                    "Connect a composite output to a composite input, or connect individual parameters");
            if (edit.replace) {
                if (edit.to.composite) {
                    eraseMatching(doc.links, [&](const auto& link) { return link.to.node == edit.to.node; });
                    eraseMatching(doc.mappings, [&](const auto& mapping) {
                        return mapping.direction == Direction::Input && mapping.child.node == edit.to.node;
                    });
                } else {
                    disconnect(edit.to);
                    eraseMatching(doc.mappings, [&](const auto& mapping) { return mapping.direction == Direction::Input && mapping.child == edit.to; });
                }
            }
            if (edit.from.composite) {
                const auto& source = nodeAt(doc, edit.from.node);
                const auto& target = nodeAt(doc, edit.to.node);
                require(source.parent == target.parent, "Use a parent pin mapping to cross a subgraph boundary");
                const auto sourcePins = metadata.ports(source).outputs;
                const auto targetPorts = metadata.ports(target);
                std::size_t matched = 0;
                for (const auto& [pin, output] : sourcePins) {
                    const auto input = targetPorts.inputs.find(pin);
                    if (input == targetPorts.inputs.end()) continue;
                    require(output.compatibleWith(input->second), "Composite pin type mismatch for parameter: " + pin);
                    const PinEndpoint from{source.id, pin};
                    const PinEndpoint to{target.id, pin};
                    nodeAt(doc, target.id).manualInputs.erase(pin);
                    doc.links.push_back({from, to, true, true});
                    ++matched;
                }
                require(matched > 0, "Composite nodes have no same-name compatible parameters");
            } else {
                nodeAt(doc, edit.to.node).manualInputs.erase(edit.to.pin);
                doc.links.push_back({edit.from, edit.to, false});
            }
        } else if constexpr (std::is_same_v<Edit, DisconnectPin>) {
            if (edit.to.composite) {
                eraseMatching(doc.links, [&](const auto& link) { return link.to.node == edit.to.node; });
            } else {
                disconnect(edit.to);
            }
        } else if constexpr (std::is_same_v<Edit, AddMapping>) {
            doc.mappings.push_back(edit.mapping);
        } else if constexpr (std::is_same_v<Edit, RemoveMapping>) {
            auto it = std::find(doc.mappings.begin(), doc.mappings.end(), edit.mapping);
            require(it != doc.mappings.end(), "Unknown parent mapping");
            doc.mappings.erase(it);
        } else if constexpr (std::is_same_v<Edit, ExposePin>) {
            const auto& mapping = edit.mapping;
            auto& owner = nodeAt(doc, mapping.parent);
            const auto pins = metadata.ports(owner);
            require(!mapping.pin.empty() && !pins.at(mapping.direction).count(mapping.pin), "Enter a unique interface pin name");
            const auto& child = nodeAt(doc, mapping.child.node);
            auto& side = mapping.direction == Direction::Input ? owner.ports.inputs : owner.ports.outputs;
            side.emplace(mapping.pin, pinAt(metadata.ports(child), mapping.child, mapping.direction));
            doc.mappings.push_back(mapping);
        } else if constexpr (std::is_same_v<Edit, RemoveInterfacePin>) {
            auto& owner = nodeAt(doc, edit.parent);
            auto& side = edit.direction == Direction::Input ? owner.ports.inputs : owner.ports.outputs;
            require(side.erase(edit.pin) != 0, "Unknown interface pin");
            if (edit.direction == Direction::Input) {
                owner.values.erase(edit.pin);
                owner.manualInputs.erase(edit.pin);
            }
            const PinEndpoint endpoint{edit.parent, edit.pin};
            eraseMatching(doc.links, [&](const auto& link) { return (edit.direction == Direction::Input ? link.to : link.from) == endpoint; });
            eraseMatching(doc.mappings, [&](const auto& mapping) {
                return mapping.direction == edit.direction && (mapping.child == endpoint ||
                    (mapping.parent == endpoint.node && mapping.pin == endpoint.pin));
            });
        } else if constexpr (std::is_same_v<Edit, SetPlotSnapshot>) {
            auto& node = nodeAt(doc, edit.id);
            require(edit.snapshot != nullptr, "Missing plot snapshot");
            validatePlotSnapshot(*edit.snapshot);
            node.plotSnapshot = edit.snapshot;
        }
    }, action);
    validateGraph(metadata, doc);
    nextId = available;
    return {std::move(draft), focus};
}

GraphDocument copyGraphNode(const NodeGraph& graph, NodeId id) {
    const auto ids = subtree(graph, id);
    auto clipboard = std::make_shared<NodeGraph>();
    std::map<NodeId, NodeId> copied;
    for (const auto& node : graph.nodes) {
        if (!ids.count(node.id)) continue;
        auto& copy = clipboard->nodes.emplace_back(node);
        if (copy.id == id) copy.parent = 0;
        copied.emplace(copy.id, copy.id);
    }
    require(copied.count(id), "Unknown node: " + std::to_string(id));
    appendConnections(*clipboard, graph, copied);
    return clipboard;
}

GraphEditResult pasteGraphNode(const GraphMetadata& metadata, const NodeGraph& graph, const NodeGraph& clipboard,
                               NodeId parent, Position position, NodeId& nextId) {
    auto draft = std::make_shared<NodeGraph>(graph);
    auto available = nextId;
    std::map<NodeId, NodeId> ids;
    for (const auto& node : clipboard.nodes) ids.emplace(node.id, available++);
    NodeId focus = 0;
    for (auto node : clipboard.nodes) {
        node.label = node.displayName();
        node.id = ids.at(node.id);
        if (node.parent) {
            node.parent = ids.at(node.parent);
        } else {
            node.parent = parent;
            node.position = position;
            node.label = availableNodeName(*draft, node);
            focus = node.id;
        }
        draft->nodes.push_back(std::move(node));
    }
    appendConnections(*draft, clipboard, ids);
    validateGraph(metadata, *draft);
    nextId = available;
    return {std::move(draft), focus};
}
}
