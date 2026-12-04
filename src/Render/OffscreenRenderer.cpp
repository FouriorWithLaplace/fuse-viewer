#include "Render/OffscreenRenderer.hpp"
#include "Render/MeshFactory.hpp"
#define GL_GLEXT_PROTOTYPES
#include <GL/glcorearb.h>
#include <glm/gtc/matrix_transform.hpp>
#include <algorithm>
#include <stdexcept>

namespace fuse {
namespace {
#include "ActorGL.inc"
}

OffscreenRenderer::OffscreenRenderer() : shader_(vertexSource, fragmentSource) {
    glGenFramebuffers(1, &framebuffer_);
    glGenRenderbuffers(1, &colorBuffer_);
    glGenRenderbuffers(1, &depthBuffer_);
    glGenFramebuffers(1, &resolveFramebuffer_);
    glGenTextures(1, &texture_);
}

OffscreenRenderer::~OffscreenRenderer() {
    glDeleteFramebuffers(1, &framebuffer_);
    glDeleteFramebuffers(1, &resolveFramebuffer_);
    glDeleteRenderbuffers(1, &colorBuffer_);
    glDeleteRenderbuffers(1, &depthBuffer_);
    glDeleteTextures(1, &texture_);
}

void OffscreenRenderer::resize(int width, int height) {
    if (width == width_ && height == height_) return;

    glBindTexture(GL_TEXTURE_2D, texture_);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

    glBindFramebuffer(GL_FRAMEBUFFER, resolveFramebuffer_);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, texture_, 0);
    const auto resolveStatus = glCheckFramebufferStatus(GL_FRAMEBUFFER);

    constexpr int samples = 4;
    glBindFramebuffer(GL_FRAMEBUFFER, framebuffer_);
    glBindRenderbuffer(GL_RENDERBUFFER, colorBuffer_);
    glRenderbufferStorageMultisample(GL_RENDERBUFFER, samples, GL_RGBA8, width, height);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, colorBuffer_);
    glBindRenderbuffer(GL_RENDERBUFFER, depthBuffer_);
    glRenderbufferStorageMultisample(GL_RENDERBUFFER, samples, GL_DEPTH_COMPONENT24, width, height);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, depthBuffer_);
    const auto renderStatus = glCheckFramebufferStatus(GL_FRAMEBUFFER);
    glBindRenderbuffer(GL_RENDERBUFFER, 0);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    if (resolveStatus != GL_FRAMEBUFFER_COMPLETE || renderStatus != GL_FRAMEBUFFER_COMPLETE)
        throw std::runtime_error("OpenGL preview framebuffer is incomplete.");
    width_ = width;
    height_ = height;
}

void OffscreenRenderer::focusActor(const std::optional<ActorView>& actor) {
    if (!actor) {
        focusedActor_.reset();
        return;
    }
    const auto id = actor->id;
    const bool changed = !focusedActor_ || focusedActor_->id != id;
    focusedActor_ = actor;
    if (!changed) return;

    const auto& meshes = MeshFactory::instance();
    const auto geometry = meshes.geometry(actor->shape);
    const double radius = 0.5 * glm::length(geometry.dimensions);
    camera_.reset(radius);
}

unsigned int OffscreenRenderer::render(int width, int height) {
    resize(width, height);

    glBindFramebuffer(GL_FRAMEBUFFER, framebuffer_);
    glViewport(0, 0, width_, height_);
    glEnable(GL_DEPTH_TEST);
    glClearColor(0.078f, 0.105f, 0.13f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

    if (focusedActor_ && focusedActor_->visible) drawActor(focusedActor_->shape);

    glDisable(GL_DEPTH_TEST);
    glBindVertexArray(0);

    // Resolve the multisampled draw into the texture sampled by ImGui.
    glBindFramebuffer(GL_READ_FRAMEBUFFER, framebuffer_);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, resolveFramebuffer_);
    glBlitFramebuffer(0, 0, width_, height_, 0, 0, width_, height_, GL_COLOR_BUFFER_BIT, GL_NEAREST);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    return texture_;
}

void OffscreenRenderer::drawActor(const ActorShape& data) const {
    const auto& meshes = MeshFactory::instance();
    const auto geometry = meshes.geometry(data);
    const auto& dimensions = geometry.dimensions;
    const auto extent = std::max({dimensions.x, dimensions.y, dimensions.z});
    // Use a shared unit for the model and view matrices before converting to float.
    const double renderUnit = std::max(extent, camera_.distance() / 3.0);
    const auto previewDimensions = dimensions / renderUnit;
    const glm::vec3 previewSize(glm::max(previewDimensions, glm::dvec3(1e-7)));
    const glm::mat4 identity(1.0f);
    const auto model = glm::scale(identity, previewSize);
    const float aspect = static_cast<float>(width_) / static_cast<float>(height_);
    const auto view = camera_.view(renderUnit);
    const float radius = 0.5f * glm::length(previewSize);
    const auto projection = camera_.projection(aspect, -view[3].z, radius, renderUnit);
    // In view space, the light moves with the camera.
    const glm::vec3 lightPosition{-0.65f, 0.8f, -0.4f};

    shader_.use();
    shader_.setMat4("model", model);
    shader_.setMat4("view", view);
    shader_.setMat4("projection", projection);
    shader_.setVec3("lightPosition", lightPosition);
    geometry.mesh.get().draw();
}
}
