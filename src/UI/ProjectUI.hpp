#pragma once

#include "Contracts/EditorContracts.hpp"
#include "UIProxy/ProjectUIProxy.hpp"
#include <string>
#include <vector>

namespace fuse {
class ProjectUI {
public:
    explicit ProjectUI(ProjectUIProxy& project) : project_(project) {}
    static void configureStyle();

    void beginFrame(bool closeRequested);
    void drawFileMenu();
    void drawEditMenu();
    void drawShortcuts();
    void drawDialogs();
    void drawWelcome();
    void drawProjectTitle();
    bool hasProject() const { return project_.hasProject(); }
    bool endFrame();

private:
    enum class Action { None, New, Open, Quit };
    void request(Action);
    void proceed();
    void save();
    void beginFileDialog(bool saving);
    std::string projectName() const;
    void browse(const Path&);
    void chooseFile();

    ProjectUIProxy& project_;
    Action pending_ = Action::None;
    enum class Dialog { None, Confirm, OpenFile, SaveFile } dialog_ = Dialog::None;
    bool quit_ = false;
    std::string error_, filename_;
    Path directory_;
    struct Entry { Path name; bool directory; };
    std::vector<Entry> files_;
};
}
