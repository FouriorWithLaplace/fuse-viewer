#pragma once

#include <glm/mat4x4.hpp>
#include <glm/vec2.hpp>
#include <glm/vec3.hpp>
#include <string>
#include <unordered_map>

namespace fuse {
class Shader {
public:
    // Construct and destroy with the owning OpenGL context current.
    Shader(const char* vertexSource, const char* fragmentSource);
    Shader(const Shader&) = delete;
    Shader& operator=(const Shader&) = delete;
    ~Shader();

    void use() const;
    // Set uniforms after calling use().
    void setFloat(const std::string& name, float value) const;
    void setVec2(const std::string& name, const glm::vec2& value) const;
    void setVec3(const std::string& name, const glm::vec3& value) const;
    void setMat4(const std::string& name, const glm::mat4& value) const;

private:
    int uniformLocation(const std::string& name) const;

    unsigned int program_ = 0;
    mutable std::unordered_map<std::string, int> uniformLocations_;
};
}
