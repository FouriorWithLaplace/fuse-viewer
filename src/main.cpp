#include "App/EditorApp.hpp"
#include "UI/ProjectUI.hpp"
#include "Render/MeshFactory.hpp"
#include "Render/OpenGLWindow.hpp"
#include <cstdio>
#include <stdexcept>

namespace {
struct Glfw {
    Glfw() {
        glfwSetErrorCallback([](int, const char* message) { std::fprintf(stderr, "%s\n", message); });
        if (!glfwInit()) throw std::runtime_error("GLFW unavailable.");
    }
    ~Glfw() { glfwTerminate(); }
};
}

int main() {
    try {
        Glfw glfw;
        fuse::OpenGLWindow window;
        window.initialize();
        // Destroy the renderer and meshes before the window's OpenGL context.
        const auto meshFactory = fuse::MeshFactory::initialize();
        fuse::ProjectUI::configureStyle();
        auto* handle = window.handle();
        fuse::EditorApp editor;
        glfwShowWindow(handle);

        // Main Loop
        bool running = true;
        while (running) {
            glfwPollEvents();
            if (!window.beginFrame()) continue;
            bool close = glfwWindowShouldClose(handle);
            if (close) glfwSetWindowShouldClose(handle, GLFW_FALSE);
            running = editor.draw(close);
            window.present();
        }
    } catch (const std::exception& e) {
        std::fprintf(stderr, "Fuse Viewer: %s\n", e.what());
        return 1;
    }
}
