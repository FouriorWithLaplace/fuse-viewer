#pragma once

#include <cstdint>
#include <variant>

namespace fuse {
using ActorId = std::uint64_t;
struct Cube {};
struct Sphere {};
struct TriangularPyramid {};
using ActorShape = std::variant<Cube, Sphere, TriangularPyramid>;

inline const char* shapeName(const ActorShape& shape) {
    if (std::holds_alternative<Cube>(shape)) return "Cube";
    if (std::holds_alternative<Sphere>(shape)) return "Sphere";
    return "Triangular pyramid";
}

struct ActorView {
    ActorId id;
    ActorShape shape;
    bool visible;
};

enum class ChangeKind { Created, Edited, Removed };
struct ActorUpdate {
    ChangeKind kind;
    ActorView actor;
};
}
