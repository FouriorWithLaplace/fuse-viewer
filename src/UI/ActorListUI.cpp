#include "UI/ActorListUI.hpp"
#include "UI/ActorWidgets.hpp"

namespace fuse {
void ActorListUI::draw() {
    heading("Actors");
    ImGui::BeginChild("List");
    const auto selection = proxy_.selectedActor();
    const auto& actors = proxy_.actors();
    ImGuiListClipper rows;
    const auto count = static_cast<int>(actors.size());
    rows.Begin(count);
    while (rows.Step()) {
        for (int i = rows.DisplayStart; i < rows.DisplayEnd; ++i) {
            const auto& actor = actors[i];
            const auto label = actorLabel(actor);
            const auto id = actor.id;
            const auto idLabel = std::to_string(id);
            const bool selected = selection && selection->id == id;
            bool visible = actor.visible;
            ImGui::PushID(idLabel.c_str());
            const bool visibilityChanged = ImGui::Checkbox("##visible", &visible);
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Visible when selected");
            ImGui::SameLine();
            if (ImGui::Selectable(label.c_str(), selected)) proxy_.select(actor.id);
            ImGui::PopID();
            if (visibilityChanged) proxy_.setVisibilitySignal(id, visible);
        }
    }
    if (actors.empty()) ImGui::TextDisabled("No actors");
    ImGui::EndChild();
}
}
