#pragma once
#include "UIProxy/NodeGraphUIProxy.hpp"
#include <imgui_node_editor.h>
#include <map>
#include <string>
#include <tuple>

namespace fuse {
class NodeEditorUI {
public:
    explicit NodeEditorUI(NodeGraphUIProxy&);
    ~NodeEditorUI();
    NodeEditorUI(const NodeEditorUI&) = delete;
    NodeEditorUI& operator=(const NodeEditorUI&) = delete;
    void draw();
    void reset();
private:
    using Pin = std::tuple<NodeId, bool, std::string, bool>;
    std::uintptr_t pinId(const Pin&);
    void creationMenu();
    void drawNode(const NodeView&);
    void interactions();
    void drawPin(NodeId, bool output, const std::string&);
    void drawCompositePin(NodeId, Direction);
    bool visiblePin(NodeId, bool output, const std::string&) const;
    NodeGraphUIProxy& proxy_;
    ax::NodeEditor::EditorContext* editor_;
    std::map<Pin, std::uintptr_t> pins_;
    std::map<std::uintptr_t, Pin> endpoints_;
    std::map<std::uintptr_t, PinEndpoint> visibleLinks_;
    std::uintptr_t nextLinkId_ = std::uintptr_t{1} << 61;
    std::map<NodeId, ImVec2> positions_;
    std::map<std::pair<NodeId, Direction>, bool> expanded_;
    std::vector<NodeLink> brokenLinks_;
    NodeId lastParent_ = 0;
    NodeId contextNode_ = 0;
    NodeId pastedNode_ = 0;
    ImVec2 newPosition_{30, 30};
    std::string filter_;
    bool allPins_ = false;
    bool fit_ = false;
};
}
