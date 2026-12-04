#pragma once

#include <glm/vec3.hpp>
#include <vector>

namespace fuse {
struct MeshVertex {
    glm::vec3 position;
    glm::vec3 normal;
};

struct MeshData {
    std::vector<MeshVertex> vertices;
    std::vector<unsigned int> indices;
};

class Mesh {
public:
    // The owning OpenGL context must be current when uploading or destroying a mesh.
    explicit Mesh(const MeshData& data);
    Mesh(const Mesh&) = delete;
    Mesh& operator=(const Mesh&) = delete;
    ~Mesh();

    void draw() const;

private:
    unsigned int vao_ = 0, vbo_ = 0, ebo_ = 0;
    int indexCount_ = 0;
};
}
