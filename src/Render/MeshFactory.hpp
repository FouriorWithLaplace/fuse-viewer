#pragma once

#include "Contracts/ActorContracts.hpp"
#include "Render/Mesh.hpp"
#include <functional>
#include <memory>

namespace fuse {
struct MeshGeometry {
    std::reference_wrapper<const Mesh> mesh;
    glm::dvec3 dimensions;
};

class MeshFactory {
public:
    // Keep the returned owner alive while using the factory. Destroy it before the GL context.
    static std::unique_ptr<MeshFactory> initialize();
    static const MeshFactory& instance();

    MeshFactory(const MeshFactory&) = delete;
    ~MeshFactory();

    MeshGeometry geometry(const ActorShape& data) const;

private:
    MeshFactory();
    MeshGeometry geometryFor(const Cube& cube) const;
    MeshGeometry geometryFor(const Sphere& sphere) const;
    MeshGeometry geometryFor(const TriangularPyramid& pyramid) const;

    static MeshFactory* instance_;
    Mesh cube_, sphere_, pyramid_;
};
}
