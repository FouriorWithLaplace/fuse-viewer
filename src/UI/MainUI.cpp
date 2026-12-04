#include "UI/MainUI.hpp"
#include "UI/ActorListUI.hpp"
#include "UI/CreateActorUI.hpp"
#include "UI/NodeEditorUI.hpp"
#include "UI/NodeDetailUI.hpp"
#include "UI/ProjectUI.hpp"
#include <glm/gtc/constants.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <imgui.h>
#include <imgui_internal.h>
#include <ImGuizmo.h>
#include <algorithm>
#include <cmath>
#include <optional>
#include <utility>

namespace fuse {
MainUI::RotationDrag MainUI::beginRotation(const glm::vec2& point, const ViewportCamera& camera,
                           bool roll) {
    const auto surfacePoint = roll ? glm::normalize(point) : point;
    const auto start = trackballHit(surfacePoint);
    return {point, camera.orientation(), start, {0, 0, 1}, 0.0f, roll};
}

void MainUI::rotateCamera(RotationDrag& drag, const glm::vec2& point, ViewportCamera& camera) {
    if (drag.roll) {
        const auto from = glm::normalize(drag.previous);
        const auto to = glm::normalize(point);
        const float cross = from.x * to.y - from.y * to.x;
        drag.angle += std::atan2(cross, glm::dot(from, to));
    } else {
        const auto end = trackballHit(point);
        const auto cross = glm::cross(drag.start, end);
        const float sine = glm::length(cross);
        const float cosine = glm::dot(drag.start, end);
        const float previousAngle = drag.angle;
        drag.angle = std::atan2(sine, cosine);
        if (sine > 1e-6f) {
            drag.axis = cross / sine;
        } else if (cosine < 0.0f && previousAngle < 1e-6f) {
            drag.axis = glm::normalize(glm::cross(drag.start, glm::vec3(0, 0, 1)));
        }
    }
    drag.previous = point;
    const auto rotation = glm::angleAxis(drag.angle, drag.axis);
    camera.orbit(drag.initialOrientation, rotation);
}

void MainUI::updateRotation(RotationDrag& drag, const glm::vec2& point, ViewportCamera& camera) {
    const bool roll = glm::dot(point, point) > 1.0f;
    if (roll != drag.roll) {
        // Finish the old gesture at the rim before starting the new one there.
        const auto delta = point - drag.previous;
        const float a = glm::dot(delta, delta);
        const float b = glm::dot(drag.previous, delta);
        const float c = glm::dot(drag.previous, drag.previous) - 1.0f;
        const float root = std::sqrt(std::max(0.0f, b * b - a * c));
        const float t = std::clamp((-b + (roll ? root : -root)) / a, 0.0f, 1.0f);
        const auto boundary = glm::normalize(drag.previous + t * delta);
        rotateCamera(drag, boundary, camera);
        drag = beginRotation(boundary, camera, roll);
    }
    rotateCamera(drag, point, camera);
}

void MainUI::drawRotationTrace(ImDrawList& list, const RotationDrag& drag, const ImVec2& center,
                       float radius, const ImVec2& imageMin, const ImVec2& imageMax) {
    list.PushClipRect(imageMin, imageMax, true);
    list.AddCircle(center, radius, IM_COL32(255, 218, 64, 100), 0, 1.0f);
    if (std::abs(drag.angle) > 0.001f) {
        const float sweep = std::clamp(drag.angle, -glm::two_pi<float>(), glm::two_pi<float>());
        const int segments = static_cast<int>(std::ceil(std::abs(sweep) * 48.0f));
        for (int i = 0; i <= segments; ++i) {
            const float angle = sweep * static_cast<float>(i) / segments;
            const auto point = glm::angleAxis(angle, drag.axis) * drag.start;
            const ImVec2 pixel{center.x + radius * point.x,
                               center.y - radius * point.y};
            list.PathLineTo(pixel);
        }
        list.PathStroke(IM_COL32(255, 218, 64, 255), ImDrawFlags_None, 2.5f);
    }
    list.PopClipRect();
}

namespace {
constexpr char projectPanel[] = "Project";
constexpr char viewportPanel[] = "Viewport";
constexpr char nodeEditorPanel[] = "Node Editor";
constexpr char detailPanel[] = "Detail";

void drawDockSpace() {
    const auto id = ImGui::GetID("EditorDockSpace");
    const auto size = ImGui::GetContentRegionAvail();
    if (!ImGui::DockBuilderGetNode(id)) {
        ImGui::DockBuilderAddNode(id, ImGuiDockNodeFlags_DockSpace);
        ImGui::DockBuilderSetNodeSize(id, size);
        ImGuiID sidebar, centerAndDetail;
        ImGui::DockBuilderSplitNode(id, ImGuiDir_Left, 0.19f, &sidebar, &centerAndDetail);
        ImGuiID detail, center;
        ImGui::DockBuilderSplitNode(centerAndDetail, ImGuiDir_Right, 0.39f, &detail, &center);
        ImGuiID nodeEditor, viewport;
        ImGui::DockBuilderSplitNode(center, ImGuiDir_Down, 0.52f, &nodeEditor, &viewport);
        ImGui::DockBuilderDockWindow(projectPanel, sidebar);
        ImGui::DockBuilderDockWindow(viewportPanel, viewport);
        ImGui::DockBuilderDockWindow(nodeEditorPanel, nodeEditor);
        ImGui::DockBuilderDockWindow(detailPanel, detail);
        ImGui::DockBuilderFinish(id);
    }
    ImGui::DockSpace(id);
}

void drawViewCube(ViewportCamera& camera, const ImRect& bounds) {
    // The cube needs only the orientation. Give it a unit-independent orbit around the origin.
    constexpr float distance = 3.0f;
    auto view = glm::mat4_cast(glm::conjugate(camera.orientation()));
    view[3].z = -distance;
    const auto initialView = view;
    const auto projection = glm::perspectiveRH_NO(glm::radians(45.0f), 1.0f, 0.1f, 10.0f);
    glm::mat4 model(1.0f);

    ImGuizmo::SetDrawlist();
    ImGuizmo::SetRect(bounds.Min.x, bounds.Min.y, bounds.GetWidth(), bounds.GetHeight());
    ImGuizmo::ViewManipulate(glm::value_ptr(view), glm::value_ptr(projection), ImGuizmo::ROTATE,
                            ImGuizmo::LOCAL, glm::value_ptr(model), distance, bounds.Min,
                            bounds.GetSize(), IM_COL32(22, 29, 36, 100));
    if (view != initialView) {
        camera.setOrientation(glm::conjugate(glm::quat_cast(glm::mat3(view))));
    }
}

}

void MainUI::drawViewport() {
    const ImVec2 size = ImGui::GetContentRegionAvail();
    if (size.x < 1 || size.y < 1 || !ImGui::IsRectVisible(size)) {
        viewportDrag_.reset();
        return;
    }

    auto& viewportDrag = viewportDrag_;
    const auto scale = ImGui::GetIO().DisplayFramebufferScale;
    const auto pixelWidth = std::lround(size.x * scale.x);
    const auto pixelHeight = std::lround(size.y * scale.y);
    const int width = static_cast<int>(std::max(1L, pixelWidth));
    const int height = static_cast<int>(std::max(1L, pixelHeight));

    constexpr float cubeMargin = 10.0f;
    const float cubeSize = std::min(112.0f, std::min(size.x, size.y) - 2.0f * cubeMargin);
    const bool showCube = cubeSize >= 64.0f;
    const auto origin = ImGui::GetCursorScreenPos();
    const ImVec2 cubeMax{origin.x + size.x - cubeMargin, origin.y + cubeSize + cubeMargin};
    const ImRect cubeBounds{{cubeMax.x - cubeSize, origin.y + cubeMargin}, cubeMax};
    const bool overCube = showCube && ImGui::IsMouseHoveringRect(cubeBounds.Min, cubeBounds.Max);

    const auto mouseButtons = ImGuiButtonFlags_MouseButtonLeft |
                              ImGuiButtonFlags_MouseButtonMiddle |
                              ImGuiButtonFlags_MouseButtonRight;
    ImGui::BeginDisabled(overCube && !viewportDrag);
    ImGui::InvisibleButton("##viewport", size, mouseButtons);
    ImGui::EndDisabled();
    if (!overCube) ImGui::SetItemKeyOwner(ImGuiKey_MouseWheelY);
    const auto imageMin = ImGui::GetItemRectMin();
    const auto imageMax = ImGui::GetItemRectMax();
    const auto& io = ImGui::GetIO();
    auto& camera = proxy_.viewport.camera();
    const float ballRadius = 0.42f * std::min(size.x, size.y);
    const ImVec2 ballCenter{imageMin.x + size.x * 0.5f, imageMin.y + size.y * 0.5f};
    if (!ImGui::IsItemActive()) viewportDrag.reset();
    if (ImGui::IsMousePosValid()) {
        const glm::vec2 point{(io.MousePos.x - ballCenter.x) / ballRadius,
                              (ballCenter.y - io.MousePos.y) / ballRadius};
        if (ImGui::IsItemActivated()) {
            for (const auto button : {ImGuiMouseButton_Left, ImGuiMouseButton_Middle,
                                     ImGuiMouseButton_Right}) {
                if (!ImGui::IsMouseClicked(button)) continue;
                const auto anchor = camera.pickAnchor(point, ballRadius, size.y);
                viewportDrag = ViewportDrag{button, anchor, io.MousePos.y, std::nullopt};
                if (button == ImGuiMouseButton_Left) {
                    const bool roll = glm::dot(point, point) > 1.0f;
                    viewportDrag->rotation = beginRotation(point, camera, roll);
                }
                break;
            }
        } else if (viewportDrag) {
            auto& drag = *viewportDrag;
            if (drag.rotation) {
                updateRotation(*drag.rotation, point, camera);
            } else {
                if (drag.button == ImGuiMouseButton_Right) {
                    camera.zoom((drag.previousY - io.MousePos.y) / 24.0f);
                    drag.previousY = io.MousePos.y;
                }
                camera.placeAnchor(drag.anchor, point, ballRadius, size.y);
            }
        } else if (ImGui::IsItemHovered() && io.MouseWheel != 0.0f) {
            const auto anchor = camera.pickAnchor(point, ballRadius, size.y);
            camera.zoom(io.MouseWheel);
            camera.placeAnchor(anchor, point, ballRadius, size.y);
        }
    }

    auto* list = ImGui::GetWindowDrawList();
    auto& layers = viewportLayers_;
    if (showCube) {
        // Update the camera before rendering while drawing the cube above the scene.
        layers.Split(list, 2);
        layers.SetCurrentChannel(list, 1);
        drawViewCube(camera, cubeBounds);
        layers.SetCurrentChannel(list, 0);
    }

    const auto texture = proxy_.viewport.texture(width, height);
    const auto textureId = static_cast<ImTextureID>(texture);
    list->AddImage(textureId, imageMin, imageMax, ImVec2(0, 1), ImVec2(1, 0));
    if (viewportDrag && viewportDrag->rotation) {
        drawRotationTrace(*list, *viewportDrag->rotation, ballCenter, ballRadius,
                          imageMin, imageMax);
    }
    if (proxy_.actorList.actors().empty()) {
        const char* label = "Create an actor to view it here";
        const auto text = ImGui::CalcTextSize(label);
        const ImVec2 textPosition{imageMin.x + (size.x - text.x) * 0.5f,
                                  imageMin.y + (size.y - text.y) * 0.5f};
        const auto textColor = IM_COL32(195, 209, 217, 255);
        list->PushClipRect(imageMin, imageMax, true);
        list->AddText(textPosition, textColor, label);
        list->PopClipRect();
    }
    if (showCube) layers.Merge(list);
}

MainUI::MainUI(MainUIProxy& proxy)
    : projectUI_(proxy.project), createActorUI_(proxy.createActor), actorListUI_(proxy.actorList),
      detailUI_(proxy.graph), nodeEditorUI_(proxy.graph), plotUI_(proxy.graph), proxy_(proxy) {}

void MainUI::resetProject() {
    detailUI_.reset();
    nodeEditorUI_.reset();
    plotUI_.reset();
    viewportDrag_.reset();
}

bool MainUI::draw(bool close) {
    ImGuizmo::BeginFrame();
    auto& viewportDrag = viewportDrag_;
    projectUI_.beginFrame(close);
    if (viewportDrag && !ImGui::IsMouseDown(viewportDrag->button)) viewportDrag.reset();
    if (ImGui::BeginMenuBar()) {
        projectUI_.drawFileMenu();
        projectUI_.drawEditMenu();
        const bool hasProject = projectUI_.hasProject();
        createActorUI_.draw(hasProject);
        ImGui::EndMenuBar();
    }
    projectUI_.drawShortcuts();
    projectUI_.drawDialogs();
    if (!projectUI_.hasProject()) {
        projectUI_.drawWelcome();
        return projectUI_.endFrame();
    }
    drawDockSpace();
    const bool running = projectUI_.endFrame();

    if (ImGui::Begin(projectPanel)) {
        projectUI_.drawProjectTitle();
        actorListUI_.draw();
    }
    ImGui::End();

    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    const auto canvasFlags = ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse;
    if (ImGui::Begin(viewportPanel, nullptr, canvasFlags)) {
        drawViewport();
    } else {
        viewportDrag.reset();
    }
    const auto viewportDock = ImGui::GetWindowDockID();
    ImGui::End();
    ImGui::PopStyleVar();

    proxy_.graph.refresh();
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    const bool showNodeEditor = ImGui::Begin(nodeEditorPanel, nullptr, canvasFlags);
    ImGui::PopStyleVar();
    if (showNodeEditor) nodeEditorUI_.draw();
    ImGui::End();
    if (ImGui::Begin(detailPanel)) detailUI_.draw();
    ImGui::End();
    plotUI_.draw(viewportDock);
    return running;
}
}
