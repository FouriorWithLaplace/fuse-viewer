#pragma once

#define GLFW_INCLUDE_NONE
#include <GLFW/glfw3.h>

struct ImGuiContext;

namespace fuse {
class OpenGLWindow {
public:
    OpenGLWindow() = default;
    OpenGLWindow(const OpenGLWindow&) = delete;
    ~OpenGLWindow();
    void initialize();
    bool beginFrame();
    void present();
    GLFWwindow* handle() const { return window_; }

private:
    GLFWwindow* window_ = nullptr;
    ImGuiContext* ui_ = nullptr;
};
}
