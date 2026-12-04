#pragma once
#include "Contracts/GraphContracts.hpp"
#include <boost/signals2/signal.hpp>
#include <cstdint>
#include <string>
#include <utility>

namespace fuse {
class NodeGraphUIProxy {
public:
    struct PlotTab { int section = 0; };

    boost::signals2::signal<GraphCatalog()> prepareCatalogSignal;
    boost::signals2::signal<GraphView(NodeId)> viewSignal;
    boost::signals2::signal<NodeId(const GraphEdit&)> editSignal;
    boost::signals2::signal<void(NodeId)> copyNodeSignal;
    boost::signals2::signal<NodeId(NodeId, Position)> pasteNodeSignal;
    boost::signals2::signal<void(NodeId)> playSignal;
    boost::signals2::signal<void(NodeId)> drawPlotSignal;

    boost::signals2::signal<PinValue(const std::string&)> parseValueSignal;
    boost::signals2::signal<std::string(const PinValue&)> formatValueSignal;
    PinValue parseValue(const std::string& text) { return parseValueSignal(text).value(); }
    std::string formatValue(const PinValue& value) { return formatValueSignal(value).value(); }

    void prepareCatalog();
    void activate();
    void invalidate() { dirty_ = true; }
    void refresh();
    void edit(const GraphEdit& action);
    void copyNode();
    NodeId pasteNode(Position);
    void play(NodeId);
    void drawPlot(NodeId);
    void showPlot(NodeId);
    void closePlot(NodeId id) { plotTabs_.erase(id); }
    const std::map<NodeId, PlotTab>& plotTabs() const { return plotTabs_; }
    void setPlotSection(NodeId id, int section) { plotTabs_.at(id).section = section; }
    NodeId takePlotFocus() { return std::exchange(plotFocus_, 0); }
    void select(NodeId);
    void enter(NodeId);
    void leave();
    void showError(std::string error) { error_ = std::move(error); }
    const std::string& error() const { return error_.empty() ? catalogError_ : error_; }
    const GraphCatalog& catalog() const { return catalog_; }
    const GraphView& view() const { return view_; }
    const NodeView* node(NodeId) const;
    NodeId selection() const { return selected_; }
    NodeId parent() const { return parent_; }
private:
    GraphCatalog catalog_;
    GraphView view_;
    NodeId selected_ = 0, parent_ = 0;
    std::map<NodeId, PlotTab> plotTabs_;
    NodeId plotFocus_ = 0;
    std::string error_, catalogError_;
    bool dirty_ = true;
};
}
