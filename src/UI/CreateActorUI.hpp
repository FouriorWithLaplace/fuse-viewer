#pragma once

#include "UIProxy/CreateActorUIProxy.hpp"

namespace fuse {
class CreateActorUI {
public:
    explicit CreateActorUI(CreateActorUIProxy& proxy) : proxy_(proxy) {}
    void draw(bool enabled);
private:
    CreateActorUIProxy& proxy_;
};
}
