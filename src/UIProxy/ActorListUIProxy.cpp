#include "UIProxy/ActorListUIProxy.hpp"
#include <algorithm>

namespace fuse {
std::size_t ActorListUIProxy::rowFor(ActorId id) const {
    const auto byId = [](const ActorView& actor, ActorId key) { return actor.id < key; };
    const auto row = std::lower_bound(actors_.begin(), actors_.end(), id, byId);
    return static_cast<std::size_t>(row - actors_.begin());
}

std::optional<ActorView> ActorListUIProxy::selectedActor() const {
    if (!selected_) return std::nullopt;

    const auto row = rowFor(*selected_);
    return actors_.at(row);
}
void ActorListUIProxy::select(ActorId id) {
    auto row = rowFor(id);
    if (row == actors_.size() || actors_[row].id != id) return;
    selected_ = id;
    const auto selection = selectedActor();
    selectedActorChangedSignal(selection);
}
void ActorListUIProxy::setActors(const std::vector<ActorView>& actors) {
    actors_ = actors;
    selected_.reset();
    if (!actors_.empty()) selected_ = actors_.front().id;
    const auto selection = selectedActor();
    selectedActorChangedSignal(selection);
}
void ActorListUIProxy::apply(ActorUpdate change) {
    auto id = change.actor.id;
    const auto previousSelection = selected_;
    const auto index = rowFor(id);
    const auto row = actors_.begin() + index;
    if (change.kind == ChangeKind::Removed) {
        actors_.erase(row);
        if (selected_ == id) {
            selected_.reset();
            if (!actors_.empty()) selected_ = actors_.front().id;
        }
    } else if (change.kind == ChangeKind::Created) {
        actors_.insert(row, change.actor);
        selected_ = id;
    } else {
        *row = change.actor;
    }
    if (selected_ != previousSelection || selected_ == id) {
        const auto selection = selectedActor();
        selectedActorChangedSignal(selection);
    }
}
}
