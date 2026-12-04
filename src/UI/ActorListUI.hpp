#pragma once

#include "UIProxy/ActorListUIProxy.hpp"

namespace fuse {
class ActorListUI {
public:
    explicit ActorListUI(ActorListUIProxy& proxy) : proxy_(proxy) {}
    void draw();
private:
    ActorListUIProxy& proxy_;
};
}
