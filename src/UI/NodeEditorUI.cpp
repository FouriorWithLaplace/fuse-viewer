#include "UI/NodeEditorUI.hpp"
#include <imgui_internal.h>
#include <imgui_stdlib.h>
#include <algorithm>
#include <cfloat>
#include <cmath>
#include <set>
#include <string_view>
#include <utility>
#include <vector>

namespace fuse {
namespace ed = ax::NodeEditor;
namespace {
constexpr float pinWidth = 14.0f;
constexpr float pinGap = 5.0f;
constexpr float columnGap = 20.0f;
constexpr float minimumCardWidth = 152.0f;

float textWidth(std::string_view text) {
    return ImGui::CalcTextSize(text.data(), text.data() + text.size()).x;
}

bool beginNodeMenu(const char* id) {
    if (!ImGui::IsPopupOpen(id)) return false;
    ImGui::SetNextWindowSizeConstraints({ImGui::GetFontSize() * 12.0f, 0}, {FLT_MAX, FLT_MAX});
    return ImGui::BeginPopup(id);
}

constexpr char vscLabel[] = "VSC";
void drawVscBadge() {
    constexpr float padding = 5.0f;
    const auto min = ImGui::GetCursorScreenPos();
    const ImVec2 size{textWidth(vscLabel) + 2 * padding, ImGui::GetTextLineHeight()};
    auto* draw = ImGui::GetWindowDrawList();
    draw->AddRectFilled(min, {min.x + size.x, min.y + size.y}, IM_COL32(29, 66, 70, 255), 3.0f);
    draw->AddText({min.x + padding, min.y}, IM_COL32(164, 232, 221, 255), vscLabel);
    ImGui::Dummy(size);
}

class CanvasFontDensity {
public:
    CanvasFontDensity() : original_(ImGui::GetCurrentContext()->CurrentPixelDensity) {
        if (!(ImGui::GetIO().BackendFlags & ImGuiBackendFlags_RendererHasTextures)) return;
        const auto fontSize = ImGui::GetFontSize();
        const auto screenDensity = original_ / ed::GetCurrentZoom();
        // Bake one atlas size per screen pixel step during smooth zooming.
        ImGui::SetPixelDensity(std::ceil(fontSize * screenDensity) / fontSize);
        active_ = true;
    }

    ~CanvasFontDensity() {
        if (active_) ImGui::SetPixelDensity(original_);
    }

private:
    float original_;
    bool active_ = false;
};

ed::NodeId canvasNode(NodeId id) { return ed::NodeId(id * 4 + 1); }
NodeId documentNode(ed::NodeId id) { return id.Get() / 4; }
ed::EditorContext* createCanvas() {
    ed::Config config;
    config.SettingsFile = nullptr;
    config.NavigateButtonIndex = ImGuiMouseButton_Middle;
    return ed::CreateEditor(&config);
}
}
NodeEditorUI::NodeEditorUI(NodeGraphUIProxy& proxy) : proxy_(proxy), editor_(createCanvas()) {}
NodeEditorUI::~NodeEditorUI() { ed::DestroyEditor(editor_); }

void NodeEditorUI::reset() {
    // Node IDs can be reused by the next document.
    auto* canvas = createCanvas();
    ed::DestroyEditor(editor_);
    editor_ = canvas;
    pins_.clear();
    endpoints_.clear();
    visibleLinks_.clear();
    positions_.clear();
    expanded_.clear();
    brokenLinks_.clear();
    lastParent_ = 0;
    contextNode_ = 0;
    pastedNode_ = 0;
    newPosition_ = {30, 30};
    filter_.clear();
    allPins_ = false;
    fit_ = false;
}

std::uintptr_t NodeEditorUI::pinId(const Pin& pin) {
    auto [it, inserted] = pins_.try_emplace(pin, (pins_.size() + 1) * 4 + 2);
    if (inserted) endpoints_.emplace(it->second, pin);
    return it->second;
}
void NodeEditorUI::creationMenu() {
    if (!ImGui::BeginMenu(vscLabel)) return;
    if (proxy_.catalog().kinds.empty()) {
        if (ImGui::MenuItem("Retry VSC initialization")) proxy_.prepareCatalog();
    } else {
        for (const auto& kind : proxy_.catalog().kinds) {
            if (ImGui::MenuItem(name(kind))) {
                proxy_.edit(CreateNode{kind, proxy_.parent(), {newPosition_.x, newPosition_.y},
                                       Configuration::Unconfigured, {}});
                newPosition_.x += 35;
                newPosition_.y += 35;
            }
        }
    }
    ImGui::EndMenu();
}
bool NodeEditorUI::visiblePin(NodeId id, bool output, const std::string& key) const {
    const auto* node = proxy_.node(id);
    if (!node) return false;
    const auto direction = output ? Direction::Output : Direction::Input;
    const auto& pins = node->pins.at(direction);
    const auto descriptor = pins.find(key);
    if (descriptor == pins.end()) return false;
    if (allPins_ || (!filter_.empty() && key.find(filter_) != std::string::npos)) return true;
    const auto expanded = expanded_.find({id, direction});
    return expanded != expanded_.end() && expanded->second;
}
void NodeEditorUI::drawPin(NodeId id, bool output, const std::string& key) {
    const auto color = output ? ImVec4(0.42f, 0.84f, 0.72f, 1) : ImVec4(0.60f, 0.78f, 1, 1);
    const auto connector = [&] {
        ed::BeginPin(ed::PinId(pinId({id, output, key, false})), output ? ed::PinKind::Output : ed::PinKind::Input);
        ImGui::Dummy({pinWidth, ImGui::GetTextLineHeight()});
        const auto min = ImGui::GetItemRectMin();
        const auto max = ImGui::GetItemRectMax();
        const ImVec2 center{(min.x + max.x) * 0.5f, (min.y + max.y) * 0.5f};
        ed::PinRect(min, max);
        ed::PinPivotRect(center, center);
        ImGui::GetWindowDrawList()->AddCircleFilled(center, 4.0f, ImGui::GetColorU32(color));
        ed::EndPin();
    };
    if (!output) {
        connector();
        ImGui::SameLine(0, pinGap);
    }
    ImGui::TextColored(color, "%s", key.c_str());
    if (output) {
        ImGui::SameLine(0, pinGap);
        connector();
    }
}
void NodeEditorUI::drawCompositePin(NodeId id, Direction direction) {
    const bool output = direction == Direction::Output;
    const auto color = output ? ImVec4(0.42f, 0.84f, 0.72f, 1) : ImVec4(0.60f, 0.78f, 1, 1);
    ed::BeginPin(ed::PinId(pinId({id, output, {}, true})),
                 output ? ed::PinKind::Output : ed::PinKind::Input);
    ImGui::Dummy({pinWidth, ImGui::GetTextLineHeight()});
    const auto min = ImGui::GetItemRectMin();
    const auto max = ImGui::GetItemRectMax();
    const ImVec2 center{(min.x + max.x) * 0.5f, (min.y + max.y) * 0.5f};
    ed::PinRect(min, max);
    ed::PinPivotRect(center, center);
    ImGui::GetWindowDrawList()->AddCircleFilled(center, 4.5f, ImGui::GetColorU32(color));
    ed::EndPin();
}
void NodeEditorUI::drawNode(const NodeView& node) {
    const auto id = node.id;
    ImVec2 saved(static_cast<float>(node.position.x), static_cast<float>(node.position.y));
    const auto previous = positions_.find(id);
    if (previous == positions_.end() || previous->second.x != saved.x || previous->second.y != saved.y)
        ed::SetNodePosition(canvasNode(id), saved);
    positions_[id] = saved;
    ed::BeginNode(canvasNode(id));
    ImGui::PushID(static_cast<int>(id));
    ImGui::BeginGroup();
    if (id == proxy_.selection()) ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.50f, 0.85f, 1.0f, 1.0f));
    ImGui::TextUnformatted(node.displayName.c_str());
    if (id == proxy_.selection()) ImGui::PopStyleColor();
    ImGui::SameLine();
    drawVscBadge();
    const auto config = node.config;
    const auto& preset = node.preset;
    if (config == Configuration::Unconfigured)
        ImGui::TextDisabled("%s / Choose configuration in Detail", name(node.kind));
    else if (preset.empty()) ImGui::TextDisabled("%s / %s", name(node.kind), name(config));
    else ImGui::TextDisabled("%s / %s / %s", name(node.kind), name(config), preset.c_str());
    if (config != Configuration::Unconfigured && node.kind != NodeKind::Parameters) {
        if (ImGui::SmallButton(isPlot(node.kind) ? "Draw" : "> Run")) {
            if (isPlot(node.kind)) proxy_.drawPlot(id);
            else proxy_.play(id);
        }
        ImGui::SameLine();
        ImGui::TextUnformatted(isPlot(node.kind) ? (node.plotSnapshot ? "Ready" : "Not drawn") : name(node.status));
    }
    ImGui::EndGroup();
    const auto headerWidth = ImGui::GetItemRectSize().x;
    const auto visible = [&](const Pins& pins, bool output) {
        std::vector<const std::string*> labels;
        for (const auto& [key, descriptor] : pins)
            if (visiblePin(id, output, key)) labels.push_back(&key);
        return labels;
    };
    const auto inputs = visible(node.pins.inputs, false);
    const auto outputs = visible(node.pins.outputs, true);
    const auto inputExpanded = expanded_[{id, Direction::Input}];
    const auto outputExpanded = expanded_[{id, Direction::Output}];
    const auto inputLabel = std::string(inputExpanded ? "v input" : "> input") + "##input-expand";
    const auto outputLabel = std::string(outputExpanded ? "v output" : "> output") + "##output-expand";
    const auto inputToggleWidth = node.pins.inputs.empty() ? 0.0f
        : textWidth(inputExpanded ? "v input" : "> input") + ImGui::GetStyle().FramePadding.x * 2.0f + pinWidth + pinGap;
    const auto outputToggleWidth = node.pins.outputs.empty() ? 0.0f
        : textWidth(outputExpanded ? "v output" : "> output") + ImGui::GetStyle().FramePadding.x * 2.0f + pinWidth + pinGap;
    const auto columnWidth = [](const auto& labels) {
        float width = 0;
        for (const auto* key : labels) width = std::max(width, textWidth(*key) + pinWidth + pinGap);
        return width;
    };
    const auto inputWidth = std::max(columnWidth(inputs), inputToggleWidth);
    const auto outputWidth = std::max(columnWidth(outputs), outputToggleWidth);
    const auto gap = inputWidth > 0.0f && outputWidth > 0.0f ? columnGap : 0.0f;
    const auto cardWidth = std::max({headerWidth, minimumCardWidth, inputWidth + gap + outputWidth});
    const auto pinOrigin = ImGui::GetCursorScreenPos();
    if (!inputs.empty() || inputToggleWidth > 0.0f) {
        ImGui::BeginGroup();
        drawCompositePin(id, Direction::Input);
        ImGui::SameLine(0, pinGap);
        if (ImGui::SmallButton(inputLabel.c_str())) expanded_[{id, Direction::Input}] = !inputExpanded;
        ImGui::NewLine();
        for (const auto* key : inputs) drawPin(id, false, *key);
        ImGui::EndGroup();
    }
    if (!outputs.empty() || outputToggleWidth > 0.0f) {
        if (!inputs.empty() || inputToggleWidth > 0.0f) ImGui::SameLine();
        ImGui::SetCursorScreenPos({pinOrigin.x, pinOrigin.y});
        ImGui::BeginGroup();
        const auto left = ImGui::GetCursorPosX();
        ImGui::SetCursorPosX(left + cardWidth - outputToggleWidth);
        if (ImGui::SmallButton(outputLabel.c_str())) expanded_[{id, Direction::Output}] = !outputExpanded;
        ImGui::SameLine(0, pinGap);
        drawCompositePin(id, Direction::Output);
        ImGui::NewLine();
        for (const auto* key : outputs) {
            ImGui::SetCursorPosX(left + cardWidth - pinWidth - pinGap - textWidth(*key));
            drawPin(id, true, *key);
        }
        ImGui::EndGroup();
    }
    if (inputs.empty() && outputs.empty()) ImGui::Dummy({cardWidth, 0});
    ImGui::PopID();
    ed::EndNode();
}

void NodeEditorUI::interactions() {
    if (ed::BeginCreate()) {
        ed::PinId start, end;
        if (ed::QueryNewLink(&start, &end) && start && end) {
            auto a = endpoints_.at(start.Get()), b = endpoints_.at(end.Get());
            if (!std::get<1>(a)) std::swap(a, b);
            if (!std::get<1>(a) || std::get<1>(b) || std::get<3>(a) != std::get<3>(b)) ed::RejectNewItem();
            else if (ed::AcceptNewItem()) {
                const NodeLink connected{{std::get<0>(a), std::get<2>(a), std::get<3>(a)},
                                          {std::get<0>(b), std::get<2>(b), std::get<3>(b)}, false};
                brokenLinks_.erase(std::remove_if(brokenLinks_.begin(), brokenLinks_.end(), [&](const auto& link) {
                    return connected.to.composite ? link.to.node == connected.to.node : link.to == connected.to;
                }), brokenLinks_.end());
                proxy_.edit(ConnectPins{connected.from, connected.to, true});
            }
        }
    }
    ed::EndCreate();
    if (ed::BeginDelete()) {
        ed::NodeId node;
        while (ed::QueryDeletedNode(&node))
            if (ed::AcceptDeletedItem(false)) proxy_.edit(DeleteNode{documentNode(node)});
        ed::LinkId link;
        while (ed::QueryDeletedLink(&link)) {
            if (ed::AcceptDeletedItem()) {
                const auto target = visibleLinks_.at(link.Get());
                for (const auto& existing : proxy_.view().links)
                    if (target.composite ? existing.to.node == target.node : existing.to == target)
                        brokenLinks_.push_back(existing);
                proxy_.edit(DisconnectPin{target});
            }
        }
    }
    ed::EndDelete();
}
void NodeEditorUI::draw() {
    const auto parent = proxy_.parent();
    if (parent) {
        if (ImGui::Button("< Parent")) { proxy_.leave(); return; }
        ImGui::SameLine(); ImGui::Text("Subgraph #%llu", static_cast<unsigned long long>(parent)); ImGui::SameLine();
    }
    if (ImGui::Button("+ Node")) ImGui::OpenPopup("AddNodeToolbar");
    if (beginNodeMenu("AddNodeToolbar")) { creationMenu(); ImGui::EndPopup(); }
    ImGui::SameLine(); if (ImGui::Button("Fit")) fit_ = true;
    ImGui::SameLine(); ImGui::Checkbox("All pins", &allPins_);
    ImGui::SameLine(); ImGui::SetNextItemWidth(130);
    ImGui::InputTextWithHint("##pinfilter", "Find pin", &filter_);
    const bool editingText = ImGui::GetIO().WantTextInput || ImGui::IsItemActive();
    if (!proxy_.error().empty()) ImGui::TextWrapped("%s", proxy_.error().c_str());
    const bool copy = !editingText && ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_C);
    const bool paste = !editingText && ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_V);
    const auto canvasOrigin = ImGui::GetCursorScreenPos();
    const auto canvasSize = ImGui::GetContentRegionAvail();
    auto pastePosition = ImGui::GetMousePos();
    if (!ImGui::IsMouseHoveringRect(canvasOrigin, {canvasOrigin.x + canvasSize.x, canvasOrigin.y + canvasSize.y}))
        pastePosition = {canvasOrigin.x + canvasSize.x * 0.5f, canvasOrigin.y + canvasSize.y * 0.5f};
    ed::SetCurrentEditor(editor_);
    if (parent != lastParent_) {
        ed::ClearSelection(); positions_.clear(); fit_ = true; lastParent_ = parent;
    }
    ed::Begin("NodeCanvas");
    const auto& nodes = proxy_.view().nodes;
    const auto& activeLinks = proxy_.view().links;
    brokenLinks_.erase(std::remove_if(brokenLinks_.begin(), brokenLinks_.end(), [&](const auto& broken) {
        return std::find_if(activeLinks.begin(), activeLinks.end(), [&](const auto& link) {
            return link.from == broken.from && link.to == broken.to;
        }) != activeLinks.end();
    }), brokenLinks_.end());
    {
        const CanvasFontDensity fontDensity;
        for (const auto& n : nodes)
            if (n.parent == parent) drawNode(n);
    }
    if (const auto pasted = std::exchange(pastedNode_, 0); pasted && proxy_.selection() == pasted && proxy_.node(pasted))
        ed::SelectNode(canvasNode(pasted));
    visibleLinks_.clear();
    nextLinkId_ = std::uintptr_t{1} << 61;
    std::set<std::pair<Pin, Pin>> drawnLinks;
    std::set<std::pair<Pin, Pin>> drawnBrokenLinks;
    const auto drawConnection = [&](const NodeLink& link, bool broken) {
        const auto* fromNode = proxy_.node(link.from.node);
        const auto* toNode = proxy_.node(link.to.node);
        if (!fromNode || !toNode || fromNode->parent != parent || toNode->parent != parent) return;
        const bool showOutputParameters = visiblePin(link.from.node, true, link.from.pin);
        const bool showInputParameters = visiblePin(link.to.node, false, link.to.pin);
        const Pin from{link.from.node, true, showOutputParameters ? link.from.pin : std::string{}, !showOutputParameters};
        const Pin to{link.to.node, false, showInputParameters ? link.to.pin : std::string{}, !showInputParameters};
        if (broken) {
            if (!drawnBrokenLinks.emplace(from, to).second) return;
        } else if (!drawnLinks.emplace(from, to).second) {
            return;
        }
        const auto start = pinId(from);
        const auto end = pinId(to);
        const auto linkId = nextLinkId_++;
        visibleLinks_.emplace(linkId, std::get<3>(to)
            ? PinEndpoint{std::get<0>(to), {}, true}
            : PinEndpoint{std::get<0>(to), std::get<2>(to)});
        ed::Link(ed::LinkId(linkId), ed::PinId(start), ed::PinId(end),
                 broken ? ImVec4(1.0f, 0.18f, 0.18f, 1.0f) : ImVec4(1, 1, 1, 1), broken ? 2.5f : 1.0f);
    };
    for (const auto& link : proxy_.view().links) drawConnection(link, false);
    for (const auto& link : brokenLinks_) drawConnection(link, true);
    interactions();
    if (fit_) { ed::NavigateToContent(0); fit_ = false; }
    if (ed::HasSelectionChanged()) {
        ed::NodeId selected;
        if (ed::GetSelectedNodes(&selected, 1)) proxy_.select(documentNode(selected));
    }
    if (copy) proxy_.copyNode();
    if (paste) {
        const auto pos = ed::ScreenToCanvas(pastePosition);
        Position target{pos.x + 24.0, pos.y + 24.0};
        const auto overlapsOrigin = [&](const NodeView& node) {
            return node.parent == parent && std::abs(node.position.x - target.x) < 24.0 &&
                   std::abs(node.position.y - target.y) < 24.0;
        };
        for (std::size_t i = 0; i < nodes.size() && std::any_of(nodes.begin(), nodes.end(), overlapsOrigin); ++i) {
            target.x += 24.0;
            target.y += 24.0;
        }
        pastedNode_ = proxy_.pasteNode(target);
    }
    const auto opened = ed::GetDoubleClickedNode();
    if (opened) proxy_.enter(documentNode(opened));
    if (ImGui::IsMouseReleased(ImGuiMouseButton_Left)) {
        MoveNodes move;
        for (const auto& n : nodes) {
            if (n.parent != parent) continue;
            const auto id = n.id;
            auto pos = ed::GetNodePosition(canvasNode(id));
            if (std::abs(pos.x - positions_[id].x) > 0.5f || std::abs(pos.y - positions_[id].y) > 0.5f)
                move.nodes.push_back({id, {pos.x, pos.y}});
        }
        if (!move.nodes.empty()) proxy_.edit(move);
    }
    ed::Suspend();
    ed::NodeId contextNode;
    if (ed::ShowNodeContextMenu(&contextNode)) {
        contextNode_ = documentNode(contextNode);
        ImGui::OpenPopup("NodeContext");
    } else if (ed::ShowBackgroundContextMenu()) {
        newPosition_ = ed::ScreenToCanvas(ImGui::GetMousePos());
        ImGui::OpenPopup("AddNode");
    }
    if (beginNodeMenu("NodeContext")) {
        const auto* node = proxy_.node(contextNode_);
        if (node && node->parent == parent && ImGui::MenuItem("Delete node"))
            proxy_.edit(DeleteNode{contextNode_});
        ImGui::EndPopup();
    }
    if (beginNodeMenu("AddNode")) { creationMenu(); ImGui::EndPopup(); }
    ed::Resume(); ed::End(); ed::SetCurrentEditor(nullptr);
}
}
