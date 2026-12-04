#include "UI/NodeDetailUI.hpp"
#include <imgui.h>
#include <imgui_stdlib.h>
#include <algorithm>
#include <charconv>
#include <cfloat>
#include <stdexcept>

namespace fuse {
namespace {
bool editsInline(PinType type) {
    return type == PinType::Number || type == PinType::Integer || type == PinType::String;
}

std::string summary(const PinValue& value) {
    if (const auto* array = std::get_if<PinValue::Array>(&value.data)) {
        auto count = std::to_string(array->size());
        if (!array->empty())
            if (const auto* row = std::get_if<PinValue::Array>(&array->front().data))
                count += " x " + std::to_string(row->size());
        return "[" + count + "]";
    }
    if (const auto* fields = std::get_if<PinValue::Fields>(&value.data))
        return "{" + std::to_string(fields->size()) + " fields}";
    if (value.unset()) return "Unset";
    if (const auto* text = std::get_if<std::string>(&value.data)) return *text;
    if (const auto* flag = std::get_if<bool>(&value.data)) return *flag ? "true" : "false";
    if (const auto* integer = std::get_if<std::int64_t>(&value.data)) return std::to_string(*integer);
    if (const auto* integer = std::get_if<std::uint64_t>(&value.data)) return std::to_string(*integer);
    char buffer[64];
    const auto result = std::to_chars(buffer, buffer + sizeof buffer, std::get<double>(value.data));
    return std::string(buffer, result.ptr);
}
void tree(const char* label, const PinValue& value) {
    const auto text = summary(value);
    const auto* fields = std::get_if<PinValue::Fields>(&value.data);
    const auto* array = std::get_if<PinValue::Array>(&value.data);
    if (!fields && !array) {
        ImGui::TextWrapped("%s: %s", label, text.c_str());
        return;
    }
    if (!ImGui::TreeNode(label, "%s  %s", label, text.c_str())) return;
    if (fields) {
        for (const auto& [key, field] : *fields) tree(key.c_str(), field);
    } else {
        for (std::size_t start = 0; start < array->size(); start += 64) {
            const bool paged = array->size() > 64;
            if (paged && !ImGui::TreeNode(std::to_string(start).c_str(), "[%zu .. %zu]", start,
                                         std::min(array->size(), start + 64) - 1)) continue;
            for (std::size_t i = start; i < std::min(array->size(), start + 64); i++)
                tree(std::to_string(i).c_str(), (*array)[i]);
            if (paged) ImGui::TreePop();
        }
    }
    ImGui::TreePop();
}
}
void NodeDetailUI::reset() {
    displayedNode_ = 0;
    editingNode_ = child_ = 0;
    renamingNode_ = 0;
    configuringNode_ = 0;
    pendingConfig_.reset();
    parentPin_.clear(); childPin_.clear(); filter_.clear();
    inlineTarget_.reset();
    openEdit_ = false;
}

void NodeDetailUI::connections(const std::string& pin, const PinDescriptor& desc) {
    if (ImGui::Button("Source")) ImGui::OpenPopup("Choose output");
    if (!ImGui::BeginPopup("Choose output")) return;
    const auto id = proxy_.selection();
    if (ImGui::Selectable("Disconnect")) proxy_.edit(DisconnectPin{{id, pin}});
    for (const auto& node : proxy_.view().nodes) {
        if (node.id == id || node.parent != proxy_.parent()) continue;
        for (const auto& [key, output] : node.pins.outputs) {
            if (!desc.compatibleWith(output)) continue;
            const auto label = "#" + std::to_string(node.id) + " " + name(node.kind) + " / " + key;
            if (ImGui::Selectable(label.c_str())) proxy_.edit(ConnectPins{{node.id, key}, {id, pin}, true});
        }
    }
    ImGui::EndPopup();
}
void NodeDetailUI::editableValue(const PinEndpoint& target, const PinDescriptor& desc, const PinDetail* detail) {
    const auto* value = detail ? &detail->value : nullptr;
    const auto current = value && !value->unset() ? summary(*value) : std::string{};
    const auto id = "##value_" + target.pin;
    ImGui::SetNextItemWidth(-FLT_MIN);
    if (!editsInline(desc.type)) {
        auto preview = current;
        const bool entered = ImGui::InputTextWithHint(id.c_str(), "Unset", &preview,
            ImGuiInputTextFlags_ReadOnly | ImGuiInputTextFlags_EnterReturnsTrue);
        if (entered || ImGui::IsItemClicked()) {
            editingNode_ = target.node;
            editingKey_ = target.pin;
            editingType_ = desc.type;
            editingValue_.clear();
            if (value && !value->unset() && desc.type != PinType::File)
                editingValue_ = proxy_.formatValue(*value);
            openEdit_ = true;
        }
    } else {
        const bool editing = inlineTarget_ && *inlineTarget_ == target;
        auto draft = editing ? inlineValue_ : current;
        const bool entered = ImGui::InputTextWithHint(id.c_str(), "Unset", &draft,
                                                      ImGuiInputTextFlags_EnterReturnsTrue);
        if (ImGui::IsItemActive()) {
            inlineTarget_ = target;
            inlineValue_ = draft;
        }
        if ((entered || ImGui::IsItemDeactivatedAfterEdit()) && draft != current) {
            try {
                auto parsed = desc.type == PinType::String ? PinValue{draft}
                    : draft.empty() ? PinValue{} : proxy_.parseValue(draft);
                proxy_.edit(SetPin{target, std::move(parsed)});
            } catch (const std::exception& error) { proxy_.showError(error.what()); }
        }
        if (ImGui::IsItemDeactivated() && inlineTarget_ && *inlineTarget_ == target)
            inlineTarget_.reset();
    }
    if (detail) ImGui::SetItemTooltip("%s", detail->source.c_str());
}

void NodeDetailUI::outputValue(const std::string& key, const PinValue* value) {
    auto text = value ? summary(*value) : std::string{};
    const auto id = "##output_" + key;
    ImGui::SetNextItemWidth(-FLT_MIN);
    ImGui::InputTextWithHint(id.c_str(), "Unavailable", &text, ImGuiInputTextFlags_ReadOnly);
    if (value && (std::holds_alternative<PinValue::Array>(value->data) ||
                  std::holds_alternative<PinValue::Fields>(value->data))) {
        if (ImGui::IsItemClicked()) ImGui::OpenPopup("Output value");
        if (ImGui::BeginPopup("Output value")) {
            tree(key.c_str(), *value);
            ImGui::EndPopup();
        }
    }
}

void NodeDetailUI::nodePins(const NodeView& node) {
    if (node.pins.inputs.empty() && node.pins.outputs.empty()) return;
    ImGui::PushID(static_cast<int>(node.id));
    ImGui::InputTextWithHint("##fields", "Filter fields", &filter_);
    if (!filter_.empty()) {
        ImGui::SameLine();
        if (ImGui::Button("Clear filter")) filter_.clear();
    }
    pins(node, false);
    pins(node, true);
    ImGui::PopID();
    editPopup();
}

void NodeDetailUI::pins(const NodeView& node, bool output) {
    const auto& ports = output ? node.pins.outputs : node.pins.inputs;
    if (ports.empty()) return;
    ImGui::PushID(output);
    if (ImGui::CollapsingHeader(output ? "Outputs" : "Inputs", ImGuiTreeNodeFlags_DefaultOpen))
        pinRows(node, ports, output);
    ImGui::PopID();
}

void NodeDetailUI::pinRows(const NodeView& node, const Pins& ports, bool output) {
    const auto& view = proxy_.view();
    const bool parameters = node.kind == NodeKind::Parameters;
    const bool resetToTemplate = !node.preset.empty();
    const bool actions = !output || (parameters && resetToTemplate);
    const auto matchesFilter = [&](const std::string& key) {
        return filter_.empty() || key.find(filter_) != std::string::npos;
    };
    if (std::none_of(ports.begin(), ports.end(), [&](const auto& entry) { return matchesFilter(entry.first); })) {
        ImGui::TextDisabled(output ? "No matching outputs" : "No matching inputs");
        return;
    }
    if (!ImGui::BeginTable("Pin values", actions ? 4 : 3, ImGuiTableFlags_SizingStretchProp)) return;
    ImGui::TableSetupColumn("Variable", ImGuiTableColumnFlags_WidthStretch, 1.0f);
    ImGui::TableSetupColumn("Value", ImGuiTableColumnFlags_WidthStretch, 1.25f);
    float unitWidth = 1.0f;
    for (const auto& [key, desc] : ports)
        if (matchesFilter(key)) unitWidth = std::max(unitWidth, ImGui::CalcTextSize(desc.unit.c_str()).x);
    ImGui::TableSetupColumn("Unit", ImGuiTableColumnFlags_WidthFixed, unitWidth);
    if (actions) {
        const auto& style = ImGui::GetStyle();
        const auto resetWidth = ImGui::CalcTextSize(resetToTemplate ? "Reset to template" : "Reset").x;
        const auto inputWidth = ImGui::CalcTextSize("Use input value").x;
        const auto sourceWidth = ImGui::CalcTextSize("Source").x + 2 * style.FramePadding.x;
        const auto width = output ? resetWidth : std::max(resetWidth, inputWidth) + sourceWidth + style.ItemSpacing.x;
        ImGui::TableSetupColumn("Actions", ImGuiTableColumnFlags_WidthFixed, width + 2 * style.FramePadding.x);
    }

    for (const auto& [key, desc] : ports) {
        if (!matchesFilter(key)) continue;
        const auto detail = view.detail.find(key);
        const auto* input = detail == view.detail.end() ? nullptr : &detail->second;
        const PinEndpoint target{node.id, key};
        ImGui::PushID(key.c_str());
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(key.c_str());
        if (!desc.description.empty()) ImGui::SetItemTooltip("%s", desc.description.c_str());
        ImGui::TableNextColumn();
        if (!output || parameters) {
            editableValue(target, desc, input);
        } else {
            const auto result = view.results.find(key);
            outputValue(key, result == view.results.end() ? nullptr : &result->second);
        }
        ImGui::TableNextColumn();
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(desc.unit.c_str());
        if (actions) {
            ImGui::TableNextColumn();
            const bool connected = !output && input && input->hasInputSource;
            const auto* label = connected ? "Use input value" : resetToTemplate ? "Reset to template" : "Reset";
            if (ImGui::Button(label)) proxy_.edit(ResetPin{target});
            if (connected) ImGui::SetItemTooltip("Restore the connected or mapped input value");
            if (!output) {
                ImGui::SameLine();
                connections(key, desc);
            }
        }
        ImGui::PopID();
    }
    ImGui::EndTable();
}

void NodeDetailUI::editPopup() {
    if (openEdit_) { ImGui::OpenPopup("Edit pin"); openEdit_ = false; }
    if (!ImGui::BeginPopupModal("Edit pin", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) return;
    ImGui::Text("%s (%s)", editingKey_.c_str(), name(editingType_));
    const bool file = editingType_ == PinType::File;
    if (file) ImGui::TextUnformatted("Equilibrium file path (contents are embedded in the project)");
    ImGui::SetNextItemWidth(360);
    if (editingType_ == PinType::Object || editingType_ == PinType::Matrix ||
        editingType_ == PinType::Vector || editingType_ == PinType::Tensor3 || editingType_ == PinType::BooleanMatrix)
        ImGui::InputTextMultiline("##value", &editingValue_, {360, 100});
    else ImGui::InputText("##value", &editingValue_);
    const PinEndpoint target{editingNode_, editingKey_};
    if (ImGui::Button(file ? "Embed" : "Apply")) {
        try {
            if (file) proxy_.edit(EmbedFile{target, editingValue_});
            else proxy_.edit(SetPin{target, proxy_.parseValue(editingValue_)});
            if (proxy_.error().empty()) ImGui::CloseCurrentPopup();
        } catch (const std::exception& e) { proxy_.showError(e.what()); }
    }
    ImGui::SameLine();
    if (!file && ImGui::Button("Unset")) {
        proxy_.edit(SetPin{target, {}});
        if (proxy_.error().empty()) ImGui::CloseCurrentPopup();
    }
    ImGui::SameLine();
    if (ImGui::Button("Cancel")) ImGui::CloseCurrentPopup();
    if (!proxy_.error().empty()) ImGui::TextWrapped("%s", proxy_.error().c_str());
    ImGui::EndPopup();
}
void NodeDetailUI::mappings(const NodeView& node) {
    if (!ImGui::CollapsingHeader("Subgraph mappings")) return;
    for (const auto& mapping : proxy_.view().mappings) {
        if (mapping.parent != node.id) continue;
        const auto label = std::string(name(mapping.direction)) + " " + mapping.pin + " / #" +
                           std::to_string(mapping.child.node) + "." + mapping.child.pin;
        ImGui::PushID(label.c_str());
        if (ImGui::SmallButton("Remove")) proxy_.edit(RemoveMapping{mapping});
        ImGui::SameLine();
        ImGui::TextUnformatted(label.c_str());
        ImGui::PopID();
    }
    if (ImGui::BeginCombo("Direction", name(mappingDir_))) {
        for (auto direction : {Direction::Input, Direction::Output})
            if (ImGui::Selectable(name(direction))) {
                mappingDir_ = direction;
                parentPin_.clear();
                childPin_.clear();
            }
        ImGui::EndCombo();
    }
    const auto& parentPins = node.pins.at(mappingDir_);
    ImGui::InputTextWithHint("##newpin", "New parent pin name", &newPin_);
    if (ImGui::BeginCombo("Parent pin", parentPin_.c_str())) {
        for (const auto& [key, pin] : parentPins)
            if (ImGui::Selectable(key.c_str())) parentPin_ = key;
        ImGui::EndCombo();
    }
    const auto childLabel = "#" + std::to_string(child_) + "." + childPin_;
    if (ImGui::BeginCombo("Child pin", childLabel.c_str())) {
        const auto parent = parentPins.find(parentPin_);
        for (const auto& child : proxy_.view().nodes) {
            if (child.parent != node.id) continue;
            for (const auto& [key, pin] : child.pins.at(mappingDir_)) {
                if (newPin_.empty() && (parent == parentPins.end() || !parent->second.compatibleWith(pin))) continue;
                const auto label = "#" + std::to_string(child.id) + "." + key;
                if (ImGui::Selectable(label.c_str())) { child_ = child.id; childPin_ = key; }
            }
        }
        ImGui::EndCombo();
    }
    if (!newPin_.empty() && ImGui::Button("Expose child pin")) {
        proxy_.edit(ExposePin{{node.id, mappingDir_, newPin_, {child_, childPin_}}});
        if (proxy_.error().empty()) newPin_.clear();
    }
    if (node.custom.at(mappingDir_).count(parentPin_) && ImGui::Button("Remove interface pin"))
        proxy_.edit(RemoveInterfacePin{node.id, mappingDir_, parentPin_});
    if (ImGui::Button("Add mapping"))
        proxy_.edit(AddMapping{{node.id, mappingDir_, parentPin_, {child_, childPin_}}});
}
void NodeDetailUI::configuration(NodeId id, NodeKind kind, Configuration config) {
    if (configuringNode_ != id) pendingConfig_.reset();
    if (ImGui::BeginCombo("Configuration", config == Configuration::Unconfigured ? "Choose configuration" : name(config))) {
        for (const auto& entry : proxy_.catalog().configurations) {
            if (std::find(entry.kinds.begin(), entry.kinds.end(), kind) == entry.kinds.end()) continue;
            if (ImGui::Selectable(name(entry.config), entry.config == config) && entry.config != config) {
                if (config == Configuration::Unconfigured) proxy_.edit(ConfigureNode{id, entry.config});
                else {
                    configuringNode_ = id;
                    pendingConfig_ = entry.config;
                }
            }
        }
        ImGui::EndCombo();
    }
    if (!pendingConfig_) return;
    ImGui::TextWrapped("Switch to %s? This resets the preset, overrides, connections and subgraph.",
                       name(*pendingConfig_));
    if (ImGui::Button("Change configuration")) {
        proxy_.edit(ConfigureNode{id, *pendingConfig_});
        if (proxy_.error().empty()) pendingConfig_.reset();
    }
    ImGui::SameLine();
    if (ImGui::Button("Cancel change")) pendingConfig_.reset();
}

void NodeDetailUI::nodeName(const NodeView& node) {
    ImGui::PushID(static_cast<int>(node.id));
    auto draft = renamingNode_ == node.id ? nameDraft_ : node.displayName;
    const bool submitted = ImGui::InputTextWithHint("Name", "Use default name", &draft,
                                                   ImGuiInputTextFlags_EnterReturnsTrue);
    if ((submitted || ImGui::IsItemDeactivatedAfterEdit()) && draft != node.displayName)
        proxy_.edit(RenameNode{node.id, draft});
    if (ImGui::IsItemActive()) {
        renamingNode_ = node.id;
        nameDraft_ = std::move(draft);
    } else {
        renamingNode_ = 0;
    }
    ImGui::PopID();
}

void NodeDetailUI::draw() {
    if (!proxy_.error().empty()) ImGui::TextWrapped("%s", proxy_.error().c_str());
    const auto* node = proxy_.node(proxy_.selection());
    const auto current = node && node->parent == proxy_.parent() ? node->id : 0;
    if (displayedNode_ != current) {
        displayedNode_ = current;
        filter_.clear();
        ImGui::SetScrollY(0.0f);
    }
    if (!node || node->parent != proxy_.parent()) {
        ImGui::TextDisabled("Select a node"); return;
    }
    const auto id = proxy_.selection();
    if (proxy_.view().selected != id) return;
    const auto kind = node->kind;
    const auto config = node->config;
    nodeName(*node);
    ImGui::TextDisabled("Type: %s", name(kind));
    configuration(id, kind, config);
    if (isPlot(kind)) {
        if (config == Configuration::Unconfigured) return;
        if (ImGui::Button("Draw")) proxy_.drawPlot(id);
        ImGui::SameLine();
        ImGui::BeginDisabled(!node->plotSnapshot);
        if (ImGui::Button("展示图片")) proxy_.showPlot(id);
        ImGui::EndDisabled();
        nodePins(*node);
        return;
    }
    if (config != Configuration::Unconfigured)
        ImGui::Text("Status: %s   Runs: %d", name(node->status), static_cast<int>(node->runs));
    if (!node->error.empty()) ImGui::TextWrapped("%s", node->error.c_str());
    if (config != Configuration::Unconfigured && kind != NodeKind::Parameters) {
        if (ImGui::Button("> Run")) proxy_.play(id);
        ImGui::SameLine();
    }
    if (kind != NodeKind::Parameters && ImGui::Button("Delete node")) proxy_.edit(DeleteNode{id});
    if (config == Configuration::Unconfigured) return;
    if (kind == NodeKind::Popcon || kind == NodeKind::Group || kind == NodeKind::Point) {
        if (ImGui::GetContentRegionAvail().x > 285.0f) ImGui::SameLine();
        if (ImGui::Button("Open subgraph")) proxy_.enter(id);
        mappings(*node);
    }
    const auto& currentPreset = node->preset;
    if (ImGui::BeginCombo("Preset", currentPreset.empty() ? "Without preset" : currentPreset.c_str())) {
        const auto preset = [&](const char* value) {
            if (ImGui::Selectable(*value ? value : "Without preset"))
                proxy_.edit(SetPreset{id, value});
        };
        preset("");
        for (const auto& option : proxy_.catalog().configurations)
            if (option.config == config)
                for (const auto& p : option.presets) preset(p.c_str());
        ImGui::EndCombo();
    }
    if (config == Configuration::Stellarator && node->pins.outputs.count("geometry_variants")
        && ImGui::BeginCombo("Preset geometry", "Apply variant")) {
        for (auto mode : {GeometryVariant::Simple, GeometryVariant::Axis, GeometryVariant::Boundary})
            if (ImGui::Selectable(name(mode))) proxy_.edit(SetGeometryVariant{id, mode});
        ImGui::EndCombo();
    }
    nodePins(*node);
}
}
