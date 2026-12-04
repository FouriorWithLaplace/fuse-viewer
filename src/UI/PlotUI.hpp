#pragma once

#include "UIProxy/NodeGraphUIProxy.hpp"
#include <imgui.h>

struct ImPlotContext;

namespace fuse {
class PlotUI {
public:
    explicit PlotUI(NodeGraphUIProxy& proxy) : proxy_(proxy) {}
    ~PlotUI();
    PlotUI(const PlotUI&) = delete;
    PlotUI& operator=(const PlotUI&) = delete;
    void draw(ImGuiID viewportDock);
    void reset();

private:
    NodeGraphUIProxy& proxy_;
    ImPlotContext* context_ = nullptr;
};
}
