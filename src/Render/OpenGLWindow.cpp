#include "Render/OpenGLWindow.hpp"
#include <imgui.h>
#include <backends/imgui_impl_glfw.h>
#include <backends/imgui_impl_opengl3.h>
#define GL_GLEXT_PROTOTYPES
#include <GL/glcorearb.h>
#include <stdexcept>

namespace fuse {

void OpenGLWindow::initialize() {
    glfwDefaultWindowHints();
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 3);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
    glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
    window_ = glfwCreateWindow(1100, 700, "Fuse Viewer", nullptr, nullptr);
    if (!window_) {
        const char* message = nullptr;
        glfwGetError(&message);
        throw std::runtime_error(message ? message : "Cannot create window.");
    }
    glfwSetWindowSizeLimits(window_, 690, 440, GLFW_DONT_CARE, GLFW_DONT_CARE);
    glfwMakeContextCurrent(window_);
    glfwSwapInterval(1);

    IMGUI_CHECKVERSION();
    ui_ = ImGui::CreateContext();
    ImGui::GetIO().IniFilename = nullptr;
    ImGui::GetIO().ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard | ImGuiConfigFlags_DockingEnable;
    if (!ImGui_ImplGlfw_InitForOpenGL(window_, true) || !ImGui_ImplOpenGL3_Init("#version 330 core"))
        throw std::runtime_error("Cannot initialize ImGui OpenGL backends.");
}

bool OpenGLWindow::beginFrame() {
    int width, height;
    glfwGetFramebufferSize(window_, &width, &height);
    if (!width || !height || glfwGetWindowAttrib(window_, GLFW_ICONIFIED)) {
        glfwWaitEventsTimeout(0.1);
        return false;
    }
    ImGui_ImplOpenGL3_NewFrame();
    ImGui_ImplGlfw_NewFrame();
    ImGui::NewFrame();
    return true;
}

void OpenGLWindow::present() {
    ImGui::Render();

    int width, height;
    glfwGetFramebufferSize(window_, &width, &height);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glViewport(0, 0, width, height);
    glClearColor(0, 0, 0, 1);
    glClear(GL_COLOR_BUFFER_BIT);
    auto* drawData = ImGui::GetDrawData();
    ImGui_ImplOpenGL3_RenderDrawData(drawData);
    glfwSwapBuffers(window_);
}

OpenGLWindow::~OpenGLWindow() {
    if (!window_) return;
    glfwMakeContextCurrent(window_);
    if (ui_ && ImGui::GetIO().BackendRendererUserData) ImGui_ImplOpenGL3_Shutdown();
    if (ui_) {
        if (ImGui::GetIO().BackendPlatformUserData) ImGui_ImplGlfw_Shutdown();
        ImGui::DestroyContext(ui_);
    }
    glfwDestroyWindow(window_);
}
}
