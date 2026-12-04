#pragma once

#include <memory>
#include <cstdint>
#include <optional>
#include <array>
#include <string>
#include <tuple>
#include <vector>

namespace fuse {
enum class PlotStyle { Line, Points, Segments, Cells };
struct PlotSeries {
    std::string label;
    PlotStyle style;
    std::vector<double> x, y;
    std::optional<std::uint32_t> color;
    float weight = 1.6f;
    bool visible = true;
    std::optional<double> level;
    bool operator==(const PlotSeries& other) const {
        return std::tie(label, style, x, y, color, weight, visible, level) ==
               std::tie(other.label, other.style, other.x, other.y, other.color, other.weight, other.visible, other.level);
    }
};
struct PlotSection {
    std::string label;
    std::vector<PlotSeries> series;
    bool operator==(const PlotSection& other) const { return label == other.label && series == other.series; }
};
struct PlotSnapshot {
    std::string xLabel, yLabel;
    std::vector<PlotSection> sections;
    std::optional<std::array<double, 4>> scanBounds;
    bool operator==(const PlotSnapshot& other) const {
        return std::tie(xLabel, yLabel, sections, scanBounds) ==
               std::tie(other.xLabel, other.yLabel, other.sections, other.scanBounds);
    }
};
using PlotSnapshotPtr = std::shared_ptr<const PlotSnapshot>;
}
