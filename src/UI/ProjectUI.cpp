#include "UI/ProjectUI.hpp"
#include "UI/ActorWidgets.hpp"
#include <imgui_stdlib.h>
#include <algorithm>
#include <filesystem>
#include <optional>

namespace fuse {
namespace fs = std::filesystem;

void ProjectUI::configureStyle() {
    ImGui::StyleColorsDark();
    auto& style = ImGui::GetStyle();
    style.WindowPadding = {16, 14};
    style.FramePadding = {10, 6};
    style.ItemSpacing = {8, 8};
    style.FrameRounding = style.GrabRounding = 4;
    style.PopupRounding = style.ChildRounding = 6;
    auto* c = style.Colors;
    c[ImGuiCol_WindowBg] = {0.072f,0.09f,0.11f,1};
    c[ImGuiCol_ChildBg] = {0.095f,0.12f,0.145f,1};
    c[ImGuiCol_PopupBg] = {0.11f,0.14f,0.165f,1};
    c[ImGuiCol_MenuBarBg] = c[ImGuiCol_ChildBg];
    c[ImGuiCol_FrameBg] = {0.14f,0.18f,0.21f,1};
    c[ImGuiCol_Button] = {0.16f,0.28f,0.30f,1};
    c[ImGuiCol_Header] = {0.16f,0.32f,0.33f,1};
    c[ImGuiCol_ButtonHovered] = c[ImGuiCol_HeaderHovered] = {0.2f,0.39f,0.40f,1};
    c[ImGuiCol_ButtonActive] = c[ImGuiCol_HeaderActive] = {0.22f,0.46f,0.45f,1};
    c[ImGuiCol_SliderGrab] = {0.45f, 0.85f, 0.79f, 1};
    auto& io = ImGui::GetIO();
    const char* font = "/usr/share/fonts/truetype/noto/NotoSans-Regular.ttf";
    if (fs::exists(font)) {
        io.Fonts->AddFontFromFileTTF(font, 16);
        const char* cjk = "/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc";
        if (fs::exists(cjk)) {
            ImFontConfig fallback;
            fallback.MergeMode = true;
            io.Fonts->AddFontFromFileTTF(cjk, 16, &fallback);
        }
    } else {
        io.Fonts->AddFontDefaultVector();
    }
}

void ProjectUI::request(Action action) {
    if (dialog_ != Dialog::None) return;
    error_.clear();
    pending_ = action;
    if (project_.history().dirty) dialog_ = Dialog::Confirm;
    else proceed();
}

void ProjectUI::proceed() {
    const auto action = pending_;
    pending_ = Action::None;
    dialog_ = Dialog::None;
    error_.clear();
    if (action == Action::New) project_.newProjectSignal();
    else if (action == Action::Open) beginFileDialog(false);
    else if (action == Action::Quit) quit_ = true;
}

void ProjectUI::beginFileDialog(bool saving) {
    dialog_ = saving ? Dialog::SaveFile : Dialog::OpenFile;
    filename_ = saving ? "Untitled.fuse" : "";
    directory_.clear();
    files_.clear();
    try {
        const auto& path = project_.path();
        const auto initialDirectory = path.empty() ? fs::current_path() : path.parent_path();
        browse(initialDirectory);
    } catch (const fs::filesystem_error& e) { error_ = e.what(); }
}

void ProjectUI::browse(const Path& dir) {
    std::vector<Entry> entries;
    try {
        for (const auto& entry : fs::directory_iterator(dir)) {
            const auto& path = entry.path();
            auto name = path.filename();
            if (name.string().front() == '.') continue;
            std::error_code ec;
            bool isDir = entry.is_directory(ec);
            if (isDir || entry.is_regular_file(ec)) entries.push_back({name, isDir});
        }
        const auto directoriesFirst = [](const Entry& a, const Entry& b) {
            if (a.directory != b.directory) return a.directory > b.directory;
            return a.name < b.name;
        };
        std::sort(entries.begin(), entries.end(), directoriesFirst);
        directory_ = dir;
        files_ = std::move(entries);
        error_.clear();
    } catch (const fs::filesystem_error& e) { error_ = e.what(); }
}

void ProjectUI::chooseFile() {
    if (filename_.empty()) { error_ = "Enter a filename."; return; }
    try {
        auto path = directory_ / filename_;
        if (fs::is_directory(path)) { browse(path); filename_.clear(); return; }
        if (dialog_ == Dialog::SaveFile) {
            if (!path.has_extension()) path += ".fuse";
            project_.saveProjectSignal(path);
            proceed();
        } else {
            project_.openProjectSignal(path);
            dialog_ = Dialog::None;
            error_.clear();
        }
    } catch (const std::exception& e) { error_ = e.what(); }
}

void ProjectUI::drawDialogs() {
    if (dialog_ == Dialog::None) {
        if (!error_.empty()) {
            ImGui::TextColored({1,.63f,.52f,1}, "%s", error_.c_str());
        }
        return;
    }
    const auto openedDialog = dialog_;
    const char* title = dialog_ == Dialog::Confirm ? "Unsaved changes###projectDialog" :
                        dialog_ == Dialog::SaveFile ? "Save project###projectDialog" : "Open project###projectDialog";
    if (!ImGui::IsPopupOpen("###projectDialog")) ImGui::OpenPopup("###projectDialog");
    const auto* viewport = ImGui::GetMainViewport();
    const auto center = viewport->GetCenter();
    ImGui::SetNextWindowPos(center, ImGuiCond_Appearing, {.5f,.5f});
    ImGui::SetNextWindowSize({500,0}, ImGuiCond_Always);
    if (!ImGui::BeginPopupModal(title, nullptr, ImGuiWindowFlags_AlwaysAutoResize)) return;
    bool cancel = ImGui::IsKeyPressed(ImGuiKey_Escape);
    if (dialog_ == Dialog::Confirm) {
        const auto name = projectName();
        ImGui::TextWrapped("Save changes to %s?", name.c_str());
        if (ImGui::Button("Save")) save();
        ImGui::SameLine();
        if (ImGui::Button("Discard")) proceed();
    } else {
        if (ImGui::Button("Up")) {
            const auto parent = directory_.parent_path();
            browse(parent);
        }
        ImGui::SameLine();
        ImGui::TextWrapped("%s", directory_.c_str());
        std::optional<Path> navigate;
        ImGui::BeginChild("Files", {0,170}, ImGuiChildFlags_Borders);
        for (const auto& entry : files_) {
            std::string name = entry.name.string();
            auto label = name + (entry.directory ? "/" : "");
            if (ImGui::Selectable(label.c_str(), name == filename_)) {
                if (entry.directory) navigate = directory_ / entry.name;
                else filename_ = name;
            }
        }
        ImGui::EndChild();
        if (navigate) browse(*navigate);
        ImGui::TextUnformatted("Filename");
        ImGui::SetNextItemWidth(-1);
        if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
        bool enter = ImGui::InputText("##filename", &filename_, ImGuiInputTextFlags_EnterReturnsTrue |
                                                               ImGuiInputTextFlags_AutoSelectAll);
        const char* button = dialog_ == Dialog::SaveFile ? "Save project" : "Open project";
        if (ImGui::Button(button) || enter) chooseFile();
    }
    ImGui::SameLine();
    cancel |= ImGui::Button("Cancel");
    if (cancel) {
        pending_ = Action::None;
        dialog_ = Dialog::None;
        error_.clear();
    }
    if (!error_.empty()) ImGui::TextWrapped("%s", error_.c_str());
    if (dialog_ != openedDialog) ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
}

void ProjectUI::save() {
    if (project_.path().empty()) {
        beginFileDialog(true);
        return;
    }
    try {
        project_.saveProjectSignal({});
        proceed();
    } catch (const std::exception& e) {
        error_ = e.what();
    }
}

void ProjectUI::drawFileMenu() {
    if (!ImGui::BeginMenu("File")) return;
    if (ImGui::MenuItem("New project", "Ctrl+N")) request(Action::New);
    if (ImGui::MenuItem("Open project...", "Ctrl+O")) request(Action::Open);
    if (ImGui::MenuItem("Save", "Ctrl+S", false, hasProject())) save();
    ImGui::EndMenu();
}

void ProjectUI::drawEditMenu() {
    const bool enabled = hasProject();
    if (!ImGui::BeginMenu("Edit", enabled)) return;
    const auto undoState = project_.history();
    if (ImGui::MenuItem("Undo", "Ctrl+Z", false, undoState.canUndo)) project_.undoSignal();
    const auto redoState = project_.history();
    if (ImGui::MenuItem("Redo", "Ctrl+Shift+Z", false, redoState.canRedo)) project_.redoSignal();
    ImGui::EndMenu();
}

void ProjectUI::drawShortcuts() {
    if (dialog_ != Dialog::None || ImGui::GetIO().WantTextInput) return;
    using namespace ImGui;
    if (Shortcut(ImGuiMod_Ctrl | ImGuiKey_N, ImGuiInputFlags_RouteGlobal)) request(Action::New);
    if (Shortcut(ImGuiMod_Ctrl | ImGuiKey_O, ImGuiInputFlags_RouteGlobal)) request(Action::Open);
    if (!hasProject()) return;
    if (Shortcut(ImGuiMod_Ctrl | ImGuiKey_S, ImGuiInputFlags_RouteGlobal)) save();
    if (Shortcut(ImGuiMod_Ctrl | ImGuiKey_Z, ImGuiInputFlags_RouteGlobal)) project_.undoSignal();
    if (Shortcut(ImGuiMod_Ctrl | ImGuiMod_Shift | ImGuiKey_Z, ImGuiInputFlags_RouteGlobal)) project_.redoSignal();
}

void ProjectUI::drawWelcome() {
    auto room = ImGui::GetContentRegionAvail();
    ImGui::SetCursorPos({(room.x-344)*.5f, room.y*.34f});
    ImGui::BeginChild("Start", {368,186}, ImGuiChildFlags_Borders | ImGuiChildFlags_AlwaysUseWindowPadding);
    ImGui::PushFont(nullptr, 29);
    ImGui::TextUnformatted("Fuse Viewer");
    ImGui::PopFont();
    ImGui::TextColored(muted, "Create or open a project to start editing.");
    ImGui::Spacing();
    ImGui::Separator();
    ImGui::Spacing();
    if (ImGui::Button("New project", {153,34})) request(Action::New);
    ImGui::SameLine();
    if (ImGui::Button("Open project", {153,34})) request(Action::Open);
    ImGui::EndChild();
}

std::string ProjectUI::projectName() const {
    const auto& path = project_.path();
    if (path.empty()) return "Untitled";
    const auto filename = path.filename();
    return filename.string();
}

void ProjectUI::drawProjectTitle() {
    ImGui::PushFont(nullptr, 22);
    const auto name = projectName();
    ImGui::TextUnformatted(name.c_str());
    ImGui::PopFont();
    if (project_.history().dirty) {
        ImGui::SameLine();
        ImGui::TextColored({0.61f, 0.68f, 0.72f, 1}, "Modified");
    }
    ImGui::Spacing();
}

void ProjectUI::beginFrame(bool closeRequested) {
    auto* view = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(view->Pos);
    ImGui::SetNextWindowSize(view->Size);
    ImGui::Begin("Fuse Viewer", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                                          ImGuiWindowFlags_MenuBar | ImGuiWindowFlags_NoSavedSettings |
                                          ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoBringToFrontOnFocus);
    if (closeRequested) request(Action::Quit);
}

bool ProjectUI::endFrame() {
    ImGui::End();
    return !quit_;
}
}
