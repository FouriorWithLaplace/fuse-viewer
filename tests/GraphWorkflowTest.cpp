#include "Bridge/EditorBridge.hpp"
#include "Persistence/ProjectFile.hpp"
#include "Serialization/GraphJson.hpp"
#include "UIProxy/NodeGraphUIProxy.hpp"
#include "UIProxy/ProjectUIProxy.hpp"
#include "UIProxy/CreateActorUIProxy.hpp"
#include <boost/version.hpp>
#include <fstream>
#include <iostream>
#include <unistd.h>

namespace {
namespace json = boost::json;
using namespace fuse;
void check(bool ok, const std::string& why) {
    if (!ok) throw std::runtime_error(why);
}
struct Fixture {
    EditorBridge bridge;
    NodeGraphUIProxy graph;
    ProjectUIProxy project;
    CreateActorUIProxy actors;
    std::vector<boost::signals2::scoped_connection> connections;
    int catalogRequests = 0;
    Fixture() {
        connections.emplace_back(graph.prepareCatalogSignal.connect([&]{
            ++catalogRequests;
            return bridge.prepareGraphCatalog();
        }));
        graph.prepareCatalog();
        check(graph.catalog().configurations.size() == 5, "VSC catalog is ready before opening a project");
        connections.emplace_back(graph.viewSignal.connect([&](NodeId id){return bridge.graphView(id);}));
        connections.emplace_back(graph.editSignal.connect([&](const GraphEdit& a){return bridge.editGraph(a);}));
        connections.emplace_back(graph.playSignal.connect([&](NodeId id){bridge.runNode(id);}));
        connections.emplace_back(graph.drawPlotSignal.connect([&](NodeId id){bridge.drawPlotNode(id);}));
        connections.emplace_back(bridge.graphChangedSignal.connect([&]{graph.invalidate();}));
        connections.emplace_back(bridge.projectActivatedSignal.connect([&](const Path& path, const std::vector<ActorView>&){
            graph.activate(); project.setProject(path);
        }));
        connections.emplace_back(bridge.historyChangedSignal.connect([&](HistoryState h){project.setHistory(h);}));
        connections.emplace_back(bridge.projectPathChangedSignal.connect([&](const Path& p){project.setProject(p);}));
        connections.emplace_back(actors.createSignal.connect([&](DataComponent d){bridge.createActor(d);}));
        connections.emplace_back(project.openProjectSignal.connect([&](const Path& p){bridge.openProject(p);}));
        connections.emplace_back(project.saveProjectSignal.connect([&](const Path& p){bridge.saveProject(p);}));
        connections.emplace_back(project.newProjectSignal.connect([&]{bridge.newProject();}));
        connections.emplace_back(project.undoSignal.connect([&]{bridge.undo();}));
        connections.emplace_back(project.redoSignal.connect([&]{bridge.redo();}));
        project.newProjectSignal();
    }
    void edit(GraphEdit action) {
        graph.edit(std::move(action)); graph.refresh();
        check(graph.error().empty(),graph.error());
    }
    NodeId add(const char* kind, NodeId parent=0, const char* preset="BEAM") {
        edit(CreateNode{nodeKind(kind), parent, {40, 70}, Configuration::Mirror, preset});
        return graph.selection();
    }
    void set(NodeId id, const char* key, PinValue value) {
        edit(SetPin{{id, key}, std::move(value)});
    }
    void wire(NodeId a, const char* out, NodeId b, const char* in) {
        edit(ConnectPins{{a, out}, {b, in}});
    }
    void run(NodeId id) {
        graph.play(id); graph.refresh();
        check(graph.error().empty(),graph.error());
        check(graph.node(id)->status == RunStatus::Ready,"Node must be ready after successful play");
    }
    PinValue output(const char* key) { return graph.view().results.at(key); }
    void undo() { project.undoSignal();graph.refresh(); }
    void redo() { project.redoSignal();graph.refresh(); }
    void reject(GraphEdit action) {
        const auto before=bridge.world().graph();
        graph.edit(std::move(action));graph.refresh();
        check(!graph.error().empty() && before==bridge.world().graph(),"Rejected edit changed the document");
    }
};

void nodeNames() {
    Fixture f;
    const auto group = f.add("group");
    const auto first = f.add("point");
    const auto second = f.add("point");
    check(f.graph.node(first)->displayName == "point #1" && f.graph.node(second)->displayName == "point #2",
          "Generated names use the first free suffix independently of node IDs");
    const auto child = f.add("point", group);
    check(f.graph.node(child)->displayName == "point #1", "Each subgraph has its own namespace");

    f.reject(RenameNode{second, " point #1 "});
    f.edit(RenameNode{group, "point #3"});
    const auto third = f.add("point");
    check(f.graph.node(third)->displayName == "point #4", "A custom name of any node kind reserves the exact name");
    f.edit(DeleteNode{first});
    const auto replacement = f.add("point");
    check(f.graph.node(replacement)->displayName == "point #1" && f.graph.node(second)->displayName == "point #2",
          "Deleting a node frees its name without renaming other nodes");
    f.edit(RenameNode{replacement, "Operating point"});
    f.edit(RenameNode{replacement, ""});
    check(f.graph.node(replacement)->displayName == "point #1", "Clearing a name picks the first available default");
    f.undo();
    check(f.graph.node(replacement)->displayName == "Operating point", "Undo restores the previous name");
    f.redo();
    check(f.graph.node(replacement)->displayName == "point #1", "Redo restores the assigned default name");
}

void compositeWiring() {
    Fixture f;
    const auto parameters = f.add("parameters");
    const auto point = f.add("point");
    f.set(point, "Ti0", 3.0);
    const auto sourceTi0 = f.bridge.graphView(parameters).detail.at("Ti0").value;
    f.edit(ConnectPins{{parameters, {}, true}, {point, {}, true}, true});
    const auto connectedGraph = f.bridge.world().graph();
    const auto expectedLinks = connectedGraph->links.size();
    check(expectedLinks > 1, "Composite connection expands to same-name parameter links");
    check(*graphJson::decode(graphJson::encode(*connectedGraph)) == *connectedGraph,
          "Composite child links retain their auto-match metadata after serialization");
    const auto& links = connectedGraph->links;
    check(std::any_of(links.begin(), links.end(), [&](const auto& link) {
        return link.from == PinEndpoint{parameters, "Ti0"} && link.to == PinEndpoint{point, "Ti0"};
    }), "Composite connection includes matching Ti0 parameter");
    check(std::any_of(links.begin(), links.end(), [&](const auto& link) {
        return link.from == PinEndpoint{parameters, "ni0"} && link.to == PinEndpoint{point, "ni0"};
    }), "Composite connection includes matching ni0 parameter");
    f.run(point);
    check(f.graph.view().results.at("input.Ti0") == sourceTi0,
          "Composite connection supplies matched upstream values ahead of local values");
    f.edit(DisconnectPin{{point, {}, true}});
    const auto disconnectedGraph = f.bridge.world().graph();
    check(std::none_of(disconnectedGraph->links.begin(), disconnectedGraph->links.end(),
          [&](const auto& link) { return link.to.node == point; }),
          "Disconnecting a composite inlet removes its child links");
    f.undo();
    check(f.bridge.world().graph()->links.size() == expectedLinks, "Undo restores every composite child link");
}

void workflow(const Path& dir) {
    Fixture f;
    f.actors.createSignal(Sphere{});
    const auto parent=f.add("popcon");
    f.graph.enter(parent);
    const auto scan=parent+1;
    f.set(scan,"nx",3);
    f.set(scan,"ny",4);
    f.graph.select(scan);f.graph.refresh();
    check(f.graph.view().detail.at("nx").value.number()==3,"Detail shows subgraph edit");
    f.undo();
    check(f.graph.view().detail.at("ny").value.number()==21,"Undo restores child input");
    f.undo();f.undo();f.undo();
    check(f.bridge.world().actors().empty() && !f.graph.node(parent) && !f.project.history().dirty,
          "Undo across subgraph, root and Actor returns to original document");
    f.redo();f.redo();f.redo();f.redo();
    check(f.bridge.world().actors().size()==1 && f.graph.node(scan),"Redo restores actor and nested identities");
    f.run(parent);
    auto firstMask=f.output("mask");
    check(std::get<PinValue::Array>(firstMask.data).size()==4 &&
          std::get<PinValue::Array>(std::get<PinValue::Array>(firstMask.data).front().data).size()==3,"Non-square [y][x] grid");
    f.set(parent,"ge",PinValue::Fields{{"Qfus",1e12}});
    check(f.graph.node(parent)->status == RunStatus::Stale,"Parent is stale after criterion edit");
    f.run(parent);
    check(firstMask!=f.output("mask") && f.graph.node(scan)->runs==1,"Editing a threshold reuses the scan");
    f.set(parent,"nx",5);
    f.graph.select(scan); f.graph.refresh();
    check(f.graph.view().detail.at("nx").value.number()==3 &&
          f.graph.view().detail.at("nx").hasInputSource,
          "A manual child input takes precedence over a mapped parent value");
    f.edit(ResetPin{{scan,"nx"}});
    check(f.graph.view().detail.at("nx").value.number()==5,"Reset resumes the mapped value");
    f.undo();
    f.undo();
    const auto other=f.add("popcon");
    f.set(other,"nx",3);f.set(other,"ny",4);
    f.run(other);
    check(f.output("mask")==firstMask,"Two parents have independent thresholds");
    const auto replacement=f.add("parameters",parent);
    // Use a different named field for the upper bound; edit the actual internal wiring.
    f.edit(RemoveMapping{{parent, Direction::Input, "tauE", {scan, "tauE"}}});
    f.wire(replacement,"tauE",scan,"tauE");
    f.set(scan,"tauE",0.1);
    f.run(parent);
    auto firstGrid=f.output("Pheat");
    check(f.graph.node(scan)->runs==2 && f.graph.node(other+1)->runs==1,"Only edited instance recomputed");
    f.run(other);
    check(f.output("Pheat")!=firstGrid,"Edited internal tauE connection changes physical outputs");
    const auto point=f.add("point");
    const auto params=f.add("parameters");
    f.wire(params,"Ti0",point,"Ti0");
    f.set(params,"Ti0",10);
    f.run(point);
    const auto power10=f.output("Pfus");
    f.set(params,"Ti0",15);f.run(point);
    check(f.output("Pfus")!=power10,"Physical input changes power");
    f.undo();
    check(f.graph.node(point)->status == RunStatus::Stale,"Undo invalidates the result obtained with 15 keV");
    f.run(point);
    check(f.output("Pfus")==power10,"Restored input reproduces the result");
    const auto standalone=f.add("window");
    f.wire(parent,"grid",standalone,"grid");
    f.run(standalone);
    f.set(standalone,"ge",PinValue::Fields{{"Qfus",1e12}});f.run(standalone);
    check(f.graph.node(scan)->runs==2,"Running separate window never evaluates upstream");
    f.set(parent,"nx",4);
    f.graph.play(standalone);f.graph.refresh();
    check(f.graph.error().find("Run upstream")!=std::string::npos,"Stale upstream identified");
    f.undo();
    f.reject(ConnectPins{{params, "ni0"}, {point, "Ti0"}, true});
    f.reject(ConnectPins{{params, "Ti0"}, {point, "Ti0"}});
    f.reject(ConnectPins{{scan, "Pfus"}, {point, "Ti0"}});
    const auto missing=f.add("point",0,"");
    f.graph.play(missing);f.graph.refresh();
    check(f.graph.error().find("a_c")!=std::string::npos,"Missing input names appear in Detail");
    f.set(point,"a_c",-1);
    f.graph.play(point);f.graph.refresh();
    check(!f.graph.error().empty() && f.graph.node(point)->status == RunStatus::Error,"Solver errors reach UIProxy");
    f.undo();
    const auto graphBefore=f.bridge.world().graph();
    f.edit(DeleteNode{parent});
    check(!f.graph.node(scan),"Deleting a parent removes its children");
    f.undo();
    check(*f.bridge.world().graph()==*graphBefore,"Undo restores complete subtree, links and mappings");

    const auto path=dir/"workflow.fuse";
    f.project.saveProjectSignal(path);
    check(!f.project.history().dirty && f.project.history().canUndo,"Save point is part of shared history");
    f.project.openProjectSignal(path);f.graph.refresh();
    check(*f.bridge.world().graph()==*graphBefore && !f.project.history().canUndo
          && f.graph.selection()==0 && f.graph.node(scan)->runs==0,"Document round trip with fresh session state");
    check(f.bridge.graphView(scan).detail.at("tauE").value.number()==0.1,
          "A manual input on a wired pin survives reopening");
    f.run(parent);check(f.output("Pheat")==firstGrid,"First edited subgraph reproduces result after reloading");
    f.run(other);check(f.output("mask")==firstMask,"Second instance reproduces independent result after reloading");

    f.set(other,"nx",6);
    const auto current=f.bridge.world().graph();
    auto damaged=graphJson::encode(*current);
    damaged.at("links").as_array().front().at("from")=json::array{scan,"missing_pin"};
    auto invalid=dir/"broken.fuse";
    std::ofstream(invalid)<<json::serialize(json::object{{"version",4},{"world",json::object{{"actors",json::array{}},{"graph",damaged}}}});
    bool rejected=false;
    try {f.project.openProjectSignal(invalid);}catch(const std::exception&){rejected=true;}
    check(rejected && f.bridge.world().graph()==current && f.project.path()==path && f.project.history().dirty,
          "Opening a broken graph preserves the live document");
    f.undo();check(!f.project.history().dirty,"Undo to saved cursor after failed open");
    auto legacy=dir/"legacy.fuse";
    std::ofstream(legacy)<<R"({"version":2,"world":{"actors":[{"id":42,"type":"sphere","visible":false}]}})";
    f.project.openProjectSignal(legacy);f.graph.refresh();
    check(*f.bridge.world().graph()==*emptyGraph() && !f.bridge.world().snapshot(42).visibility.visible,"v2 migration");
    f.project.openProjectSignal(FUSE_EXAMPLE);f.graph.refresh();
    f.run(2);
    check(std::get<PinValue::Array>(f.output("mask").data).size()==5,"Published example really loads and runs");

    auto archived = graphJson::encode(*f.bridge.world().graph());
    archived.at("links").as_array().back() = json::object{
        {"from", json::array{1, "parameters"}}, {"to", json::array{2, "parameters"}}};
    archived.at("mappings").as_array().push_back(json::object{
        {"parent", 2}, {"direction", "input"}, {"pin", "parameters"}, {"child", json::array{3, "parameters"}}});
    const auto legacyBundle = dir / "bundle-v3.fuse";
    std::ofstream(legacyBundle) << json::serialize(json::object{
        {"version", 3}, {"world", json::object{{"actors", json::array{}}, {"graph", archived}}}});
    f.project.openProjectSignal(legacyBundle);
    f.graph.refresh();
    check(!f.graph.node(1)->pins.outputs.count("parameters") &&
          !f.graph.node(2)->pins.inputs.count("parameters"), "v3 bundles are removed on load");
    f.set(2, "Ti0", 11);
    f.run(2);
    check(f.graph.view().detail.at("Ti0").value.number() == 11,
          "v3 local overrides keep priority over migrated bundle links");

    f.project.newProjectSignal();
    f.edit(CreateNode{NodeKind::Point, 0, {40, 70}, Configuration::Unconfigured, {}});
    const auto unconfigured = f.graph.selection();
    f.edit(RenameNode{unconfigured, " Operating point "});
    const auto draft = f.bridge.world().graph();
    const auto draftFile = dir / "unconfigured.fuse";
    f.project.saveProjectSignal(draftFile);
    f.project.openProjectSignal(draftFile);
    f.graph.refresh();
    check(*f.bridge.world().graph() == *draft, "An unconfigured node survives saving and reopening");
    f.edit(ConfigureNode{unconfigured, Configuration::Mirror});
    check(f.graph.node(unconfigured)->displayName == "Operating point", "The custom name survives reopening and configuration");
    f.edit(SetPreset{unconfigured, "BEAM"});
    const auto source = f.add("parameters");
    f.wire(source, "Ti0", unconfigured, "Ti0");
    f.run(unconfigured);
    const auto configured = f.bridge.world().graph();
    f.edit(ConfigureNode{unconfigured, Configuration::Frc});
    check(f.graph.node(unconfigured)->config == Configuration::Frc, "Changing configuration retains the node ID");
    check(f.graph.node(unconfigured)->status == RunStatus::NotRun &&
          f.graph.view().results.empty(), "Results from a different configuration stay hidden");
    f.undo();
    check(*f.bridge.world().graph() == *configured, "Undo restores the original preset, links and subgraph");
    f.redo();
    check(f.graph.node(unconfigured)->config == Configuration::Frc, "Redo restores the new configuration");
    check(f.catalogRequests == 1, "Graph edits and project switches reuse the startup catalog");
}
void copySubgraph() {
    Fixture f;
    const auto external = f.add("parameters");
    const auto group = f.add("group");
    const auto source = f.add("parameters", group);
    const auto balance = f.add("balance", group);
    f.edit(RenameNode{balance, "Custom balance"});
    f.wire(source, "Ti0", balance, "Ti0");
    f.set(balance, "Ti0", 20);
    f.edit(ExposePin{{group, Direction::Input, "density", {balance, "ni0"}}});
    f.wire(external, "ni0", group, "density");
    f.edit(ExposePin{{group, Direction::Output, "power", {balance, "Pfus"}}});
    f.run(group);

    const auto original = f.bridge.world().graph();
    f.bridge.copyNode(group);
    check(f.bridge.world().graph() == original, "Copy leaves the document untouched");
    f.set(balance, "Ti0", 25);
    f.edit(DeleteNode{group});
    const auto before = f.bridge.world().graph();
    const auto pasted = f.bridge.pasteNode(0, {450, 200});
    f.graph.refresh();
    const auto after = f.bridge.world().graph();
    const auto child = std::find_if(after->nodes.begin(), after->nodes.end(), [&](const GraphNode& node) {
        return node.parent == pasted && node.kind == NodeKind::Balance;
    });
    check(pasted != group && child != after->nodes.end() && child->id != balance && child->displayName() == "Custom balance" &&
          child->values.at("Ti0").number() == 20 && child->manualInputs.count("Ti0"),
          "Paste uses a copy-time snapshot of edited descendants and allocates new IDs");
    check(after->links.size() == 1 && after->links.front().from.node != source &&
          after->links.front().to.node == child->id &&
          after->mappings.size() == 2 && after->mappings.front().parent == pasted &&
          after->mappings.front().child.node == child->id,
          "Clipboard remaps internal links and exposures and drops external links");
    check(f.graph.node(pasted)->status == RunStatus::NotRun && f.graph.node(pasted)->position == Position{450, 200},
          "Paste positions the copy and starts with fresh runtime results");
    f.undo();
    check(f.bridge.world().graph() == before, "Undo removes the entire pasted subtree");
    f.redo();
    check(f.bridge.world().graph() == after, "Redo restores the pasted subtree as one command");
    check(*graphJson::decode(graphJson::encode(*after)) == *after, "Pasted nodes serialize as ordinary graph nodes");
}

void plotWorkflow(const std::filesystem::path& dir) {
    Fixture f;
    const auto group = f.add("group");
    const auto point = f.add("point", group);
    const auto profile = f.add("plot_profile", group, "");
    const auto geometry = f.add("plot_geometry", group, "");
    f.edit(ConnectPins{{point, {}, true}, {profile, {}, true}});
    f.edit(ConnectPins{{point, {}, true}, {geometry, {}, true}});
    const auto before = f.bridge.world().graph();
    f.graph.drawPlot(profile);
    f.graph.refresh();
    check(f.graph.error().find("Run upstream") != std::string::npos &&
          f.bridge.world().graph() == before && f.graph.node(point)->runs == 0,
          "Draw with an unrun source leaves the graph and the solver untouched");
    f.run(group);
    check(f.graph.node(point)->runs == 1 && !f.graph.node(profile)->plotSnapshot,
          "Running a group solves its calculation nodes without drawing its plots");
    f.graph.drawPlot(profile);
    f.graph.refresh();
    const auto snapshot = f.graph.node(profile)->plotSnapshot;
    check(snapshot && snapshot->sections.front().series.size() == 2 && f.graph.node(profile)->pins.outputs.empty(),
          "Profile Draw captures both linked curves in an input-only node");
    f.graph.showPlot(profile);
    check(f.graph.plotTabs().count(profile), "Show opens the snapshot");
    f.graph.closePlot(profile);
    check(f.graph.plotTabs().empty() && f.graph.node(profile)->plotSnapshot == snapshot,
          "Closing a tab only hides the snapshot");
    f.undo();
    check(!f.graph.node(profile)->plotSnapshot, "Undo removes the first snapshot");
    f.redo();
    check(f.graph.node(profile)->plotSnapshot == snapshot, "Redo restores the snapshot");
    f.graph.drawPlot(geometry);
    f.graph.refresh();
    const auto shape = f.graph.node(geometry)->plotSnapshot;
    check(shape && shape->sections.front().series.size() == 2 && f.graph.node(point)->runs == 1,
          "Geometry Draw renders both sides of the mirror without solving again");
    f.set(point, "Ti0", 12);
    f.graph.drawPlot(profile);
    f.graph.refresh();
    check(f.graph.error().find("Stale") != std::string::npos && f.graph.node(profile)->plotSnapshot == snapshot,
          "A stale upstream result leaves the last usable snapshot available");

    f.project.openProjectSignal(FUSE_EXAMPLE);
    f.graph.refresh();
    const auto plot = f.add("plot_popcon", 0, "");
    f.edit(ConnectPins{{2, {}, true}, {plot, {}, true}});
    f.run(2);
    f.graph.drawPlot(plot);
    f.graph.refresh();
    const auto popcon = f.graph.node(plot)->plotSnapshot;
    check(popcon && popcon->scanBounds && popcon->xLabel.find("Ti0") != std::string::npos &&
          popcon->yLabel.find("10²⁰") != std::string::npos,
          "POPCON takes scan axes and display units from an existing graph");
    const auto& series = popcon->sections.front().series;
    check(std::any_of(series.begin(), series.end(), [](const auto& item) {return item.style == PlotStyle::Segments;}),
          "A real scan produces contour segments");
    const auto savedGraph = f.bridge.world().graph();
    const auto file = dir / "plots.fuse";
    writeWorld(file, f.bridge.world(), SaveMode::Create);
    f.project.openProjectSignal(file);
    f.graph.refresh();
    check(f.graph.node(plot)->plotSnapshot != nullptr && f.graph.node(2)->runs == 0,
          "Saved plot snapshots reopen without requiring a new scan");
    check(*graphJson::decode(graphJson::encode(*savedGraph)) == *savedGraph, "Plot snapshots round-trip through the document codec");
#if BOOST_VERSION >= 108300
    check(*f.bridge.world().graph() == *savedGraph, "The whole plot document survives reopening");
#endif
}
}
int main() {
    char pattern[]="/tmp/fuse-workflow-XXXXXX";
    const auto path=::mkdtemp(pattern);
    if (!path) return 1;
    int code=0;
    try {nodeNames(); compositeWiring(); workflow(path); copySubgraph(); plotWorkflow(path);}
    catch(const std::exception& error){std::cerr<<error.what()<<'\n';code=1;}
    std::filesystem::remove_all(path);
    return code;
}
