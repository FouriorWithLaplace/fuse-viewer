#include "UI/CreateActorUI.hpp"
#include <imgui.h>

namespace fuse {
void CreateActorUI::draw(bool enabled) {
    if (ImGui::BeginMenu("Create", enabled)) {
        if (ImGui::MenuItem("Cube")) proxy_.createSignal(Cube{});
        if (ImGui::MenuItem("Triangular pyramid")) proxy_.createSignal(TriangularPyramid{});
        if (ImGui::MenuItem("Sphere")) proxy_.createSignal(Sphere{});
        ImGui::EndMenu();
    }
}
}
