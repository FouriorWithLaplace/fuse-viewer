#include "Render/Camera.hpp"
#include <algorithm>
#include <cmath>
#include <glm/gtc/matrix_transform.hpp>

namespace fuse {

Camera::Camera() {
    reset(1.0);
}

void Camera::reset(double actorRadius) {
    const auto direction = glm::normalize(glm::vec3(-0.68f, -0.54f, -0.88f));
    orientation_ = glm::quatLookAtRH(direction, glm::vec3(0, 1, 0));
    target_ = glm::dvec3(0.0);
    distance_ = 3.0 * actorRadius;
    fittedHalfHeight_ = 1.15 * actorRadius;
    zoomScale_ = 1.0;
}

void Camera::orbit(const glm::quat& initialOrientation, const glm::quat& trackballRotation) {
    setOrientation(initialOrientation * glm::conjugate(trackballRotation));
}

void Camera::setOrientation(const glm::quat& orientation) {
    orientation_ = glm::normalize(orientation);
}

double Camera::trackballRadius(float radiusPixels, float viewportHeight) const {
    return fittedHalfHeight_ * zoomScale_ * (2.0 * radiusPixels / viewportHeight);
}

glm::dvec3 Camera::pickAnchor(const glm::vec2& point, float radiusPixels, float viewportHeight) const {
    // Outside the sphere, trackballHit places the anchor on the target plane.
    const double radius = trackballRadius(radiusPixels, viewportHeight);
    const auto hit = trackballHit(point);
    const auto offset = glm::dvec3(hit) * radius;
    return target_ + glm::dquat(orientation_) * offset;
}

void Camera::placeAnchor(const glm::dvec3& anchor, const glm::vec2& point,
                         float radiusPixels, float viewportHeight) {
    const glm::dquat orientation(orientation_);
    const auto offset = glm::conjugate(orientation) * (anchor - target_);
    const auto desired = glm::dvec2(point) * trackballRadius(radiusPixels, viewportHeight);
    const glm::dvec3 translation(glm::dvec2(offset) - desired, 0.0);
    target_ += orientation * translation;
}

void Camera::zoom(float wheel) {
    const double scale = std::exp(-0.16 * wheel);
    zoomScale_ = std::clamp(zoomScale_ * scale, 0.1, 3.0);
}

glm::mat4 Camera::projection(float aspect, float actorDepth, float actorRadius, double renderUnit) const {
    const float halfHeight = static_cast<float>(fittedHalfHeight_ * zoomScale_ / renderUnit);
    const float halfWidth = halfHeight * aspect;
    const float margin = actorRadius * 1.05f;
    const float nearPlane = std::max(0.001f, actorDepth - margin);
    const float farPlane = std::max(nearPlane + 0.01f, actorDepth + margin);
    return glm::orthoRH_NO(-halfWidth, halfWidth, -halfHeight, halfHeight, nearPlane, farPlane);
}

glm::mat4 Camera::view(double renderUnit) const {
    const glm::dquat orientation(orientation_);
    const glm::dvec3 orbitOffset{0.0, 0.0, distance_};
    const auto inverseOrientation = glm::conjugate(orientation);
    const auto eyeInCameraAxes = inverseOrientation * target_ + orbitOffset;
    auto view = glm::mat4_cast(inverseOrientation);
    view[3] = glm::dvec4(-eyeInCameraAxes / renderUnit, 1.0);
    return glm::mat4(view);
}
}
