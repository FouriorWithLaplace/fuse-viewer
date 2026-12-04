#pragma once

#include "UIProxy/ActorListUIProxy.hpp"
#include "UIProxy/CreateActorUIProxy.hpp"
#include "UIProxy/NodeGraphUIProxy.hpp"
#include "UIProxy/ProjectUIProxy.hpp"
#include "UIProxy/ViewportUIProxy.hpp"

namespace fuse {
struct MainUIProxy {
    explicit MainUIProxy(ViewportCamera& camera) : viewport(camera) {}

    ProjectUIProxy project;
    CreateActorUIProxy createActor;
    ActorListUIProxy actorList;
    NodeGraphUIProxy graph;
    ViewportUIProxy viewport;
};
}
