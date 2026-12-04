#pragma once

#include "Contracts/ActorContracts.hpp"
#include "Render/Camera.hpp"
#include "Render/Shader.hpp"
#include <optional>

namespace fuse {
class OffscreenRenderer {
public:
    // Use and destroy the renderer with its OpenGL context current.
    OffscreenRenderer();
    OffscreenRenderer(const OffscreenRenderer&) = delete;
    ~OffscreenRenderer();

    void focusActor(const std::optional<ActorView>& actor);
    Camera& camera() { return camera_; }

    // Returns the resolved texture. The renderer owns it.
    unsigned int render(int width, int height);

private:
    void resize(int width, int height);
    void drawActor(const ActorShape& data) const;

    std::optional<ActorView> focusedActor_;
    Camera camera_;
    Shader shader_;
    unsigned int framebuffer_ = 0, colorBuffer_ = 0, depthBuffer_ = 0;
    unsigned int resolveFramebuffer_ = 0, texture_ = 0;
    int width_ = 0, height_ = 0;
};
}
