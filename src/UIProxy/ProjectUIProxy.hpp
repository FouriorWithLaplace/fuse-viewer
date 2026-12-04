#pragma once

#include <boost/signals2/signal.hpp>
#include "Contracts/EditorContracts.hpp"
#include <utility>

namespace fuse {
class ProjectUIProxy {
public:
    boost::signals2::signal<void()> newProjectSignal;
    boost::signals2::signal<void(const Path&)> openProjectSignal, saveProjectSignal;
    boost::signals2::signal<void()> undoSignal, redoSignal;

    bool hasProject() const { return hasProject_; }
    const Path& path() const { return path_; }
    HistoryState history() const { return history_; }
    void setProject(Path path) { path_ = std::move(path); hasProject_ = true; }
    void setHistory(HistoryState state) { history_ = state; }
private:
    bool hasProject_ = false;
    Path path_;
    HistoryState history_;
};
}
