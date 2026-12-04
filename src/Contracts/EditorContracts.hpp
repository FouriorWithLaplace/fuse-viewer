#pragma once

#include <filesystem>

namespace fuse {
using Path = std::filesystem::path;

struct HistoryState {
    bool canUndo = false;
    bool canRedo = false;
    bool dirty = false;
};
}
