#include "Model/World.hpp"
#include <algorithm>
#include <limits>
#include <stdexcept>

namespace fuse {
World::World(Actors actors, GraphDocument graph) : graph_(std::move(graph)) {
    for (const auto& [id, actor] : actors) {
        if (id != actor.actor.id) throw std::invalid_argument("Actor ID mismatch.");
        insert(actor);
    }
}

World::Actors World::actors() const {
    Actors actors;
    for (const auto& [id, entity] : entities_) {
        const auto& actor = registry_.get<Actor>(entity);
        const auto& data = registry_.get<DataComponent>(entity);
        const auto& visibility = registry_.get<VisibilityComponent>(entity);
        const ActorSnapshot value{actor, data, visibility};
        actors.emplace(id, value);
    }
    return actors;
}

ActorSnapshot World::snapshot(ActorId id) const {
    const auto entity = entities_.at(id);
    return {registry_.get<Actor>(entity), registry_.get<DataComponent>(entity),
            registry_.get<VisibilityComponent>(entity)};
}

void World::insert(const ActorSnapshot& actor) {
    if (actor.actor.id == 0) throw std::invalid_argument("Actor ID must be positive.");
    const auto [entry, inserted] = entities_.try_emplace(actor.actor.id, entt::null);
    if (!inserted) throw std::logic_error("Actor ID already exists.");

    try {
        const auto entity = registry_.create();
        entry->second = entity;
        registry_.emplace<Actor>(entity, actor.actor);
        registry_.emplace<DataComponent>(entity, actor.data);
        registry_.emplace<VisibilityComponent>(entity, actor.visibility);
    } catch (...) {
        if (entry->second != entt::null) registry_.destroy(entry->second);
        entities_.erase(entry);
        throw;
    }
    highestId_ = std::max(highestId_, actor.actor.id);
}

void World::remove(ActorId id) {
    const auto entry = entities_.find(id);
    if (entry == entities_.end()) throw std::logic_error("Actor is missing.");
    registry_.destroy(entry->second);
    entities_.erase(entry);
}

ActorSnapshot World::setVisibility(ActorId id, bool visible) {
    const auto entity = entities_.at(id);
    registry_.get<VisibilityComponent>(entity).visible = visible;
    return snapshot(id);
}

ActorId World::nextId() const {
    if (highestId_ == std::numeric_limits<ActorId>::max())
        throw std::overflow_error("No more actor IDs available.");
    return highestId_ + 1;
}
}
