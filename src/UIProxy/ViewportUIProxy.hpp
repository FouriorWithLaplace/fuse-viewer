#pragma once

#include "Contracts/ViewportContracts.hpp"
#include <boost/signals2/signal.hpp>

namespace fuse {
class ViewportUIProxy {
public:
    explicit ViewportUIProxy(ViewportCamera& camera) : camera_(camera) {}
    ViewportCamera& camera() const { return camera_; }
    unsigned int texture(int width, int height) { return renderSignal(width, height).value(); }
    boost::signals2::signal<unsigned int(int, int)> renderSignal;
private:
    ViewportCamera& camera_;
};
}
