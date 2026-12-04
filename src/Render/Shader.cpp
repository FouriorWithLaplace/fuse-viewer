#include "Render/Shader.hpp"
#define GL_GLEXT_PROTOTYPES
#include <GL/glcorearb.h>
#include <glm/gtc/type_ptr.hpp>
#include <stdexcept>

namespace fuse {
namespace {
class ShaderStage {
public:
    ShaderStage(GLenum type, const char* source, const char* label) : id(glCreateShader(type)) {
        glShaderSource(id, 1, &source, nullptr);
        glCompileShader(id);

        GLint compiled = GL_FALSE;
        glGetShaderiv(id, GL_COMPILE_STATUS, &compiled);
        if (!compiled) {
            char log[2048]{};
            glGetShaderInfoLog(id, sizeof(log), nullptr, log);
            glDeleteShader(id);
            throw std::runtime_error(std::string(label) + " shader compilation failed: " + log);
        }
    }

    ShaderStage(const ShaderStage&) = delete;
    ~ShaderStage() { glDeleteShader(id); }

    const GLuint id;
};
}

Shader::Shader(const char* vertexSource, const char* fragmentSource) {
    const ShaderStage vertex(GL_VERTEX_SHADER, vertexSource, "Vertex");
    const ShaderStage fragment(GL_FRAGMENT_SHADER, fragmentSource, "Fragment");
    const GLuint program = glCreateProgram();
    glAttachShader(program, vertex.id);
    glAttachShader(program, fragment.id);
    glLinkProgram(program);

    GLint linked = GL_FALSE;
    glGetProgramiv(program, GL_LINK_STATUS, &linked);
    if (!linked) {
        char log[2048]{};
        glGetProgramInfoLog(program, sizeof(log), nullptr, log);
        glDeleteProgram(program);
        throw std::runtime_error(std::string("Shader program link failed: ") + log);
    }

    glDetachShader(program, vertex.id);
    glDetachShader(program, fragment.id);
    program_ = program;
}

Shader::~Shader() {
    glDeleteProgram(program_);
}

void Shader::use() const {
    glUseProgram(program_);
}

int Shader::uniformLocation(const std::string& name) const {
    const auto [entry, inserted] = uniformLocations_.try_emplace(name, -1);
    if (inserted) entry->second = glGetUniformLocation(program_, name.c_str());
    return entry->second;
}

void Shader::setFloat(const std::string& name, float value) const {
    const auto location = uniformLocation(name);
    glUniform1f(location, value);
}

void Shader::setVec2(const std::string& name, const glm::vec2& value) const {
    const auto location = uniformLocation(name);
    const auto* data = glm::value_ptr(value);
    glUniform2fv(location, 1, data);
}

void Shader::setVec3(const std::string& name, const glm::vec3& value) const {
    const auto location = uniformLocation(name);
    const auto* data = glm::value_ptr(value);
    glUniform3fv(location, 1, data);
}

void Shader::setMat4(const std::string& name, const glm::mat4& value) const {
    const auto location = uniformLocation(name);
    const auto* data = glm::value_ptr(value);
    glUniformMatrix4fv(location, 1, GL_FALSE, data);
}
}
