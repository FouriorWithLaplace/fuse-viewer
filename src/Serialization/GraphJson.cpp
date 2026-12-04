#include "Serialization/GraphJson.hpp"
#include "Model/GraphEngine.hpp"
#include <boost/json/src.hpp>
#include "Serialization/PinValueText.hpp"
#include <stdexcept>
#include <type_traits>

namespace fuse::graphJson {
namespace json = boost::json;
json::object fields(const PinValue::Fields& values) {
    json::object object;
    for (const auto& [key, value] : values) object[key] = encode(value);
    return object;
}
json::value encode(const PinValue& value) {
    return std::visit([](const auto& item) -> json::value {
        using T = std::decay_t<decltype(item)>;
        if constexpr (std::is_same_v<T, std::monostate>) return nullptr;
        else if constexpr (std::is_same_v<T, PinValue::Fields>) return fields(item);
        else if constexpr (std::is_same_v<T, PinValue::Array>) {
            json::array array;
            array.reserve(item.size());
            for (const auto& entry : item) array.push_back(encode(entry));
            return array;
        } else return json::value(item);
    }, value.data);
}
PinValue::Fields decodeFields(const json::value& value) {
    PinValue::Fields fields;
    for (const auto& item : value.as_object()) fields.emplace(std::string(item.key()), decodeValue(item.value()));
    return fields;
}
PinValue decodeValue(const json::value& value) {
    switch (value.kind()) {
    case json::kind::null: return {};
    case json::kind::bool_: return value.as_bool();
    case json::kind::int64: return value.as_int64();
    case json::kind::uint64: return value.as_uint64();
    case json::kind::double_: return value.as_double();
    case json::kind::string: return std::string(value.as_string());
    case json::kind::object: return decodeFields(value);
    case json::kind::array: {
        PinValue::Array array;
        array.reserve(value.as_array().size());
        for (const auto& item : value.as_array()) array.push_back(decodeValue(item));
        return array;
    }
    }
    throw std::invalid_argument("Unsupported pin value");
}
json::array position(Position point) { return {point.x, point.y}; }
Position decodePosition(const json::value& value) {
    const auto& array = value.as_array();
    if (array.size() != 2) throw std::invalid_argument("Expected a two-coordinate position");
    return {array[0].to_number<double>(), array[1].to_number<double>()};
}
json::array endpoint(const PinEndpoint& pin) {
    if (pin.composite) throw std::invalid_argument("Canvas composite pins must be expanded before serialization");
    return {pin.node, pin.pin};
}
static NodeId decodeNodeId(const json::value& value) {
    if (!value.is_int64() && !value.is_uint64()) throw std::invalid_argument("Expected an integer node ID");
    return value.to_number<NodeId>();
}
static PinEndpoint decodeEndpoint(const json::value& value) {
    const auto& array = value.as_array();
    if (array.size() != 2) throw std::invalid_argument("Expected a node and pin");
    return {decodeNodeId(array[0]), std::string(array[1].as_string())};
}
json::object mapping(const PinMapping& map) {
    return {{"parent", map.parent}, {"direction", name(map.direction)}, {"pin", map.pin},
            {"child", endpoint(map.child)}};
}
std::vector<PinMapping> decodeMappings(const json::value& value) {
    std::vector<PinMapping> maps;
    for (const auto& item : value.as_array()) {
        const auto& direction = item.at("direction").as_string();
        if (direction != "input" && direction != "output") throw std::invalid_argument("Unknown pin direction");
        maps.push_back({decodeNodeId(item.at("parent")), direction == "input" ? Direction::Input : Direction::Output,
                        std::string(item.at("pin").as_string()), decodeEndpoint(item.at("child"))});
    }
    return maps;
}
std::vector<NodeLink> decodeLinks(const json::value& value) {
    std::vector<NodeLink> links;
    for (const auto& item : value.as_array()) {
        const auto* fallback = item.as_object().if_contains("fallback");
        const auto* autoMatch = item.as_object().if_contains("auto_match");
        links.push_back({decodeEndpoint(item.at("from")), decodeEndpoint(item.at("to")),
                         fallback && fallback->as_bool(), autoMatch && autoMatch->as_bool()});
    }
    return links;
}
Pins decodePins(const json::value& value) {
    Pins pins;
    for (const auto& pin : value.as_object()) {
        const auto& item = pin.value();
        if (item.as_object().size() != 4) throw std::invalid_argument("Invalid port descriptor");
        const auto& type = item.at("type").as_string();
        auto kind = PinType::Number;
        while (type != name(kind)) {
            if (kind == PinType::BooleanMatrix) throw std::invalid_argument("Unknown pin type");
            kind = static_cast<PinType>(static_cast<int>(kind) + 1);
        }
        pins.emplace(std::string(pin.key()), PinDescriptor{kind, std::string(item.at("unit").as_string()),
            std::string(item.at("quantity").as_string()), std::string(item.at("description").as_string())});
    }
    return pins;
}
NodePorts decodePorts(const json::value& value) {
    NodePorts ports;
    for (const auto& side : value.as_object()) {
        if (side.key() == "input") ports.inputs = decodePins(side.value());
        else if (side.key() == "output") ports.outputs = decodePins(side.value());
        else throw std::invalid_argument("Unknown pin direction");
    }
    return ports;
}
static json::object encodePins(const Pins& pins) {
    json::object object;
    for (const auto& [key, pin] : pins)
        object[key] = json::object{{"type", name(pin.type)}, {"unit", pin.unit}, {"quantity", pin.quantity},
                                   {"description", pin.description}};
    return object;
}
static constexpr const char* plotStyles[]{"line", "points", "segments", "cells"};

static json::array encodeNumbers(const std::vector<double>& values) {
    return json::array(values.begin(), values.end());
}

static std::vector<double> decodeNumbers(const json::value& value) {
    std::vector<double> numbers;
    numbers.reserve(value.as_array().size());
    for (const auto& item : value.as_array()) numbers.push_back(item.to_number<double>());
    return numbers;
}

static json::object encodePlot(const PlotSnapshot& plot) {
    json::array sections;
    for (const auto& section : plot.sections) {
        json::array series;
        for (const auto& item : section.series) {
            json::object encoded{{"label", item.label}, {"style", plotStyles[static_cast<int>(item.style)]},
                {"x", encodeNumbers(item.x)}, {"y", encodeNumbers(item.y)},
                {"weight", item.weight}, {"visible", item.visible}};
            if (item.color) encoded["color"] = *item.color;
            if (item.level) encoded["level"] = *item.level;
            series.emplace_back(std::move(encoded));
        }
        sections.emplace_back(json::object{{"label", section.label}, {"series", std::move(series)}});
    }
    json::object result{{"x_label", plot.xLabel}, {"y_label", plot.yLabel}, {"sections", std::move(sections)}};
    if (plot.scanBounds) result["scan_bounds"] = json::array(plot.scanBounds->begin(), plot.scanBounds->end());
    return result;
}

static PlotSnapshotPtr decodePlot(const json::value& value) {
    PlotSnapshot plot{std::string(value.at("x_label").as_string()), std::string(value.at("y_label").as_string()), {}};
    if (const auto* bounds = value.as_object().if_contains("scan_bounds")) {
        const auto numbers = decodeNumbers(*bounds);
        if (numbers.size() != 4) throw std::invalid_argument("Expected four scan bounds");
        plot.scanBounds.emplace();
        std::copy(numbers.begin(), numbers.end(), plot.scanBounds->begin());
    }
    for (const auto& item : value.at("sections").as_array()) {
        PlotSection section{std::string(item.at("label").as_string()), {}};
        for (const auto& series : item.at("series").as_array()) {
            const auto& style = series.at("style").as_string();
            PlotSeries entry{std::string(series.at("label").as_string()),
                graph_types::findName<PlotStyle>(plotStyles, std::string_view(style.data(), style.size())),
                decodeNumbers(series.at("x")), decodeNumbers(series.at("y"))};
            if (const auto* color = series.as_object().if_contains("color")) entry.color = color->to_number<std::uint32_t>();
            if (const auto* level = series.as_object().if_contains("level")) entry.level = level->to_number<double>();
            entry.weight = static_cast<float>(series.at("weight").to_number<double>());
            entry.visible = series.at("visible").as_bool();
            section.series.push_back(std::move(entry));
        }
        plot.sections.push_back(std::move(section));
    }
    validatePlotSnapshot(plot);
    return std::make_shared<PlotSnapshot>(std::move(plot));
}

json::object encode(const NodeGraph& graph) {
    json::array nodes, links, mappings;
    for (const auto& n : graph.nodes) {
        json::object node{{"id", n.id}, {"kind", name(n.kind)}, {"config", name(n.config)}, {"preset", n.preset},
                          {"parent", n.parent}, {"position", position(n.position)}, {"values", fields(n.values)}};
        if (n.plotSnapshot) node["plot_snapshot"] = encodePlot(*n.plotSnapshot);
        if (!n.label.empty()) node["name"] = n.label;
        json::object ports;
        if (!n.ports.inputs.empty()) ports["input"] = encodePins(n.ports.inputs);
        if (!n.ports.outputs.empty()) ports["output"] = encodePins(n.ports.outputs);
        if (!ports.empty()) node["ports"] = std::move(ports);
        if (!n.manualInputs.empty()) {
            json::array manualInputs;
            for (const auto& pin : n.manualInputs) manualInputs.emplace_back(pin);
            node["manual_inputs"] = std::move(manualInputs);
        }
        nodes.push_back(std::move(node));
    }
    for (const auto& link : graph.links) {
        json::object item{{"from", endpoint(link.from)}, {"to", endpoint(link.to)}};
        if (link.fallback) item["fallback"] = true;
        if (link.autoMatched) item["auto_match"] = true;
        links.push_back(std::move(item));
    }
    for (const auto& map : graph.mappings) mappings.push_back(mapping(map));
    return {{"nodes", std::move(nodes)}, {"links", std::move(links)}, {"mappings", std::move(mappings)}};
}
GraphDocument decode(const json::value& value) {
    NodeGraph graph;
    for (const auto& n : value.at("nodes").as_array()) {
        const auto* ports = n.as_object().if_contains("ports");
        graph.nodes.push_back({decodeNodeId(n.at("id")), nodeKind(std::string(n.at("kind").as_string())),
            configuration(std::string(n.at("config").as_string())), std::string(n.at("preset").as_string()),
            decodeNodeId(n.at("parent")), decodePosition(n.at("position")), decodeFields(n.at("values")),
            ports ? decodePorts(*ports) : NodePorts{}});
        if (const auto* name = n.as_object().if_contains("name"))
            graph.nodes.back().label = name->as_string();
        if (const auto* snapshot = n.as_object().if_contains("plot_snapshot"))
            graph.nodes.back().plotSnapshot = decodePlot(*snapshot);
        if (const auto* manualInputs = n.as_object().if_contains("manual_inputs")) {
            for (const auto& pin : manualInputs->as_array())
                graph.nodes.back().manualInputs.emplace(pin.as_string());
        }
    }
    graph.links = decodeLinks(value.at("links"));
    graph.mappings = decodeMappings(value.at("mappings"));
    return std::make_shared<const NodeGraph>(std::move(graph));
}
}

namespace fuse {
PinValue parsePinValueText(const std::string& text) { return graphJson::decodeValue(boost::json::parse(text)); }
std::string serializePinValueText(const PinValue& value) { return boost::json::serialize(graphJson::encode(value)); }
}
