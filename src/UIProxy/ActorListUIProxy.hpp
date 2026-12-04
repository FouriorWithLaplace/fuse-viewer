#pragma once

#include "Contracts/ActorContracts.hpp"
#include <optional>
#include <vector>
#include <boost/signals2/signal.hpp>

namespace fuse {
class ActorListUIProxy {
public:
    const std::vector<ActorView>& actors() const { return actors_; }
    std::optional<ActorView> selectedActor() const;
    void select(ActorId);
    boost::signals2::signal<void(std::optional<ActorView>)> selectedActorChangedSignal;
    boost::signals2::signal<void(ActorId, bool)> setVisibilitySignal;
    void setActors(const std::vector<ActorView>&);
    void apply(ActorUpdate);

private:
    std::size_t rowFor(ActorId) const;

    std::vector<ActorView> actors_;
    std::optional<ActorId> selected_;
};
}
