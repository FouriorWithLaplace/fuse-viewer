// Exercise the actual ImGui creation menu, Detail connection picker and Run
// button. Item hooks are enabled only in the test's ImGui build.
#include "Bridge/EditorBridge.hpp"
#include "UI/NodeDetailUI.hpp"
#include "UI/NodeEditorUI.hpp"
#include "UI/PlotUI.hpp"
#include <boost/signals2/connection.hpp>
#include "Serialization/PinValueText.hpp"
#include <imgui_internal.h>
#include <cmath>
#include <fstream>
#include <iostream>
#include <map>

namespace {
struct Item {ImGuiID id; ImVec2 center; std::string window;};
std::multimap<std::string, Item> items;
float cardFontDensity = 0;
float detailFontDensity = 0;
}
void ImGuiTestEngineHook_ItemInfo(ImGuiContext* ctx, ImGuiID id, const char* label, ImGuiItemStatusFlags) {
    if (id && label && ctx->CurrentWindow) {
        auto& item = ctx->LastItemData;
        if (item.ID == id) {
            auto center = item.Rect.GetCenter();
            if (std::string_view(label) == "Draw" && ax::NodeEditor::GetCurrentEditor())
                center = ax::NodeEditor::CanvasToScreen(center);
            items.emplace(label, Item{id, center, ctx->CurrentWindow->Name});
        }
        if (std::string_view(label) == "> Run") {
            if (ctx->CurrentWindow->Name == std::string_view("Node Editor"))
                cardFontDensity = ctx->FontBaked->RasterizerDensity;
            if (ctx->CurrentWindow->Name == std::string_view("Detail"))
                detailFontDensity = ctx->FontBaked->RasterizerDensity;
        }
    }
}
void ImGuiTestEngineHook_ItemAdd(ImGuiContext* ctx, ImGuiID id, const ImRect& bb, const ImGuiLastItemData*) {
    // BeginCombo only registers its hit box; it does not emit an ItemInfo label.
    if (!id || !ctx->CurrentWindow || ctx->CurrentWindow->IDStack.empty()) return;
    for (const auto* label : {"Configuration", "Preset"})
        if (id == ctx->CurrentWindow->GetID(label))
            items.emplace(label, Item{id, bb.GetCenter(), ctx->CurrentWindow->Name});
}
void ImGuiTestEngineHook_Log(ImGuiContext*, const char*, ...) {}
const char* ImGuiTestEngine_FindItemDebugLabel(ImGuiContext*, ImGuiID) {return nullptr;}

namespace {
using namespace fuse;
class Desktop {
public:
    EditorBridge bridge;
    NodeGraphUIProxy graph;
    NodeEditorUI editor{graph};
    NodeDetailUI detail{graph};
    PlotUI plot{graph};
    bool plotDock = false;
    std::vector<boost::signals2::scoped_connection> connections;
    Desktop() {
        connections.emplace_back(graph.parseValueSignal.connect(parsePinValueText));
        connections.emplace_back(graph.formatValueSignal.connect(serializePinValueText));
        connections.emplace_back(graph.prepareCatalogSignal.connect([&]{return bridge.prepareGraphCatalog();}));
        graph.prepareCatalog();
        connections.emplace_back(graph.viewSignal.connect([&](NodeId id){return bridge.graphView(id);}));
        connections.emplace_back(graph.editSignal.connect([&](const GraphEdit& a){return bridge.editGraph(a);}));
        connections.emplace_back(graph.copyNodeSignal.connect([&](NodeId id){bridge.copyNode(id);}));
        connections.emplace_back(graph.pasteNodeSignal.connect([&](NodeId parent, Position p){return bridge.pasteNode(parent, p);}));
        connections.emplace_back(graph.playSignal.connect([&](NodeId id){bridge.runNode(id);}));
        connections.emplace_back(graph.drawPlotSignal.connect([&](NodeId id){bridge.drawPlotNode(id);}));
        connections.emplace_back(bridge.graphChangedSignal.connect([&]{graph.invalidate();}));
        bridge.newProject(); graph.activate();
    }
    void frame() {
        items.clear();
        cardFontDensity = detailFontDensity = 0;
        ImGui::NewFrame();
        graph.refresh();
        ImGui::SetNextWindowPos({0,0}); ImGui::SetNextWindowSize({960,850});
        ImGui::Begin("Node Editor"); editor.draw(); ImGui::End();
        ImGui::SetNextWindowPos({960,0}); ImGui::SetNextWindowSize({640,850});
        ImGui::Begin("Detail"); detail.draw(); ImGui::End();
        if (plotDock) {
            ImGui::SetNextWindowPos({0, 400});
            ImGui::SetNextWindowSize({960, 450});
            ImGui::Begin("Plot dock host");
            const auto dock = ImGui::GetID("Viewport dock");
            ImGui::DockSpace(dock, ImGui::GetContentRegionAvail());
            ImGui::End();
            ImGui::SetNextWindowDockID(dock, ImGuiCond_Always);
            ImGui::Begin("Viewport"); ImGui::End();
            plot.draw(dock);
        }
        ImGui::Render();
        if (const auto* textures=ImGui::GetDrawData()->Textures)
            for (auto* texture : *textures)
                if (texture->Status==ImTextureStatus_WantCreate || texture->Status==ImTextureStatus_WantUpdates) {
                    texture->SetTexID(static_cast<ImTextureID>(texture->UniqueID+1));
                    texture->SetStatus(ImTextureStatus_OK);
                }
    }
    Item find(const std::string& label, const std::string& window="") {
        const auto range=items.equal_range(label);
        for (auto i=range.first;i!=range.second;++i)
            if (window.empty() || window==i->second.window) return i->second;
        std::string seen;
        for (const auto& item : items) if (seen.size()<1400) seen+=" "+item.first;
        throw std::runtime_error("Missing widget "+label+" in "+window+"; visible:"+seen);
    }
    void click(const std::string& label,const std::string& window="") {
        Item item=find(label,window);
        auto& io=ImGui::GetIO();
        io.AddMousePosEvent(item.center.x,item.center.y); frame();
        io.AddMouseButtonEvent(0,true);frame();
        io.AddMouseButtonEvent(0,false);frame();frame();
    }
    void replaceText(const std::string& field, const char* text, const std::string& window="") {
        click(field,window);
        auto& io=ImGui::GetIO();
        io.AddKeyEvent(ImGuiMod_Ctrl,true);io.AddKeyEvent(ImGuiKey_A,true);frame();
        io.AddKeyEvent(ImGuiKey_A,false);io.AddKeyEvent(ImGuiMod_Ctrl,false);frame();
        io.AddInputCharactersUTF8(text);frame();
    }
    void submitText() {
        auto& io = ImGui::GetIO();
        io.AddKeyEvent(ImGuiKey_Enter, true);
        frame();
        io.AddKeyEvent(ImGuiKey_Enter, false);
        frame();
    }
    void filter(const char* key) {
        replaceText("##fields",key,"Detail");
        submitText();
    }
    void rightClick(float x, float y) {
        auto& io = ImGui::GetIO();
        io.AddMousePosEvent(x, y);
        frame(); frame();
        io.AddMouseButtonEvent(ImGuiMouseButton_Right, true);
        frame(); frame();
        io.AddMouseButtonEvent(ImGuiMouseButton_Right, false);
        frame(); frame(); frame();
    }
    void create(const char* config,const char* kind,const char* preset, bool contextMenu = false) {
        if (contextMenu) {
            rightClick(300, 300);
        } else {
            click("+ Node", "Node Editor");
        }
        if (items.count(kind)) throw std::runtime_error("Node types belong in the VSC submenu");
        click("VSC");
        click(kind);
        if (!graph.node(graph.selection()) || graph.node(graph.selection())->kind != nodeKind(kind))
            throw std::runtime_error("Creation failed: "+graph.error());
        if (graph.node(graph.selection())->config != Configuration::Unconfigured)
            throw std::runtime_error("Creating a node unexpectedly chose a configuration");
        click("Configuration", "Detail");
        click(config);
        click("Preset", "Detail");
        click(preset);
        const auto& node = *graph.node(graph.selection());
        if (node.config != configuration(config) || node.preset != preset)
            throw std::runtime_error("Configuring the node in Detail failed: " + graph.error());
    }
};

void cardClipboard() {
    Desktop ui;
    const auto source = ui.bridge.editGraph(CreateNode{NodeKind::Parameters, 0, {60, 110}, Configuration::Mirror, "BEAM"});
    ui.bridge.editGraph(SetPin{{source, "Ti0"}, 22});
    ui.frame();
    ui.frame();
    auto& io = ImGui::GetIO();
    io.AddMousePosEvent(400, 155);
    ui.frame();
    io.AddMouseButtonEvent(0, true);
    ui.frame();
    io.AddMouseButtonEvent(0, false);
    ui.frame();
    ui.frame();
    ui.graph.select(source);
    ui.frame();
    const auto shortcut = [&](ImGuiKey key) {
        io.AddKeyEvent(ImGuiMod_Ctrl, true);
        io.AddKeyEvent(key, true);
        ui.frame();
        io.AddKeyEvent(key, false);
        io.AddKeyEvent(ImGuiMod_Ctrl, false);
        ui.frame();
        ui.frame();
    };
    shortcut(ImGuiKey_C);
    io.AddMousePosEvent(400, 155);
    ui.frame();
    shortcut(ImGuiKey_V);
    const auto* pasted = ui.graph.node(ui.graph.selection());
    if (!pasted || pasted->id == source || pasted->displayName != "parameters #2" ||
        ui.graph.view().detail.at("Ti0").value.number() != 22)
        throw std::runtime_error("Ctrl+C / Ctrl+V did not copy and select the configured card");
    ui.click("##pinfilter", "Node Editor");
    shortcut(ImGuiKey_V);
    if (ui.bridge.world().graph()->nodes.size() != 2)
        throw std::runtime_error("Text field paste duplicated the selected card");
    ui.bridge.undo();
    ui.frame();
    if (ui.graph.view().nodes.size() != 1) throw std::runtime_error("Paste wasn't undone as a single edit");
}

void detailFilterFollowsSelection() {
    Desktop ui;
    const auto window = ui.bridge.editGraph(CreateNode{NodeKind::Window, 0, {}, Configuration::Mirror, "BEAM"});
    const auto plot = ui.bridge.editGraph(CreateNode{NodeKind::PlotProfile, 0, {250, 0}, Configuration::Mirror, {}});
    ui.graph.select(window);
    ui.frame();
    ui.frame();
    ui.filter("mask");
    ui.find("##output_mask", "Detail");

    ui.graph.select(plot);
    ui.frame();
    ui.frame();
    ui.find("##value_rho", "Detail");
    ui.find("##value_density_profile", "Detail");
    ui.filter("rho");
    ui.find("##value_rho", "Detail");
    if (items.count("##value_density_profile"))
        throw std::runtime_error("The plot field filter did not apply");
    ui.click("Clear filter", "Detail");
    ui.click("##value_density_profile", "Detail");
    ui.replaceText("##value", "[1, 0]");
    ui.click("Apply");
    if (ui.graph.view().detail.at("density_profile").value != PinValue(PinValue::Array{1, 0}))
        throw std::runtime_error("Clearing the filter did not restore editable plot inputs");

    ui.filter("rho");
    ui.graph.select(window);
    ui.frame();
    ui.frame();
    ui.find("##value_Qfus", "Detail");
    ui.click("Inputs", "Detail");
    ui.find("##output_mask", "Detail");
}

void plotTab() {
    Desktop ui;
    const auto source = ui.bridge.editGraph(CreateNode{NodeKind::Profile, 0, {60, 100}, Configuration::Mirror, "BEAM"});
    const auto plot = ui.bridge.editGraph(CreateNode{NodeKind::PlotProfile, 0, {420, 100}, Configuration::Mirror, {}});
    ui.bridge.editGraph(ConnectPins{{source, {}, true}, {plot, {}, true}});
    ui.bridge.runNode(source);
    ui.graph.select(plot);
    ui.frame();
    ui.frame();
    ui.click("Draw", "Node Editor");
    if (!ui.graph.node(plot)->plotSnapshot) throw std::runtime_error("Card Draw did not capture a snapshot: " + ui.graph.error());
    ui.plotDock = true;
    ui.frame();
    ui.frame();
    ui.click("展示图片", "Detail");
    const auto* viewport = ImGui::FindWindowByName("Viewport");
    const auto* chart = ImGui::FindWindowByName("plot_profile #1###Plot-2");
    if (!viewport || !chart || !viewport->DockId || viewport->DockId != chart->DockId ||
        !chart->DockTabIsVisible || chart->DrawList->VtxBuffer.empty())
        throw std::runtime_error("Draw and show must render a plot tab alongside Viewport");
}

void canvasCards() {
    Desktop ui;
    const auto source = ui.bridge.editGraph(CreateNode{NodeKind::Parameters, 0, {60, 110}, Configuration::Mirror, "BEAM"});
    const auto sink = ui.bridge.editGraph(CreateNode{NodeKind::Point, 0, {360, 110}, Configuration::Mirror, "BEAM"});
    ui.graph.select(sink);
    ui.frame();
    ui.frame();

    const auto connector = [](ImU32 color, bool rightmost) {
        const auto white = ImGui::GetFontTexUvWhitePixel();
        ImVec2 edge{rightmost ? -FLT_MAX : FLT_MAX, FLT_MAX};
        for (const auto* list : ImGui::GetDrawData()->CmdLists) {
            for (const auto& vertex : list->VtxBuffer) {
                if (vertex.col != color || vertex.uv.x != white.x || vertex.uv.y != white.y) continue;
                if (rightmost ? vertex.pos.x > edge.x : vertex.pos.x < edge.x) edge = vertex.pos;
                else if (vertex.pos.x == edge.x) edge.y = std::min(edge.y, vertex.pos.y);
            }
        }
        if (std::abs(edge.x) == FLT_MAX) throw std::runtime_error("Missing canvas connector");
        return ImVec2{edge.x + (rightmost ? -4.0f : 4.0f), edge.y};
    };
    const auto input = connector(ImGui::GetColorU32(ImVec4(0.60f, 0.78f, 1, 1)), false);
    const auto outputColor = ImGui::GetColorU32(ImVec4(0.42f, 0.84f, 0.72f, 1));
    const auto sourceOutput = connector(outputColor, false);
    const auto sinkOutput = connector(outputColor, true);
    if (!(sourceOutput.x < input.x && input.x < sinkOutput.x && std::abs(input.y - sinkOutput.y) < 1))
        throw std::runtime_error("Unexpected canvas socket positions: " + std::to_string(sourceOutput.x) + ", " +
                                 std::to_string(input.x) + ", " + std::to_string(sinkOutput.x) + "; y=" +
                                 std::to_string(input.y) + ", " + std::to_string(sinkOutput.y));

    auto& io = ImGui::GetIO();
    io.AddMousePosEvent(sourceOutput.x, sourceOutput.y);
    ui.frame();
    ui.frame();
    io.AddMouseButtonEvent(0, true);
    ui.frame();
    ui.frame();
    for (int step = 1; step <= 10; ++step) {
        const auto fraction = step / 10.0f;
        io.AddMousePosEvent(sourceOutput.x + fraction * (input.x - sourceOutput.x),
                            sourceOutput.y + fraction * (input.y - sourceOutput.y));
        ui.frame();
    }
    ui.frame();
    io.AddMouseButtonEvent(0, false);
    ui.frame();
    ui.frame();
    const auto& links = ui.bridge.world().graph()->links;
    if (std::none_of(links.begin(), links.end(), [&](const NodeLink& link) {
            return link.from == PinEndpoint{source, "Ti0"} && link.to == PinEndpoint{sink, "Ti0"};
        }) || links.size() < 2)
        throw std::runtime_error("Dragging between collapsed composite pins did not connect same-name parameters: " +
                                 ui.graph.error());

    ui.graph.select(sink);
    ui.frame();
    const auto originalDensity = cardFontDensity;
    io.AddMousePosEvent(275, 160);
    ui.frame();
    io.AddMouseWheelEvent(0, 1);
    for (int i = 0; i < 30; ++i) ui.frame();
    if (!(originalDensity > 0 && cardFontDensity > originalDensity && detailFontDensity == originalDensity))
        throw std::runtime_error("Zooming should increase only the canvas font atlas density");
}

void parameterDetail() {
    Desktop ui;
    ui.frame();
    ui.frame();
    ui.create("tokamak", "parameters", "ITER", true);
    const auto id = ui.graph.selection();
    const auto defaultName = "parameters #1";
    if (ui.graph.node(id)->displayName != defaultName)
        throw std::runtime_error("The first node of a kind should use suffix #1");
    ui.replaceText("Name", "ITER inputs", "Detail");
    ui.submitText();
    if (ui.graph.node(id)->displayName != "ITER inputs" || ui.graph.node(id)->kind != NodeKind::Parameters)
        throw std::runtime_error("Renaming in Detail should keep the node type");
    ui.bridge.undo();
    ui.frame();
    if (ui.graph.node(id)->displayName != defaultName)
        throw std::runtime_error("Undo should restore the original node name");
    ui.bridge.redo();
    ui.frame();
    ui.click("Name", "Detail");
    auto& io = ImGui::GetIO();
    io.AddKeyEvent(ImGuiMod_Ctrl, true);
    io.AddKeyEvent(ImGuiKey_A, true);
    ui.frame();
    io.AddKeyEvent(ImGuiKey_A, false);
    io.AddKeyEvent(ImGuiMod_Ctrl, false);
    io.AddKeyEvent(ImGuiKey_Backspace, true);
    ui.frame();
    io.AddKeyEvent(ImGuiKey_Backspace, false);
    ui.submitText();
    if (ui.graph.node(id)->displayName != defaultName)
        throw std::runtime_error("Clearing the name should restore the generated name");
    ui.filter("Ti0");
    const auto templateValue = ui.graph.view().detail.at("Ti0").value.number();
    if (items.count("Delete node") || items.count("Edit parameter JSON"))
        throw std::runtime_error("Parameter Detail exposed a removed control");
    ui.replaceText("##value_Ti0", "19", "Detail");
    ui.submitText();
    if (ui.graph.view().detail.at("Ti0").value.number() != 19)
        throw std::runtime_error("Inline parameter edit failed: " + ui.graph.error());
    ui.click("Reset to template", "Detail");
    if (ui.graph.view().detail.at("Ti0").value.number() != templateValue)
        throw std::runtime_error("Reset to template did not restore the preset");
    ui.bridge.undo();
    ui.frame();
    if (ui.graph.view().detail.at("Ti0").value.number() != 19)
        throw std::runtime_error("Undo did not restore the parameter override");
    ui.replaceText("##value_Ti0", "22", "Detail");
    ui.click("##fields", "Detail");
    if (ui.graph.view().detail.at("Ti0").value.number() != 22)
        throw std::runtime_error("Leaving the inline input did not submit the edit");
    ui.rightClick(325, 320);
    const auto* menu = ImGui::FindWindowByName(ui.find("Delete node").window.c_str());
    if (!menu || menu->Size.x < std::floor(ImGui::GetFontSize() * 12.0f))
        throw std::runtime_error("Node context menu should reserve room for its actions");
    ui.click("Delete node");
    if (ui.graph.node(id)) throw std::runtime_error("Node context menu did not delete the node");
    ui.bridge.undo();
    ui.frame();
    if (!ui.graph.node(id)) throw std::runtime_error("Undo did not restore the deleted node");
    ui.click("Preset", "Detail");
    ui.click("Without preset");
    if (items.count("Reset to template")) throw std::runtime_error("Reset is visible without a template");
}

void workflow(const PinValue::Fields& reference) {
    canvasCards();
    parameterDetail();
    for (const auto& [key, item] : reference) {
        Desktop ui;
        ui.frame();
        ui.frame();
        const auto* config = key.c_str();
        const auto& fields = std::get<PinValue::Fields>(item.data);
        const auto* preset = std::get<std::string>(fields.at("preset").data).c_str();
        ui.create(config,"parameters",preset, key == "tokamak");
        const auto source=ui.graph.selection();
        ui.create(config,"point",preset);
        const auto point = ui.graph.selection();
        const std::string field = key == "frc" ? "Ti" : "Ti0";
        ui.filter(field.c_str());
        ui.click("Source","Detail");
        ui.click("#"+std::to_string(source)+" parameters / " + field);
        const auto& link=ui.bridge.world().graph()->links.back();
        if (!(link.from == PinEndpoint{source, field}) ||
            !(link.to == PinEndpoint{ui.graph.selection(), field}))
            throw std::runtime_error("Connection failed: "+ui.graph.error());
        ui.click("> Run","Detail");
        if (ui.graph.node(ui.graph.selection())->status != RunStatus::Ready)
            throw std::runtime_error("Play failed: "+ui.graph.error());
        const auto& results=ui.graph.view().results;
        for (const auto& [fieldName, expected] : std::get<PinValue::Fields>(fields.at("outputs").data)) {
            const double value = results.at(fieldName).number(), target = expected.number();
            if (std::abs(value-target)>1e-10+1e-9*std::abs(target))
                throw std::runtime_error("Numerical mismatch: "+std::string(config)+"."+fieldName);
        }
        if (key == "mirror") {
            const auto selected = ui.graph.selection();
            const auto upstream = ui.graph.view().detail.at(field).value;
            const auto originalLinks = ui.graph.view().links;
            ui.replaceText("##value_" + field, "19", "Detail");
            ui.submitText();
            if (ui.graph.view().detail.at(field).value.number() != 19 ||
                ui.graph.node(selected)->status != RunStatus::Stale)
                throw std::runtime_error("Editing a connected input should apply a local value and mark the result stale");
            ui.click("> Run", "Detail");
            if (ui.graph.view().results.at("input." + field).number() != 19)
                throw std::runtime_error("The solver did not use the manual input");
            ui.click("Use input value", "Detail");
            if (ui.graph.view().detail.at(field).value != upstream || ui.graph.view().links != originalLinks)
                throw std::runtime_error("Use input value did not restore the wired source");
            ui.bridge.undo();
            ui.frame();
            if (ui.graph.view().detail.at(field).value.number() != 19)
                throw std::runtime_error("Undo did not recover the manual input");
            ui.filter("Pfus");
            const auto power = ui.graph.view().results.at("Pfus");
            ui.replaceText("##output_Pfus", "123", "Detail");
            ui.submitText();
            if (ui.graph.view().results.at("Pfus") != power || items.count("##value_Pfus"))
                throw std::runtime_error("A calculation output accepted user edits");
        }
        const auto plot = ui.bridge.editGraph(CreateNode{NodeKind::PlotGeometry, 0, {}, configuration(config), {}});
        ui.bridge.editGraph(ConnectPins{{point, {}, true}, {plot, {}, true}});
        ui.bridge.drawPlotNode(plot);
        const auto view = ui.bridge.graphView(plot);
        const auto& snapshot = view.nodes.back().plotSnapshot;
        if (!snapshot || snapshot->sections.empty() || (key == "stellarator" && snapshot->sections.size() < 2))
            throw std::runtime_error("Missing geometry plot data for " + key);
        std::cout<<config<<" / "<<preset<<" OK\n";
    }
    Desktop ui;
    ui.frame();
    ui.frame();
    ui.create("mirror","scan","BEAM");
    const auto scan=ui.graph.selection();
    ui.click("> Run","Detail");
    if (ui.graph.node(scan)->status != RunStatus::Ready) throw std::runtime_error(ui.graph.error());
    ui.create("mirror","window","BEAM");
    for (const auto* field : {"Qfus", "Pfus", "beta", "valid"}) {
        ui.filter(field);
        ui.click("Source", "Detail");
        ui.click("#" + std::to_string(scan) + " scan / " + field);
        const auto& link = ui.bridge.world().graph()->links.back();
        if (!(link.from == PinEndpoint{scan, field}) ||
            !(link.to == PinEndpoint{ui.graph.selection(), field}))
            throw std::runtime_error("Failed to wire scan matrix " + std::string(field));
    }
    ui.click("> Run","Detail");
    const auto first=ui.graph.view().results.at("mask");
    ui.filter("ge");ui.click("##value_ge","Detail");
    ui.replaceText("##value",R"({"Qfus":1e12})");
    ui.click("Apply");
    ui.click("> Run","Detail");
    if (ui.graph.view().results.at("mask")==first || ui.graph.node(scan)->runs!=1)
        throw std::runtime_error("Editing a window criterion must change the mask without rerunning the scan");
    std::cout<<"Scan -> independent window -> new threshold OK\n";
}
}

int main() {
    ImGui::CreateContext();
    auto& io=ImGui::GetIO();io.IniFilename=nullptr;io.LogFilename=nullptr;
    io.DisplaySize={1600,850};io.DeltaTime=1.0f/60.0f;
    io.BackendFlags|=ImGuiBackendFlags_RendererHasTextures;
    io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;
    ImGui::GetCurrentContext()->TestEngineHookItems=true;
    int code=0;
    try {
        std::ifstream input(FUSE_REFERENCE);
        std::string text((std::istreambuf_iterator<char>(input)),{});
        workflow(std::get<PinValue::Fields>(parsePinValueText(text).data));
        cardClipboard();
        detailFilterFollowsSelection();
        plotTab();
    } catch(const std::exception& e){std::cerr<<e.what()<<'\n';code=1;}
    ImGui::DestroyContext();
    return code;
}
