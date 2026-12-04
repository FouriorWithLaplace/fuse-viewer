#pragma once
#include "UIProxy/NodeGraphUIProxy.hpp"
#include <optional>

namespace fuse {
class NodeDetailUI {
public:
    explicit NodeDetailUI(NodeGraphUIProxy& proxy) : proxy_(proxy) {}
    void draw();
    void reset();
private:
    void nodePins(const NodeView&);
    void pins(const NodeView& node, bool output);
    void pinRows(const NodeView&, const Pins&, bool output);
    void editableValue(const PinEndpoint&, const PinDescriptor&, const PinDetail*);
    void outputValue(const std::string&, const PinValue*);
    void editPopup();
    void connections(const std::string& pin, const PinDescriptor& desc);
    void mappings(const NodeView& node);
    void configuration(NodeId id, NodeKind kind, Configuration config);
    void nodeName(const NodeView&);
    NodeGraphUIProxy& proxy_;
    NodeId displayedNode_ = 0;
    NodeId renamingNode_ = 0;
    std::string nameDraft_;
    NodeId editingNode_ = 0;
    std::string editingKey_, editingValue_, filter_;
    PinType editingType_ = PinType::Number;
    std::optional<PinEndpoint> inlineTarget_;
    std::string inlineValue_;
    std::string parentPin_, childPin_, newPin_;
    Direction mappingDir_ = Direction::Input;
    NodeId child_ = 0;
    NodeId configuringNode_ = 0;
    std::optional<Configuration> pendingConfig_;
    bool openEdit_ = false;
};
}
