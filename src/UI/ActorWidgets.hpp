#pragma once

#include "Contracts/ActorContracts.hpp"
#include <imgui.h>
#include <string>

namespace fuse {
inline const ImVec4 muted{0.61f, 0.68f, 0.72f, 1};
inline void heading(const char* text) {
    ImGui::TextColored(muted, "%s", text);
    ImGui::Spacing();
}
inline std::string actorLabel(const ActorView& a) {
    const std::string name = shapeName(a.shape);
    const auto id = std::to_string(a.id);
    return name + "  " + id;
}
}
