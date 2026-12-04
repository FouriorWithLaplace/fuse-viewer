#pragma once

#include "Contracts/ViewportContracts.hpp"
#include <glm/mat4x4.hpp>
#include <glm/vec2.hpp>
#include <glm/gtc/quaternion.hpp>

namespace fuse {
class Camera final : public ViewportCamera {
public:
    Camera();
    void reset(double actorRadius);
    void orbit(const glm::quat& initialOrientation, const glm::quat& trackballRotation) override;
    void setOrientation(const glm::quat& orientation) override;
    void zoom(float wheel) override;

    glm::dvec3 pickAnchor(const glm::vec2& point, float radiusPixels, float viewportHeight) const override;
    void placeAnchor(const glm::dvec3& anchor, const glm::vec2& point,
                     float radiusPixels, float viewportHeight) override;

    glm::mat4 projection(float aspect, float actorDepth, float actorRadius, double renderUnit) const;
    glm::mat4 view(double renderUnit) const;
    double distance() const { return distance_; }
    const glm::quat& orientation() const override { return orientation_; }

private:
    double trackballRadius(float radiusPixels, float viewportHeight) const;
    glm::quat orientation_;
    glm::dvec3 target_{0.0};
    double distance_ = 1.0;
    double fittedHalfHeight_ = 1.0;
    double zoomScale_ = 1.0;
};

}
