#include "UIProxy/NodeGraphUIProxy.hpp"

namespace fuse {
void NodeGraphUIProxy::prepareCatalog() {
    try {
        catalog_ = prepareCatalogSignal().value();
        catalogError_.clear();
        invalidate();
    } catch (const std::exception& error) { catalogError_ = error.what(); }
}
void NodeGraphUIProxy::activate() {
    selected_ = parent_ = plotFocus_ = 0;
    plotTabs_.clear();
    view_ = {};
    error_.clear();
    dirty_ = true;
}
void NodeGraphUIProxy::refresh() {
    if (!dirty_) return;
    dirty_ = false;
    try {
        view_ = viewSignal(selected_).value();
        for (auto tab = plotTabs_.begin(); tab != plotTabs_.end();) {
            const auto* plot = node(tab->first);
            if (!plot || !plot->plotSnapshot) tab = plotTabs_.erase(tab);
            else ++tab;
        }
        const auto* parent = node(parent_);
        if (parent_ && (!parent || parent->config == Configuration::Unconfigured)) {
            const auto previous = parent_;
            parent_ = parent ? parent->parent : 0;
            select(parent ? previous : 0);
        }
    } catch (const std::exception& e) { showError(e.what()); }
}
const NodeView* NodeGraphUIProxy::node(NodeId id) const {
    for (const auto& node : view_.nodes)
        if (node.id == id) return &node;
    return nullptr;
}
void NodeGraphUIProxy::select(NodeId id) {
    if (selected_ != id) { selected_ = id; dirty_ = true; error_.clear(); }
}
void NodeGraphUIProxy::enter(NodeId id) {
    const auto* n = node(id);
    if (!n || n->config == Configuration::Unconfigured) return;
    const auto kind = n->kind;
    if (kind != NodeKind::Popcon && kind != NodeKind::Group && kind != NodeKind::Point) return;
    parent_ = id;
    select(0);
}
void NodeGraphUIProxy::leave() {
    const auto current = parent_;
    const auto* n = node(current);
    parent_ = n ? n->parent : 0;
    select(current);
}
void NodeGraphUIProxy::edit(const GraphEdit& action) {
    error_.clear();
    try {
        const auto focus = editSignal(action).value();
        if (std::holds_alternative<CreateNode>(action)) select(focus);
    } catch (const std::exception& e) { showError(e.what()); }
}
void NodeGraphUIProxy::copyNode() {
    const auto* selected = node(selected_);
    if (!selected || selected->parent != parent_) return;
    error_.clear();
    try { copyNodeSignal(selected_); }
    catch (const std::exception& e) { showError(e.what()); }
}
NodeId NodeGraphUIProxy::pasteNode(Position position) {
    error_.clear();
    try {
        const auto id = pasteNodeSignal(parent_, position);
        if (id && *id) {
            select(*id);
            return *id;
        }
    } catch (const std::exception& e) { showError(e.what()); }
    return 0;
}
void NodeGraphUIProxy::play(NodeId id) {
    select(id);
    error_.clear();
    try { playSignal(id); }
    catch (const std::exception& e) { showError(e.what()); }
}
void NodeGraphUIProxy::drawPlot(NodeId id) {
    select(id);
    error_.clear();
    try { drawPlotSignal(id); invalidate(); }
    catch (const std::exception& e) { showError(e.what()); }
}
void NodeGraphUIProxy::showPlot(NodeId id) {
    const auto* plot = node(id);
    if (!plot || !plot->plotSnapshot) return;
    plotTabs_.try_emplace(id);
    plotFocus_ = id;
}
}
