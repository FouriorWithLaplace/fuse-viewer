#include "Model/Plot.hpp"
#include <cmath>
#include <iterator>
#include <limits>

namespace fuse {
namespace {
using Array = PinValue::Array;
using Fields = PinValue::Fields;

template<class T>
const T* field(const Fields& object, const char* key) {
    const auto it = object.find(key);
    return it == object.end() ? nullptr : std::get_if<T>(&it->second.data);
}

const Fields& object(const PinValue& value) {
    const auto* result = std::get_if<Fields>(&value.data);
    if (!result) throw std::invalid_argument("Expected a structured geometry curve");
    return *result;
}

double number(const PinValue& value) {
    if (const auto* result = std::get_if<double>(&value.data)) {
        if (std::isfinite(*result)) return *result;
    } else if (std::holds_alternative<std::int64_t>(value.data) ||
               std::holds_alternative<std::uint64_t>(value.data)) {
        return value.number();
    }
    throw std::invalid_argument("Expected a finite plot coordinate or sample value");
}

std::vector<double> coordinates(const Fields& fields, const char* key) {
    const auto* values = field<Array>(fields, key);
    if (!values || values->empty()) throw std::invalid_argument(std::string("Missing plot data: ") + key);
    std::vector<double> result;
    result.reserve(values->size());
    std::transform(values->begin(), values->end(), std::back_inserter(result), number);
    return result;
}

PlotSeries curve(const Fields& fields, const char* x, const char* y, const char* label,
                 PlotStyle style = PlotStyle::Line) {
    return {label, style, coordinates(fields, x), coordinates(fields, y)};
}

void closeCurve(PlotSeries& series) {
    if (series.x.front() == series.x.back() && series.y.front() == series.y.back()) return;
    series.x.push_back(series.x.front());
    series.y.push_back(series.y.front());
}

void addCurve(PlotSection& section, const Fields& shape, const char* key, const char* label,
              const char* x, const char* y, PlotStyle style = PlotStyle::Line, bool closed = false) {
    if (const auto* item = field<Fields>(shape, key)) {
        auto series = curve(*item, x, y, label, style);
        if (closed) closeCurve(series);
        section.series.push_back(std::move(series));
    }
}

void addCurves(PlotSection& section, const Fields& shape, const char* key, const char* label,
               const char* x, const char* y, bool reflect = false, bool closed = false) {
    const auto* curves = field<Array>(shape, key);
    if (!curves) return;
    for (const auto& item : *curves) {
        auto series = curve(object(item), x, y, label);
        if (closed) closeCurve(series);
        if (reflect) {
            section.series.push_back(series);
            for (auto& value : series.x) value = -value;
        }
        section.series.push_back(std::move(series));
    }
}

PlotSnapshot geometry(Configuration config, const Fields& inputs) {
    const auto* shape = field<Fields>(inputs, "shape");
    if (!shape) throw std::invalid_argument("Connect a geometry result to shape before drawing");
    PlotSnapshot plot{"R [m]", "Z [m]", {}};
    PlotSection section;
    switch (config) {
    case Configuration::Tokamak:
        addCurve(section, *shape, "lcfs", "Boundary", "R", "Z", PlotStyle::Line, true);
        addCurve(section, *shape, "wall", "Wall", "R", "Z", PlotStyle::Line, true);
        addCurves(section, *shape, "flux", "Flux surfaces", "R", "Z", false, true);
        addCurve(section, *shape, "axis", "Magnetic axis", "R", "Z", PlotStyle::Points);
        break;
    case Configuration::Mirror: {
        plot.xLabel = "Z [m]";
        plot.yLabel = "R [m]";
        auto boundary = curve(*shape, "z", "radius", "Boundary");
        section.series.push_back(boundary);
        for (auto& value : boundary.y) value = -value;
        section.series.push_back(std::move(boundary));
        break;
    }
    case Configuration::Frc:
        plot.xLabel = "Z [m]";
        plot.yLabel = "R [m]";
        addCurve(section, *shape, "separatrix", "Separatrix", "z", "r");
        addCurves(section, *shape, "surfaces", "Flux surfaces", "z", "r");
        addCurves(section, *shape, "open_lines", "Open field lines", "z", "r");
        if (const auto* wall = field<Fields>(*shape, "wall")) {
            section.series.push_back(curve(*wall, "z", "r_upper", "Wall"));
            if (field<Array>(*wall, "r_lower"))
                section.series.push_back(curve(*wall, "z", "r_lower", "Wall"));
        }
        addCurve(section, *shape, "o_points", "O-points", "z", "r", PlotStyle::Points);
        addCurve(section, *shape, "x_points", "X-points", "z", "r", PlotStyle::Points);
        addCurve(section, *shape, "null_points", "Field nulls", "z", "r", PlotStyle::Points);
        break;
    case Configuration::Dipole:
        addCurves(section, *shape, "surfaces", "Flux surfaces", "r", "z", true);
        break;
    case Configuration::Stellarator: {
        const auto* frames = field<Array>(*shape, "frames");
        if (!frames || frames->empty()) frames = field<Array>(*shape, "sections");
        if (!frames) break;
        for (const auto& item : *frames) {
            const auto& cut = object(item);
            const auto* label = field<std::string>(cut, "label");
            PlotSection frame{label ? *label : std::to_string(plot.sections.size() + 1), {}};
            frame.series.push_back(curve(cut, "R", "Z", "Boundary"));
            addCurve(frame, cut, "wall", "Wall", "R", "Z");
            addCurves(frame, cut, "surfaces", "Flux surfaces", "R", "Z");
            plot.sections.push_back(std::move(frame));
        }
        break;
    }
    default: break;
    }
    if (!section.series.empty()) plot.sections.push_back(std::move(section));
    return plot;
}

PlotSnapshot profile(Configuration config, const Fields& inputs) {
    const char* rho = "Normalized radius ρ";
    if (config == Configuration::Tokamak || config == Configuration::Stellarator) rho = "ρ = √(V/Vp)";
    if (config == Configuration::Frc) rho = "ρ = r / rs";
    if (config == Configuration::Dipole) rho = "Log flux-tube volume ρ";
    auto density = curve(inputs, "rho", "density_profile", "n/n₀");
    auto temperature = curve(inputs, "rho", "temperature_profile", "T/T₀");
    density.color = 0xffb02e;
    temperature.color = 0x36e2c4;
    density.weight = temperature.weight = 2.6f;
    return {rho, "Normalized value", {{"", {std::move(density), std::move(temperature)}}}};
}

struct ScanAxis {
    std::vector<double> coordinates;
    std::string label;
    double scale;
};

ScanAxis scanAxis(const Pins& parameters, const Fields& fields, const Fields& grid, const char* axis, const char* key) {
    const auto* name = field<std::string>(fields, key);
    if (!name) name = field<std::string>(grid, key);
    const auto pin = name ? parameters.find(*name) : parameters.end();
    std::string unit = pin == parameters.end() ? "" : pin->second.unit;
    const bool density = name && (*name == "ni0" || *name == "n0");
    if (density) unit = "10²⁰ m⁻³";
    auto values = coordinates(fields, axis);
    const double scale = density ? 1e-20 : 1.0;
    for (auto& value : values) value *= scale;
    const bool ascending = values.front() < values.back();
    const auto outOfOrder = [ascending](double a, double b) { return ascending ? a >= b : a <= b; };
    if (values.size() < 2 || std::adjacent_find(values.begin(), values.end(), outOfOrder) != values.end())
        throw std::invalid_argument(std::string("POPCON axis ") + axis + " needs distinct, ordered scan coordinates");
    return {std::move(values), (name ? *name : axis) + (unit.empty() ? "" : " [" + unit + "]"), scale};
}

using Matrix = std::vector<std::vector<double>>;

Matrix matrix(const PinValue& value, std::size_t width, std::size_t height, bool mask = false) {
    const auto* rows = std::get_if<Array>(&value.data);
    if (!rows || rows->size() != height)
        throw std::invalid_argument("Scan matrix height must match y");
    Matrix result;
    result.reserve(height);
    for (const auto& row : *rows) {
        const auto* cells = std::get_if<Array>(&row.data);
        if (!cells || cells->size() != width)
            throw std::invalid_argument("Scan matrix width must match x");
        auto& samples = result.emplace_back();
        samples.reserve(width);
        for (const auto& cell : *cells) {
            if (mask) samples.push_back(std::get<bool>(cell.data) ? 1.0 : 0.0);
            else samples.push_back(cell.unset() ? std::numeric_limits<double>::quiet_NaN() : number(cell));
        }
    }
    return result;
}

void addContours(PlotSeries& series, const std::vector<double>& x, const std::vector<double>& y,
                 const Matrix& z, double level) {
    using Point = std::pair<double, double>;
    for (std::size_t row = 1; row < y.size(); ++row) {
        for (std::size_t col = 1; col < x.size(); ++col) {
            const std::array<double, 4> values{z[row-1][col-1], z[row-1][col], z[row][col], z[row][col-1]};
            if (!std::all_of(values.begin(), values.end(), [](double v) { return std::isfinite(v); })) continue;
            const std::array<Point, 4> corners{{
                {x[col-1], y[row-1]}, {x[col], y[row-1]}, {x[col], y[row]}, {x[col-1], y[row]}
            }};
            std::array<Point, 4> crossings;
            std::size_t count = 0;
            for (std::size_t edge = 0; edge < 4; ++edge) {
                const auto next = (edge + 1) % 4;
                if ((values[edge] >= level) == (values[next] >= level)) continue;
                const double t = (level - values[edge]) / (values[next] - values[edge]);
                const auto& [ax, ay] = corners[edge];
                const auto& [bx, by] = corners[next];
                crossings[count++] = {ax + t * (bx - ax), ay + t * (by - ay)};
            }
            if (count == 4) {
                // Resolve saddle cells using the bilinear interpolant's determinant.
                const auto a = values[0] - level, b = values[1] - level;
                const auto c = values[2] - level, d = values[3] - level;
                if (a * c < b * d) std::swap(crossings[1], crossings[3]);
            }
            for (std::size_t i = 0; i < count; ++i) {
                series.x.push_back(crossings[i].first);
                series.y.push_back(crossings[i].second);
            }
        }
    }
}

void addRegion(PlotSection& section, const std::vector<double>& x, const std::vector<double>& y, const Matrix& mask) {
    const auto edge = [](const std::vector<double>& axis, std::size_t index) {
        if (index == 0) return axis.front();
        if (index == axis.size()) return axis.back();
        return axis[index - 1] * 0.5 + axis[index] * 0.5;
    };
    PlotSeries cells{"Best region", PlotStyle::Cells, {}, {}, 0x36e2c4};
    for (std::size_t row = 0; row < y.size(); ++row) {
        for (std::size_t col = 0; col < x.size();) {
            if (mask[row][col] == 0.0) {
                ++col;
                continue;
            }
            const auto start = col++;
            while (col < x.size() && mask[row][col] != 0.0) ++col;
            cells.x.insert(cells.x.end(), {edge(x, start), edge(x, col)});
            cells.y.insert(cells.y.end(), {edge(y, row), edge(y, row + 1)});
        }
    }
    if (cells.x.empty()) return;
    section.series.push_back(std::move(cells));
    PlotSeries boundary{"Best region", PlotStyle::Segments, {}, {}, 0x36e2c4};
    addContours(boundary, x, y, mask, 0.5);
    if (!boundary.x.empty()) section.series.push_back(std::move(boundary));
}

PlotSnapshot popcon(const GraphMetadata& metadata, Configuration config, const Fields& inputs) {
    const auto* grid = field<Fields>(inputs, "grid");
    if (!grid) throw std::invalid_argument("Connect a scan or POPCON result to grid before drawing");
    const auto& parameters = metadata.definitions.at({config, NodeKind::Parameters}).ports.outputs;
    const auto x = scanAxis(parameters, inputs, *grid, "x", "xkey");
    const auto y = scanAxis(parameters, inputs, *grid, "y", "ykey");
    const auto [xMin, xMax] = std::minmax_element(x.coordinates.begin(), x.coordinates.end());
    const auto [yMin, yMax] = std::minmax_element(y.coordinates.begin(), y.coordinates.end());
    PlotSnapshot plot{x.label, y.label, {{}}, {{*xMin, *xMax, *yMin, *yMax}}};
    auto& section = plot.sections.front();
    auto& series = section.series;
    if (auto mask = inputs.find("mask"); mask != inputs.end())
        addRegion(section, x.coordinates, y.coordinates,
                  matrix(mask->second, x.coordinates.size(), y.coordinates.size(), true));
    bool hasSamples = false;
    for (const auto& spec : metadata.contours.at(config)) {
        const auto it = grid->find(spec.field);
        if (it == grid->end()) continue;
        const auto samples = matrix(it->second, x.coordinates.size(), y.coordinates.size());
        for (const auto& row : samples)
            hasSamples |= std::any_of(row.begin(), row.end(), [](double v) { return std::isfinite(v); });
        for (const auto level : spec.levels) {
            PlotSeries contours{spec.label, PlotStyle::Segments, {}, {}, spec.color, spec.weight, spec.visible, level};
            addContours(contours, x.coordinates, y.coordinates, samples, level / spec.scale);
            if (!contours.x.empty()) series.push_back(std::move(contours));
        }
    }
    if (!hasSamples) throw std::invalid_argument("The scan contains no valid POPCON contour samples");
    const auto operatingValue = [&](const char* key) -> const PinValue* {
        if (const auto it = inputs.find(key); it != inputs.end()) return &it->second;
        if (const auto it = grid->find(key); it != grid->end()) return &it->second;
        return nullptr;
    };
    const auto operatingX = operatingValue("x_value"), operatingY = operatingValue("y_value");
    if (operatingX && operatingY)
        series.push_back({"Operating point", PlotStyle::Points,
            {number(*operatingX) * x.scale}, {number(*operatingY) * y.scale}, 0xfacc15});
    return plot;
}
}

void validatePlotSnapshot(const PlotSnapshot& plot) {
    if (plot.sections.empty() || plot.sections.size() > static_cast<std::size_t>(std::numeric_limits<int>::max()))
        throw std::invalid_argument("The plot has no usable sections");
    const auto finite = [](double value) { return std::isfinite(value); };
    if (plot.scanBounds) {
        const auto& bounds = *plot.scanBounds;
        if (!std::all_of(bounds.begin(), bounds.end(), finite) || bounds[0] >= bounds[1] || bounds[2] >= bounds[3])
            throw std::invalid_argument("Invalid scan bounds");
    }
    for (const auto& section : plot.sections) {
        if (section.series.empty() && !plot.scanBounds)
            throw std::invalid_argument("The plot section has no drawable data");
        for (const auto& series : section.series) {
            if (series.label.empty() || series.x.empty() || series.x.size() != series.y.size() ||
                series.x.size() > static_cast<std::size_t>(std::numeric_limits<int>::max()) ||
                ((series.style == PlotStyle::Segments || series.style == PlotStyle::Cells) && series.x.size() % 2 != 0) ||
                !std::all_of(series.x.begin(), series.x.end(), finite) ||
                !std::all_of(series.y.begin(), series.y.end(), finite) ||
                !std::isfinite(series.weight) || series.weight <= 0.0f ||
                (series.level && !std::isfinite(*series.level)) ||
                (series.color && *series.color > 0xffffff))
                throw std::invalid_argument("Invalid plot series: " + series.label);
        }
    }
}

PlotSnapshotPtr makePlotSnapshot(const GraphMetadata& metadata, const GraphNode& node, const PinValue::Fields& inputs) {
    if (node.kind == NodeKind::PlotGeometry) return std::make_shared<PlotSnapshot>(geometry(node.config, inputs));
    if (node.kind == NodeKind::PlotProfile) return std::make_shared<PlotSnapshot>(profile(node.config, inputs));
    return std::make_shared<PlotSnapshot>(popcon(metadata, node.config, inputs));
}
}
