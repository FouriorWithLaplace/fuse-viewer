#include "Model/GraphEngine.hpp"
#include "Model/Plot.hpp"
#include <set>

namespace fuse {
namespace {
using Endpoint = std::pair<NodeId, std::string>;
Endpoint key(const PinEndpoint& pin) { return {pin.node, pin.pin}; }

std::string label(const PinEndpoint& pin) {
    return "#" + std::to_string(pin.node) + "." + pin.pin;
}

class MissingOutput : public std::runtime_error {
    using std::runtime_error::runtime_error;
};

enum class Origin { Unset, ExplicitlyUnset, Default, Preset, Override, Link, Parent };

struct Binding {
    const PinValue* value = nullptr;
    Origin origin = Origin::Unset;
    std::string source = "Unset";
};

PinValue normalizeInteger(const PinValue& value) {
    const auto* number = std::get_if<double>(&value.data);
    if (!number) return value;
    if (*number >= -0x1p63 && *number < 0x1p63) return static_cast<std::int64_t>(*number);
    if (*number >= 0 && *number < 0x1p64) return static_cast<std::uint64_t>(*number);
    throw std::invalid_argument("Integer input is outside the supported range");
}
}

class GraphEvaluation {
public:
    GraphEvaluation(const GraphMetadata& metadata, const NodeGraph& graph,
                    const std::map<NodeId, GraphRuntime::Result>& results,
                    const std::map<NodeId, std::string>& errors)
        : metadata_(metadata), graph_(graph), results_(results), errors_(errors) {
        for (const auto& node : graph.nodes) {
            nodes_.emplace(node.id, &node);
            ports_.emplace(node.id, metadata.ports(node));
            children_[node.parent].push_back(node.id);
        }
        for (const auto& link : graph.links) {
            links_.emplace(key(link.to), &link);
            if (!manualInput(link.to)) dependencies_[link.to.node].push_back(link.from.node);
        }
        for (const auto& mapping : graph.mappings) {
            if (mapping.direction == Direction::Input) inlets_.emplace(key(mapping.child), &mapping);
            mappings_[mapping.parent].push_back(&mapping);
        }
    }

    GraphView view(NodeId selected) {
        GraphView view;
        view.selected = selected;
        view.links = graph_.links;
        view.mappings = graph_.mappings;
        for (const auto& node : graph_.nodes) {
            auto result = resultFor(node);
            const auto failure = errors_.find(node.id);
            view.nodes.push_back({node.id, node.kind, node.config, node.preset, node.parent, node.position,
                                  node.ports, ports_.at(node.id), state(node.id),
                                  failure != errors_.end() ? failure->second : "", result ? result->count : 0,
                                  node.displayName(), node.plotSnapshot});
        }
        if (!nodes_.count(selected)) return view;
        const auto& node = *nodes_.at(selected);
        for (const auto& [pin, descriptor] : editablePins(node)) {
            const auto endpoint = key({selected, pin});
            const bool hasInputSource = links_.count(endpoint) || inlets_.count(endpoint);
            try {
                auto bound = binding({selected, pin});
                PinValue value;
                if (bound.value) {
                    value = descriptor.type == PinType::File
                        ? std::get<PinValue::Fields>(bound.value->data).at("name") : *bound.value;
                }
                view.detail.emplace(pin, PinDetail{std::move(value), std::move(bound.source), hasInputSource});
            } catch (const std::exception& error) {
                view.detail.emplace(pin, PinDetail{{}, error.what(), hasInputSource});
            }
        }
        if (auto result = resultFor(node)) view.results = result->outputs;
        return view;
    }

    PlotSnapshotPtr drawPlot(NodeId id) {
        const auto entry = nodes_.find(id);
        if (entry == nodes_.end() || !isPlot(entry->second->kind))
            throw std::invalid_argument("Select a plot node to draw");
        const auto& node = *entry->second;
        if (node.config == Configuration::Unconfigured)
            throw std::invalid_argument("Choose a configuration in Detail before drawing");
        return makePlotSnapshot(metadata_, node, resolvedInputs(node));
    }

    void run(NodeId id, GraphRuntime& runtime, const GraphRuntime::Solver& solve, bool force = true) {
        auto entry = nodes_.find(id);
        if (entry == nodes_.end()) throw std::invalid_argument("Unknown node: " + std::to_string(id));
        const auto& node = *entry->second;
        if (isPlot(node.kind)) return;
        if (node.config == Configuration::Unconfigured)
            throw std::invalid_argument("Choose a configuration in Detail for #" + std::to_string(id) + " (" + name(node.kind) + ")");
        if (node.kind == NodeKind::Parameters || (!force && state(id) == RunStatus::Ready)) return;
        try {
            auto inputs = resolvedInputs(node);
            PinValue::Fields outputs;
            if (isComposite(node.kind)) {
                runChildren(id, runtime, solve);
                for (const auto* mapping : mappings_[id]) {
                    if (mapping->direction != Direction::Output) continue;
                    const auto& child = *nodes_.at(mapping->child.node);
                    auto item = resultFor(child);
                    if (child.kind == NodeKind::Parameters || (item && item->outputs.count(mapping->child.pin)))
                        outputs.emplace(mapping->pin, *output(mapping->child));
                }
            } else {
                if (node.kind == NodeKind::Import && !inputs.count("file"))
                    throw std::invalid_argument("Missing input: file");
                outputs = solve(node.kind, node.config, inputs);
            }
            auto result = signature(node, std::move(inputs));
            const auto* previous = resultFor(node);
            result.count = previous ? previous->count + 1 : 1;
            result.revision = previous && sameSignature(*previous, result) && previous->outputs == outputs
                ? previous->revision : ++runtime.revision_;
            result.outputs = std::move(outputs);
            runtime.results_.insert_or_assign(id, std::move(result));
            runtime.errors_.erase(id);
            clearMemos();
        } catch (const std::exception& error) {
            runtime.errors_[id] = error.what();
            clearMemos();
            throw;
        }
    }

private:
    using Result = GraphRuntime::Result;
    const GraphMetadata& metadata_;
    const NodeGraph& graph_;
    const std::map<NodeId, Result>& results_;
    const std::map<NodeId, std::string>& errors_;
    std::map<NodeId, const GraphNode*> nodes_;
    std::map<NodeId, NodePorts> ports_;
    std::map<NodeId, std::vector<NodeId>> children_, dependencies_;
    std::map<Endpoint, const NodeLink*> links_;
    std::map<Endpoint, const PinMapping*> inlets_;
    std::map<NodeId, std::vector<const PinMapping*>> mappings_;
    std::map<NodeId, RunStatus> states_;
    std::map<Endpoint, Binding> bindings_;

    void clearMemos() {
        states_.clear();
        bindings_.clear();
    }

    const Pins& editablePins(const GraphNode& node) const {
        return ports_.at(node.id).at(node.kind == NodeKind::Parameters ? Direction::Output : Direction::Input);
    }

    const Result* resultFor(const GraphNode& node) const {
        auto it = results_.find(node.id);
        return it != results_.end() && it->second.config == node.config ? &it->second : nullptr;
    }

    bool manualInput(const PinEndpoint& pin) const {
        return nodes_.at(pin.node)->manualInputs.count(pin.pin) != 0;
    }

    const PinValue* output(const PinEndpoint& pin, bool allowUnset = false) {
        const auto& node = *nodes_.at(pin.node);
        if (node.kind == NodeKind::Parameters) {
            auto value = binding(pin);
            if (value.value || (allowUnset && value.origin == Origin::ExplicitlyUnset)) return value.value;
            throw MissingOutput("Missing source value: " + label(pin));
        }
        auto status = state(pin.node);
        if (status != RunStatus::Ready)
            throw std::runtime_error("Run upstream #" + std::to_string(pin.node) + " (" + name(node.kind) + ") first: " + name(status));
        auto it = results_.at(pin.node).outputs.find(pin.pin);
        if (it == results_.at(pin.node).outputs.end())
            throw MissingOutput("Output " + label(pin) + " is unavailable for this result");
        return &it->second;
    }

    Binding binding(const PinEndpoint& pin) {
        auto it = bindings_.find(key(pin));
        if (it != bindings_.end()) return it->second;
        return bindings_.emplace(key(pin), resolve(pin)).first->second;
    }

    Binding resolve(const PinEndpoint& pin) {
        const auto& node = *nodes_.at(pin.node);
        const auto local = node.values.find(pin.pin);
        const auto overrideValue = [&]() -> Binding {
            if (local->second.unset()) return {nullptr, Origin::ExplicitlyUnset, "Explicitly unset"};
            return {&local->second, Origin::Override, "Override"};
        };
        if (manualInput(pin)) return overrideValue();
        auto link = links_.find(key(pin));
        const auto* source = link == links_.end() ? nullptr : link->second;
        if (source && source->autoMatched) {
            try {
                auto result = output(source->from, true);
                if (result && !result->unset()) return {result, Origin::Link, label(source->from)};
            } catch (const MissingOutput&) {
                // A matching composite field may be absent from this result.
            }
        }
        if (source && !source->fallback) return {output(source->from), Origin::Link, label(source->from)};
        Binding inherited;
        if (auto map = inlets_.find(key(pin)); map != inlets_.end()) {
            PinEndpoint parent{map->second->parent, map->second->pin};
            auto bound = binding(parent);
            if (bound.origin == Origin::ExplicitlyUnset) return bound;
            if (bound.origin != Origin::Unset) {
                inherited = {bound.value, Origin::Parent, "Parent " + label(parent)};
                if (bound.origin != Origin::Preset && bound.origin != Origin::Default) return inherited;
            }
        }
        if (local != node.values.end()) return overrideValue();
        if (source) {
            try {
                auto result = output(source->from, true);
                if (!result || result->unset()) return {nullptr, Origin::ExplicitlyUnset, "Explicitly unset"};
                return {result, Origin::Link, label(source->from)};
            } catch (const MissingOutput&) {
                // A fallback link can leave this input up to the parent or its default.
            }
        }
        if (inherited.value) return inherited;
        const auto& definition = metadata_.definition(node);
        if (auto preset = definition.presets.find(node.preset); preset != definition.presets.end()) {
            if (auto value = preset->second.find(pin.pin); value != preset->second.end())
                return {&value->second, Origin::Preset, "Preset"};
        }
        if (auto value = definition.defaults.find(pin.pin); value != definition.defaults.end())
            return {&value->second, Origin::Default, "Solver default"};
        return {};
    }

    PinValue::Fields resolvedInputs(const GraphNode& node) {
        PinValue::Fields inputs;
        for (const auto& [pin, descriptor] : editablePins(node)) {
            const auto bound = binding({node.id, pin});
            if (!bound.value) continue;
            validatePinValue(*bound.value, descriptor, pin);
            inputs.emplace(pin, descriptor.type == PinType::Integer ? normalizeInteger(*bound.value) : *bound.value);
        }
        return inputs;
    }

    Result signature(const GraphNode& node, PinValue::Fields inputs) {
        Result result{node.config, 0, 0, {}, std::move(inputs), {}, {}, {}, {}, {}};
        for (const auto& [pin, descriptor] : ports_.at(node.id).inputs) {
            PinEndpoint endpoint{node.id, pin};
            while (!manualInput(endpoint)) {
                auto it = inlets_.find(key(endpoint));
                if (it == inlets_.end()) break;
                result.inputMappings.push_back(*it->second);
                endpoint = {it->second->parent, it->second->pin};
            }
            if (!manualInput(endpoint)) {
                if (auto it = links_.find(key(endpoint)); it != links_.end()) result.wiring.push_back(*it->second);
            }
        }
        if (isComposite(node.kind)) {
            for (auto child : children_[node.id]) {
                const auto& member = *nodes_.at(child);
                if (isPlot(member.kind)) continue;
                if (state(child) != RunStatus::Ready) throw std::runtime_error("Subgraph needs evaluation");
                if (member.kind == NodeKind::Parameters)
                    result.parameterChildren.emplace(child, std::make_pair(member.config, resolvedInputs(member)));
                result.children.emplace_back(child, member.kind == NodeKind::Parameters ? 0 : results_.at(child).revision);
            }
            for (const auto* mapping : mappings_[node.id]) result.mappings.push_back(*mapping);
        }
        return result;
    }

    static bool sameSignature(const Result& a, const Result& b) {
        return std::tie(a.inputs, a.wiring, a.inputMappings, a.mappings, a.children, a.parameterChildren) ==
               std::tie(b.inputs, b.wiring, b.inputMappings, b.mappings, b.children, b.parameterChildren);
    }

    RunStatus state(NodeId id) {
        if (auto it = states_.find(id); it != states_.end()) return it->second;
        return states_.emplace(id, evaluateState(id)).first->second;
    }

    RunStatus evaluateState(NodeId id) {
        const auto& node = *nodes_.at(id);
        if (node.config == Configuration::Unconfigured) return RunStatus::Unconfigured;
        if (node.kind == NodeKind::Parameters) return RunStatus::Ready;
        if (isPlot(node.kind)) return node.plotSnapshot ? RunStatus::Ready : RunStatus::NotRun;
        if (errors_.count(id)) return RunStatus::Error;
        const auto* old = resultFor(node);
        if (!old) return RunStatus::NotRun;
        try {
            if (sameSignature(*old, signature(node, resolvedInputs(node)))) return RunStatus::Ready;
        } catch (const std::runtime_error&) {
        } catch (const std::invalid_argument&) {
        }
        return RunStatus::Stale;
    }

    void runChildren(NodeId parent, GraphRuntime& runtime, const GraphRuntime::Solver& solve) {
        std::set<NodeId> done;
        const auto visit = [&](const auto& recurse, NodeId id) -> void {
            if (!done.insert(id).second) return;
            if (isPlot(nodes_.at(id)->kind)) return;
            if (auto deps = dependencies_.find(id); deps != dependencies_.end())
                for (auto source : deps->second) recurse(recurse, source);
            run(id, runtime, solve, false);
        };
        for (auto child : children_[parent]) visit(visit, child);
    }
};

GraphView GraphRuntime::view(const GraphMetadata& metadata, const NodeGraph& graph, NodeId selection) const {
    return GraphEvaluation(metadata, graph, results_, errors_).view(selection);
}
PlotSnapshotPtr GraphRuntime::drawPlot(const GraphMetadata& metadata, const NodeGraph& graph, NodeId id) const {
    return GraphEvaluation(metadata, graph, results_, errors_).drawPlot(id);
}

void GraphRuntime::run(const GraphMetadata& metadata, const NodeGraph& graph, NodeId id, const Solver& solver) {
    GraphEvaluation(metadata, graph, results_, errors_).run(id, *this, solver);
}
}
