#include "UI/PlotUI.hpp"
#include <implot.h>
#include <cmath>

namespace fuse {
namespace {
ImVec4 plotColor(std::uint32_t rgb) {
    return {((rgb >> 16) & 255) / 255.0f, ((rgb >> 8) & 255) / 255.0f, (rgb & 255) / 255.0f, 1.0f};
}

void drawSeries(const PlotSeries& item) {
    ImPlot::HideNextItem(!item.visible);
    const auto* label = item.label.c_str();
    const auto count = static_cast<int>(item.x.size());
    ImPlotSpec spec;
    spec.LineWeight = item.weight;
    if (item.color) spec.LineColor = plotColor(*item.color);
    switch (item.style) {
    case PlotStyle::Line:
        ImPlot::PlotLine(label, item.x.data(), item.y.data(), count, spec);
        break;
    case PlotStyle::Points:
        spec.Marker = ImPlotMarker_Diamond;
        spec.MarkerSize = 5.0f;
        spec.MarkerFillColor = spec.LineColor;
        spec.MarkerLineColor = spec.LineColor;
        ImPlot::PlotScatter(label, item.x.data(), item.y.data(), count, spec);
        break;
    case PlotStyle::Segments:
        spec.Flags = ImPlotLineFlags_Segments;
        ImPlot::PlotLine(label, item.x.data(), item.y.data(), count, spec);
        break;
    case PlotStyle::Cells: {
        ImPlot::PlotDummy(label, spec);
        if (ImPlot::IsItemHidden(label)) break;
        auto fill = ImPlot::GetLastItemColor();
        fill.w = 0.20f;
        auto* drawList = ImPlot::GetPlotDrawList();
        ImPlot::PushPlotClipRect();
        for (int i = 0; i < count; i += 2) {
            const auto a = ImPlot::PlotToPixels(item.x[i], item.y[i]);
            const auto b = ImPlot::PlotToPixels(item.x[i + 1], item.y[i + 1]);
            drawList->AddRectFilled({std::min(a.x, b.x), std::min(a.y, b.y)},
                {std::max(a.x, b.x), std::max(a.y, b.y)}, ImGui::ColorConvertFloat4ToU32(fill));
        }
        ImPlot::PopPlotClipRect();
        break;
    }
    }
}

void drawHover(const PlotSection& section) {
    if (!ImPlot::IsPlotHovered() || ImGui::IsMouseDown(ImGuiMouseButton_Left) ||
        ImGui::IsMouseDown(ImGuiMouseButton_Right)) return;
    const auto mouse = ImGui::GetMousePos();
    double best = 8.0 * 8.0;
    const PlotSeries* nearest = nullptr;
    ImVec2 closest;
    for (const auto& item : section.series) {
        if (item.style == PlotStyle::Cells || ImPlot::IsItemHidden(item.label.c_str())) continue;
        const std::size_t step = item.style == PlotStyle::Segments ? 2 : 1;
        for (std::size_t i = 0; i < item.x.size(); i += step) {
            const bool isPoint = item.style == PlotStyle::Points;
            const auto j = isPoint ? i : std::min(i + 1, item.x.size() - 1);
            const auto a = ImPlot::PlotToPixels(item.x[i], item.y[i]);
            const auto b = isPoint ? a : ImPlot::PlotToPixels(item.x[j], item.y[j]);
            const double ax = a.x - mouse.x, ay = a.y - mouse.y;
            const double dx = b.x - a.x, dy = b.y - a.y;
            const double length = dx * dx + dy * dy;
            const auto t = length > 0 ? std::clamp(-(ax * dx + ay * dy) / length, 0.0, 1.0) : 0.0;
            const auto px = ax + t * dx, py = ay + t * dy;
            const auto distance = px * px + py * py;
            if (distance >= best || !std::isfinite(distance)) continue;
            best = distance;
            nearest = &item;
            closest = {mouse.x + static_cast<float>(px), mouse.y + static_cast<float>(py)};
        }
    }
    if (nearest && ImGui::BeginTooltip()) {
        if (nearest->level) ImGui::Text("%s = %.5g", nearest->label.c_str(), *nearest->level);
        else ImGui::TextUnformatted(nearest->label.c_str());
        const auto point = ImPlot::PixelsToPlot(closest);
        ImGui::Text("%.6g, %.6g", point.x, point.y);
        ImGui::EndTooltip();
    }
}

void drawPlot(const NodeView& node, int section) {
    const auto& plot = *node.plotSnapshot;
    ImPlotFlags flags = ImPlotFlags_Crosshairs;
    if (node.kind == NodeKind::PlotGeometry) flags |= ImPlotFlags_Equal;
    if (!ImPlot::BeginPlot("##chart", {-1.0f, -1.0f}, flags)) return;
    ImPlot::SetupAxes(plot.xLabel.c_str(), plot.yLabel.c_str());
    ImPlot::SetupLegend(ImPlotLocation_NorthEast);
    if (plot.scanBounds) {
        const auto& b = *plot.scanBounds;
        ImPlot::SetupAxesLimits(b[0], b[1], b[2], b[3]);
        // Include the entire scan in auto-fit, even when no visible level crosses it.
        const double x[]{b[0], b[1]}, y[]{b[2], b[3]};
        ImPlotSpec extent;
        extent.Flags = ImPlotItemFlags_NoLegend;
        extent.LineColor = {0, 0, 0, 0};
        ImPlot::PlotLine("##scan-bounds", x, y, 2, extent);
    }
    const auto& contents = plot.sections[section];
    for (const auto& item : contents.series) drawSeries(item);
    drawHover(contents);
    ImPlot::EndPlot();
}
}

PlotUI::~PlotUI() { reset(); }

void PlotUI::reset() {
    if (context_) ImPlot::DestroyContext(context_);
    context_ = nullptr;
}

void PlotUI::draw(ImGuiID viewportDock) {
    const auto& tabs = proxy_.plotTabs();
    if (tabs.empty()) return;
    if (!context_) context_ = ImPlot::CreateContext();
    const auto focus = proxy_.takePlotFocus();
    for (auto tab = tabs.begin(); tab != tabs.end();) {
        const auto [id, state] = *tab++;
        const auto* node = proxy_.node(id);
        if (!node || !node->plotSnapshot) continue;
        const auto window = node->displayName + "###Plot-" + std::to_string(id);
        if (viewportDock) ImGui::SetNextWindowDockID(viewportDock, ImGuiCond_Appearing);
        if (id == focus) ImGui::SetNextWindowFocus();
        bool open = true;
        if (ImGui::Begin(window.c_str(), &open, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) {
            const auto& sections = node->plotSnapshot->sections;
            const auto last = static_cast<int>(sections.size()) - 1;
            int section = std::clamp(state.section, 0, last);
            if (last > 0) {
                ImGui::SliderInt("Section", &section, 0, last, "%d", ImGuiSliderFlags_AlwaysClamp);
                ImGui::SameLine();
                ImGui::TextUnformatted(sections[section].label.c_str());
                if (section != state.section) proxy_.setPlotSection(id, section);
            }
            drawPlot(*node, section);
        }
        ImGui::End();
        if (!open) proxy_.closePlot(id);
    }
}
}
