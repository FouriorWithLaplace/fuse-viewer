#pragma once

#include "Contracts/ActorContracts.hpp"
#include <boost/signals2/signal.hpp>

namespace fuse {
class CreateActorUIProxy {
public:
    boost::signals2::signal<void(ActorShape)> createSignal;
};
}
