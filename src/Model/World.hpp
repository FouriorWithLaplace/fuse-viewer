#pragma once

#include "Model/DataComponent.hpp"
#include "Model/NodeGraph.hpp"
#include "Model/VisibilityComponent.hpp"
#include <entt/entity/registry.hpp>
#include <cstdint>
#include <map>

namespace fuse {
struct Actor {
    ActorId id;
};

struct ActorSnapshot {
    Actor actor;
    DataComponent data;
    VisibilityComponent visibility{};
};

// A newly constructed World can take a validated file snapshot. Only commands
// have write access once the World belongs to a live project.
class World {
public:
    using Actors = std::map<ActorId, ActorSnapshot>;
    explicit World(Actors actors = {}, GraphDocument graph = emptyGraph());
    const GraphDocument& graph() const { return graph_; }
    Actors actors() const;
    ActorSnapshot snapshot(ActorId id) const;
    const entt::registry& registry() const { return registry_; }
    ActorId nextId() const;

private:
    GraphDocument graph_;
    friend struct EditGraphCommand;
    friend struct CreateActorCommand;
    friend struct SetActorVisibilityCommand;
    void insert(const ActorSnapshot& actor);
    void remove(ActorId id);
    ActorSnapshot setVisibility(ActorId id, bool visible);

    entt::registry registry_;
    std::map<ActorId, entt::entity> entities_;
    ActorId highestId_ = 0;
};
}
