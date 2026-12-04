#pragma once

#include <algorithm>
#include <cstdint>
#include <stdexcept>
#include <string_view>
#include <tuple>
#include <map>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace fuse {
using NodeId = std::uint64_t;
enum class NodeKind { Parameters, Point, Balance, Geometry, Profile, Import, Scan, Window, Popcon, Group, PlotPopcon, PlotGeometry, PlotProfile };
enum class Configuration { Unconfigured, Tokamak, Mirror, Frc, Dipole, Stellarator };
enum class Direction { Input, Output };
enum class PinType { Number, Integer, String, Object, File, Vector, Matrix, Tensor3, BooleanMatrix };
enum class RunStatus { Unconfigured, NotRun, Ready, Stale, Error };
enum class GeometryVariant { Simple, Axis, Boundary };

inline bool isPlot(NodeKind kind) {
    return kind == NodeKind::PlotPopcon || kind == NodeKind::PlotGeometry || kind == NodeKind::PlotProfile;
}

const char* name(NodeKind);
const char* name(Configuration);
const char* name(Direction);
const char* name(PinType);
const char* name(RunStatus);
const char* name(GeometryVariant);
NodeKind nodeKind(const std::string&);
Configuration configuration(const std::string&);

// Structured physical data (for example imported equilibria) can contain
// named fields and nested arrays. Each pin declares which shape it accepts.
struct PinValue {
    using Array = std::vector<PinValue>;
    using Fields = std::map<std::string, PinValue>;
    std::variant<std::monostate, bool, std::int64_t, std::uint64_t, double, std::string, Array, Fields> data;

    PinValue() = default;
    PinValue(bool value) : data(value) {}
    PinValue(int value) : data(std::int64_t(value)) {}
    PinValue(std::int64_t value) : data(value) {}
    PinValue(std::uint64_t value) : data(value) {}
    PinValue(double value) : data(value) {}
    PinValue(const char* value) : data(std::string(value)) {}
    PinValue(std::string value) : data(std::move(value)) {}
    PinValue(Array value) : data(std::move(value)) {}
    PinValue(Fields value) : data(std::move(value)) {}

    bool unset() const { return std::holds_alternative<std::monostate>(data); }
    double number() const;
    bool operator==(const PinValue& other) const { return data == other.data; }
    bool operator!=(const PinValue& other) const { return !(*this == other); }
};

struct Position {
    double x = 0, y = 0;
    bool operator==(const Position& other) const { return x == other.x && y == other.y; }
};
struct PinEndpoint {
    NodeId node = 0;
    std::string pin;
    bool composite = false;
    bool operator==(const PinEndpoint& other) const {
        return node == other.node && pin == other.pin && composite == other.composite;
    }
};
struct NodeLink {
    PinEndpoint from, to;
    bool fallback = false;
    bool autoMatched = false;
    bool operator==(const NodeLink&) const;
};
struct PinMapping {
    NodeId parent = 0;
    Direction direction = Direction::Input;
    std::string pin;
    PinEndpoint child;
    bool operator==(const PinMapping&) const;
};
struct PinDescriptor {
    PinType type = PinType::Number;
    std::string unit, quantity, description;
    bool operator==(const PinDescriptor&) const;
    bool compatibleWith(const PinDescriptor&) const;
};
using Pins = std::map<std::string, PinDescriptor>;
struct NodePorts {
    Pins inputs, outputs;
    const Pins& at(Direction direction) const { return direction == Direction::Input ? inputs : outputs; }
    bool operator==(const NodePorts& other) const { return inputs == other.inputs && outputs == other.outputs; }
};

namespace graph_types {
inline constexpr const char* kinds[]{"parameters", "point", "balance", "geometry", "profile", "import", "scan", "window", "popcon", "group", "plot_popcon", "plot_geometry", "plot_profile"};
inline constexpr const char* configs[]{"", "tokamak", "mirror", "frc", "dipole", "stellarator"};

template<class Enum, std::size_t N>
Enum findName(const char* const (&names)[N], std::string_view value) {
    auto entry = std::find(std::begin(names), std::end(names), value);
    if (entry == std::end(names)) throw std::invalid_argument("Unknown graph identifier: " + std::string(value));
    return static_cast<Enum>(entry - std::begin(names));
}
}
inline const char* name(NodeKind kind) { return graph_types::kinds[static_cast<int>(kind)]; }
inline const char* name(Configuration config) { return graph_types::configs[static_cast<int>(config)]; }
inline const char* name(Direction dir) { return dir == Direction::Input ? "input" : "output"; }
inline const char* name(PinType type) {
    constexpr const char* names[]{"number", "integer", "string", "object", "file", "vector", "matrix", "tensor3", "bool_matrix"};
    return names[static_cast<int>(type)];
}
inline const char* name(RunStatus status) {
    constexpr const char* names[]{"Choose configuration", "Not run", "Ready", "Stale", "Error"};
    return names[static_cast<int>(status)];
}
inline const char* name(GeometryVariant variant) {
    constexpr const char* names[]{"simple", "axis", "boundary"};
    return names[static_cast<int>(variant)];
}
inline NodeKind nodeKind(const std::string& text) { return graph_types::findName<NodeKind>(graph_types::kinds, text); }
inline Configuration configuration(const std::string& text) { return graph_types::findName<Configuration>(graph_types::configs, text); }

inline double PinValue::number() const {
    if (const auto* p = std::get_if<double>(&data)) return *p;
    if (const auto* p = std::get_if<std::int64_t>(&data)) return static_cast<double>(*p);
    return static_cast<double>(std::get<std::uint64_t>(data));
}
inline bool NodeLink::operator==(const NodeLink& other) const {
    return std::tie(from, to, fallback, autoMatched) ==
           std::tie(other.from, other.to, other.fallback, other.autoMatched);
}
inline bool PinMapping::operator==(const PinMapping& other) const {
    return std::tie(parent, direction, pin, child) == std::tie(other.parent, other.direction, other.pin, other.child);
}
inline bool PinDescriptor::operator==(const PinDescriptor& other) const {
    return std::tie(type, unit, quantity, description) == std::tie(other.type, other.unit, other.quantity, other.description);
}
inline bool PinDescriptor::compatibleWith(const PinDescriptor& other) const {
    return type == other.type && (unit.empty() || other.unit.empty() || unit == other.unit)
        && (quantity.empty() || other.quantity.empty() || quantity == other.quantity);
}
}
