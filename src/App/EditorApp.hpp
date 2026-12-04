#pragma once

#include "Bridge/EditorBridge.hpp"
#include "Render/OffscreenRenderer.hpp"
#include "UI/MainUI.hpp"
#include <boost/signals2/connection.hpp>

namespace fuse {
class EditorApp {
public:
    EditorApp();
    EditorApp(const EditorApp&) = delete;
    EditorApp& operator=(const EditorApp&) = delete;
    bool draw(bool close) { return ui.draw(close); }
private:
    EditorBridge editorBridge;
    OffscreenRenderer offscreenRenderer;
    MainUIProxy mainProxy{offscreenRenderer.camera()};
    MainUI ui{mainProxy};
    std::vector<boost::signals2::scoped_connection> connections;
};
}
