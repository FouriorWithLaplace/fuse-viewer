#pragma once

#include <glm/vec2.hpp>
#include <glm/gtc/quaternion.hpp>
#include <algorithm>
#include <cmath>

namespace fuse {
class ViewportCamera {
public:
    virtual ~ViewportCamera() = default;
    virtual void orbit(const glm::quat& initialOrientation, const glm::quat& trackballRotation) = 0;
    virtual void setOrientation(const glm::quat&) = 0;
    virtual void zoom(float wheel) = 0;
    virtual glm::dvec3 pickAnchor(const glm::vec2&, float radiusPixels, float viewportHeight) const = 0;
    virtual void placeAnchor(const glm::dvec3&, const glm::vec2&, float radiusPixels, float viewportHeight) = 0;
    virtual const glm::quat& orientation() const = 0;
};

inline glm::vec3 trackballHit(const glm::vec2& point) {
    // An orthographic ray fixes x and y. Choose the front hemisphere.
    return {point, std::sqrt(std::max(0.0f, 1.0f - glm::dot(point, point)))};
}
}
