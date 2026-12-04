#include "Render/MeshFactory.hpp"
#include <glm/geometric.hpp>
#include <glm/gtc/constants.hpp>
#include <array>
#include <cmath>
#include <cstddef>
#include <stdexcept>

namespace fuse {
namespace {
void appendQuad(MeshData& mesh, const glm::vec3& center, const glm::vec3& normal,
                const glm::vec3& up) {
    const auto right = glm::cross(up, normal);
    const auto u = right * 0.5f;
    const auto v = up * 0.5f;
    const auto first = static_cast<unsigned int>(mesh.vertices.size());
    mesh.vertices.push_back({center - u - v, normal});
    mesh.vertices.push_back({center + u - v, normal});
    mesh.vertices.push_back({center + u + v, normal});
    mesh.vertices.push_back({center - u + v, normal});
    mesh.indices.insert(mesh.indices.end(), {first, first + 1, first + 2, first, first + 2, first + 3});
}

void appendTriangle(MeshData& mesh, const glm::vec3& a, const glm::vec3& b, const glm::vec3& c) {
    const auto ab = b - a;
    const auto ac = c - a;
    const auto cross = glm::cross(ab, ac);
    const auto normal = glm::normalize(cross);
    const auto first = static_cast<unsigned int>(mesh.vertices.size());
    mesh.vertices.push_back({a, normal});
    mesh.vertices.push_back({b, normal});
    mesh.vertices.push_back({c, normal});
    mesh.indices.insert(mesh.indices.end(), {first, first + 1, first + 2});
}

MeshData makeCubeMesh() {
    MeshData mesh;
    const std::array<glm::vec3, 6> normals{{
        {1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}
    }};
    for (const auto& normal : normals) {
        const auto center = normal * 0.5f;
        const glm::vec3 up = normal.y == 0.0f ? glm::vec3(0, 1, 0) : glm::vec3(0, 0, 1);
        appendQuad(mesh, center, normal, up);
    }
    return mesh;
}

MeshData makeSphereMesh() {
    constexpr unsigned int stacks = 48;
    constexpr unsigned int slices = 96;
    MeshData mesh;
    mesh.vertices.push_back({{0, 0.5f, 0}, {0, 1, 0}});
    for (unsigned int stack = 1; stack < stacks; ++stack) {
        const float theta = glm::pi<float>() * static_cast<float>(stack) / stacks;
        const float ringRadius = std::sin(theta);
        const float y = std::cos(theta);
        for (unsigned int slice = 0; slice < slices; ++slice) {
            const float phi = glm::two_pi<float>() * static_cast<float>(slice) / slices;
            const glm::vec3 normal{ringRadius * std::cos(phi), y, ringRadius * std::sin(phi)};
            const auto position = normal * 0.5f;
            mesh.vertices.push_back({position, normal});
        }
    }

    const auto southPole = static_cast<unsigned int>(mesh.vertices.size());
    mesh.vertices.push_back({{0, -0.5f, 0}, {0, -1, 0}});
    for (unsigned int slice = 0; slice < slices; ++slice) {
        const auto next = (slice + 1) % slices;
        mesh.indices.insert(mesh.indices.end(), {0, 1 + next, 1 + slice});
        for (unsigned int ring = 0; ring < stacks - 2; ++ring) {
            const auto a = 1 + ring * slices + slice;
            const auto b = 1 + ring * slices + next;
            const auto c = a + slices;
            const auto d = b + slices;
            mesh.indices.insert(mesh.indices.end(), {a, b, c, b, d, c});
        }
        const auto lastRing = southPole - slices;
        mesh.indices.insert(mesh.indices.end(), {lastRing + slice, lastRing + next, southPole});
    }
    return mesh;
}

MeshData makeTriangularPyramidMesh() {
    const float circumradius = 1.0f / std::sqrt(3.0f);
    const std::array<glm::vec3, 3> base{{
        {0, -0.5f, -circumradius},
        {0.5f, -0.5f, circumradius * 0.5f},
        {-0.5f, -0.5f, circumradius * 0.5f}
    }};
    const glm::vec3 apex{0, 0.5f, 0};
    MeshData mesh;
    appendTriangle(mesh, base[0], base[1], base[2]);
    for (std::size_t i = 0; i < base.size(); ++i) {
        const auto next = (i + 1) % base.size();
        appendTriangle(mesh, base[next], base[i], apex);
    }
    return mesh;
}

}

MeshFactory* MeshFactory::instance_ = nullptr;

MeshFactory::MeshFactory()
    : cube_(makeCubeMesh()), sphere_(makeSphereMesh()), pyramid_(makeTriangularPyramidMesh()) {
    instance_ = this;
}

MeshFactory::~MeshFactory() {
    instance_ = nullptr;
}

std::unique_ptr<MeshFactory> MeshFactory::initialize() {
    if (instance_) throw std::logic_error("MeshFactory is already initialized.");
    return std::unique_ptr<MeshFactory>(new MeshFactory);
}

const MeshFactory& MeshFactory::instance() {
    if (!instance_) throw std::logic_error("MeshFactory has not been initialized.");
    return *instance_;
}

MeshGeometry MeshFactory::geometry(const ActorShape& data) const {
    const auto describe = [this](const auto& shape) { return geometryFor(shape); };
    return std::visit(describe, data);
}

MeshGeometry MeshFactory::geometryFor(const Cube&) const {
    constexpr double edge = 1.6;
    return {cube_, {edge, edge, edge}};
}

MeshGeometry MeshFactory::geometryFor(const Sphere&) const {
    constexpr double diameter = 2.0;
    return {sphere_, {diameter, diameter, diameter}};
}

MeshGeometry MeshFactory::geometryFor(const TriangularPyramid&) const {
    constexpr double baseEdge = 2.0;
    constexpr double height = 1.8;
    return {pyramid_, {baseEdge, height, baseEdge}};
}
}
