#pragma once

#include "UI/ActorListUI.hpp"
#include "UI/CreateActorUI.hpp"
#include "UI/NodeDetailUI.hpp"
#include "UI/NodeEditorUI.hpp"
#include "UI/PlotUI.hpp"
#include "UI/ProjectUI.hpp"
#include "UIProxy/MainUIProxy.hpp"
#include <imgui.h>
#include <optional>

namespace fuse {
class MainUI {
public:
    explicit MainUI(MainUIProxy&);
    void resetProject();
    bool draw(bool close);
private:
    struct RotationDrag {
        glm::vec2 previous;
        glm::quat initialOrientation;
        glm::vec3 start;
        glm::vec3 axis{0, 0, 1};
        float angle = 0.0f;
        bool roll;
    };
    struct ViewportDrag {
        ImGuiMouseButton button;
        glm::dvec3 anchor;
        float previousY;
        std::optional<RotationDrag> rotation;
    };

    static RotationDrag beginRotation(const glm::vec2&, const ViewportCamera&, bool roll);
    static void rotateCamera(RotationDrag&, const glm::vec2&, ViewportCamera&);
    static void updateRotation(RotationDrag&, const glm::vec2&, ViewportCamera&);
    static void drawRotationTrace(ImDrawList&, const RotationDrag&, const ImVec2&, float,
                                  const ImVec2&, const ImVec2&);
    void drawViewport();

    ProjectUI projectUI_;
    CreateActorUI createActorUI_;
    ActorListUI actorListUI_;
    NodeDetailUI detailUI_;
    NodeEditorUI nodeEditorUI_;
    PlotUI plotUI_;
    MainUIProxy& proxy_;
    std::optional<ViewportDrag> viewportDrag_;
    ImDrawListSplitter viewportLayers_;
};
}
