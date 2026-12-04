"""Graph document operations. Edits are applied to detached document snapshots."""
import base64
import math
from pathlib import Path

from physics import REGISTRY, catalog, defaults, schema


KINDS = ("parameters", "point", "balance", "geometry", "profile", "import", "scan", "window", "popcon", "group",
         "plot_popcon", "plot_geometry", "plot_profile")
COMPOSITE_KINDS = {"point", "popcon", "group"}


def empty():
    return {"nodes": [], "links": [], "mappings": []}


def is_number(value):
    return type(value) in (int, float) and math.isfinite(value)


def check_value(value, descriptor, key):
    kind = descriptor["type"]
    if kind == "number":
        ok = is_number(value)
    elif kind == "integer":
        ok = is_number(value) and value == int(value)
    elif kind == "string":
        ok = isinstance(value, str)
    elif kind == "object":
        ok = isinstance(value, dict)
    elif kind == "file":
        ok = isinstance(value, dict) and isinstance(value.get("name"), str) and isinstance(value.get("base64"), str)
        if ok:
            base64.b64decode(value["base64"], validate=True)
    elif kind == "tensor3":
        ok = isinstance(value, list) and all(isinstance(m, list) and all(isinstance(row, list) and all(is_number(x) for x in row) for row in m) for m in value)
    elif kind == "vector":
        ok = isinstance(value, list) and all(is_number(x) for x in value)
    elif kind in ("matrix", "bool_matrix"):
        ok = (isinstance(value, list) and all(isinstance(row, list) for row in value)
              and len({len(row) for row in value}) <= 1
              and all((is_number(x) or x is None) if kind == "matrix" else type(x) is bool for row in value for x in row))
    else:
        ok = False
    if not ok:
        raise ValueError(f"{key}: expected {kind}")


def compatible(a, b):
    return (a["type"] == b["type"] and all(not a[k] or not b[k] or a[k] == b[k]
            for k in ("unit", "quantity")))


class Graph:
    def __init__(self, document):
        self.document = document
        self.nodes = {node["id"]: node for node in document["nodes"]}
        self.links = document["links"]
        self.maps = document["mappings"]
        self.sources = {tuple(e["to"]): tuple(e["from"]) for e in self.links}
        self.fallbacks = {tuple(e["to"]) for e in self.links if e.get("fallback", False)}
        self.auto_matches = {tuple(e["to"]) for e in self.links if e.get("auto_match", False)}
        self.inlets = {tuple(m["child"]): (m["parent"], m["pin"])
                       for m in self.maps if m["direction"] == "input"}
        self.outlets = {(m["parent"], m["pin"]): tuple(m["child"])
                        for m in self.maps if m["direction"] == "output"}

    def ports(self, node, direction):
        base = schema(node["kind"], node["config"])[direction == "output"]
        return {**base, **node.get("ports", {}).get(direction, {})}

    def descriptor(self, endpoint, direction):
        node_id, key = endpoint
        if type(node_id) is not int or node_id not in self.nodes:
            raise ValueError(f"Unknown endpoint node: {node_id}")
        ports = self.ports(self.nodes[node_id], direction)
        if key not in ports:
            raise ValueError(f"Unknown {direction} pin: #{node_id}.{key}")
        return ports[key]

    def validate(self):
        if not all(isinstance(self.document[k], list) for k in ("nodes", "links", "mappings")):
            raise ValueError("Invalid graph collections")
        if len(self.nodes) != len(self.document["nodes"]):
            raise ValueError("Duplicate node ID")
        for node in self.nodes.values():
            ident, parent = node["id"], node["parent"]
            if type(ident) is not int or not 0 < ident < (1 << 60) or type(parent) is not int:
                raise ValueError("Invalid node ID")
            owner = self.nodes.get(parent)
            if parent and (not owner or owner["kind"] not in COMPOSITE_KINDS or not owner["config"]):
                raise ValueError("Invalid subgraph owner")
            seen = {ident}
            while parent:
                if parent in seen:
                    raise ValueError("Recursive subgraph")
                seen.add(parent)
                parent = self.nodes[parent]["parent"]
            config, preset = node["config"], node["preset"]
            if node["kind"] not in KINDS:
                raise ValueError(f"Unknown node kind: {node['kind']}")
            if not config:
                if config != "" or preset != "" or node["values"] or node.get("ports"):
                    raise ValueError("Unconfigured nodes cannot store a preset, values or pins")
            elif config not in REGISTRY or preset and preset not in REGISTRY[config].presets:
                raise ValueError(f"Unknown configuration/preset: {config}/{preset}")
            for side, added in node.get("ports", {}).items():
                if node["kind"] not in COMPOSITE_KINDS or side not in ("input", "output"):
                    raise ValueError("Only subgraphs can declare interface pins")
                for key, desc in added.items():
                    if not key or key in schema(node["kind"], config)[side == "output"]:
                        raise ValueError("Duplicate interface pin")
                    if set(desc) != {"type", "quantity", "unit", "description"} or not all(isinstance(v, str) for v in desc.values()):
                        raise ValueError("Invalid port descriptor")
                    if desc["type"] not in ("integer","string","number","vector","object","file","matrix","tensor3","bool_matrix"):
                        raise ValueError("Unknown port type")
            direction = "output" if node["kind"] == "parameters" else "input"
            ports = self.ports(node, direction)
            if len(node["position"]) != 2 or not all(is_number(x) for x in node["position"]):
                raise ValueError("Invalid canvas position")
            for key, value in node["values"].items():
                if key not in ports:
                    raise ValueError(f"Unknown editable pin: {key}")
                if value is not None:
                    check_value(value, ports[key], key)
        if any(type(e.get("fallback", False)) is not bool for e in self.links):
            raise ValueError("Invalid link fallback flag")
        if any(type(e.get("auto_match", False)) is not bool for e in self.links):
            raise ValueError("Invalid composite-link flag")
        if len(self.sources) != len(self.links):
            raise ValueError("An input accepts only one connection")
        for target, source in self.sources.items():
            a, b = self.descriptor(source, "output"), self.descriptor(target, "input")
            if self.nodes[source[0]]["parent"] != self.nodes[target[0]]["parent"]:
                raise ValueError("Use a parent pin mapping to cross a subgraph boundary")
            if not compatible(a, b):
                raise ValueError(f"Incompatible pins: {source} {a['type']} {a['unit']} -> {target} {b['type']} {b['unit']}")
        if len(self.inlets) + len(self.outlets) != len(self.maps):
            raise ValueError("Duplicate parent mapping")
        for m in self.maps:
            direction = m["direction"]
            child = tuple(m["child"])
            if direction not in ("input", "output"):
                raise ValueError("Invalid mapping direction")
            a = self.descriptor((m["parent"], m["pin"]), direction)
            b = self.descriptor(child, direction)
            if self.nodes[child[0]]["parent"] != m["parent"] or not compatible(a, b):
                raise ValueError("Invalid parent/child pin mapping")
            if direction == "input" and child in self.sources:
                raise ValueError("Mapped child input already connected")
        ordered = set()
        active = set()
        deps = {}
        for target, source in self.sources.items():
            deps.setdefault(target[0], []).append(source[0])

        def visit(node_id):
            if node_id in active:
                raise ValueError("Computational cycle")
            if node_id not in ordered:
                active.add(node_id)
                for other in deps.get(node_id, ()):
                    visit(other)
                active.remove(node_id)
                ordered.add(node_id)
        for node_id in self.nodes:
            visit(node_id)


def migrate_parameter_bundles(doc):
    """Expand v3 parameter-package endpoints into individual typed pins."""
    original = Graph(doc)
    if len(original.sources) != len(original.links):
        raise ValueError("An input accepts only one connection")
    if len(original.inlets) + len(original.outlets) != len(original.maps):
        raise ValueError("Duplicate parent mapping")
    bundles = {}
    for node in original.nodes.values():
        ident, config, kind = (node[k] for k in ("id", "config", "kind"))
        if not config:
            continue
        params = catalog(config)[0]
        inputs, outputs = schema(kind, config)
        if kind in ("point", "balance", "geometry", "profile", "scan", "popcon"):
            bundles["input", ident, "parameters"] = {k: k for k in params}
        if kind in ("parameters", "import"):
            bundles["output", ident, "parameters"] = {k: k for k in outputs}
        if kind in ("point", "balance"):
            bundles["output", ident, "inputs"] = {k: "input." + k for k in params}
        for direction, ports in node.get("ports", {}).items():
            for pin, desc in list(ports.items()):
                if desc["type"] != "object" or not desc["quantity"].endswith(" parameters"):
                    continue
                cfg = desc["quantity"].removesuffix(" parameters")
                fields = catalog(cfg)[0]
                base = inputs if direction == "input" else outputs
                expanded = {}
                for key, field in fields.items():
                    name = f"{pin}.{key}"
                    while name in ports or name in base:
                        name = "_" + name
                    ports[name] = field
                    expanded[key] = name
                bundles[direction, ident, pin] = expanded
                del ports[pin]
        for key, value in list(node["values"].items()):
            expanded = bundles.get(("input", ident, key))
            if expanded is None:
                continue
            del node["values"][key]
            if value is not None:
                check_value(value, {"type": "object"}, key)
                for field, item in value.items():
                    if field in expanded:
                        node["values"].setdefault(expanded[field], item)

    def expand(left, right):
        a, b = bundles.get(left), bundles.get(right)
        if a is None and b is None:
            return [(left[1:], right[1:])]
        if a is None or b is None:
            raise ValueError(f"Invalid legacy parameter connection: {left[1:]} -> {right[1:]}")
        return [((left[1], a[k]), (right[1], b[k])) for k in a if k in b]

    # Individual connections and mappings already present in v3 take priority.
    occupied = set()
    normal_links, bundle_links = [], []
    normal_maps, bundle_maps = [], []
    for link in original.links:
        source, target = ("output", *link["from"]), ("input", *link["to"])
        if source in bundles or target in bundles:
            if original.nodes[source[1]]["parent"] != original.nodes[target[1]]["parent"]:
                raise ValueError("Use a parent pin mapping to cross a subgraph boundary")
            bundle_links.append((source, target))
        else:
            normal_links.append(link)
            occupied.add(target)
    for mapping in original.maps:
        direction = mapping["direction"]
        parent = (direction, mapping["parent"], mapping["pin"])
        child = (direction, *mapping["child"])
        if parent in bundles or child in bundles:
            if original.nodes[child[1]]["parent"] != parent[1]:
                raise ValueError("Invalid parent/child pin mapping")
            bundle_maps.append((parent, child))
        else:
            normal_maps.append(mapping)
            occupied.add(child if direction == "input" else parent)
    for parent, child in bundle_maps:
        for a, b in expand(parent, child):
            endpoint = (parent[0], *(b if parent[0] == "input" else a))
            if endpoint not in occupied:
                normal_maps.append(dict(parent=a[0], direction=parent[0], pin=a[1], child=list(b)))
                occupied.add(endpoint)
    for source, target in bundle_links:
        for a, b in expand(source, target):
            if ("input", *b) not in occupied:
                normal_links.append({"from": list(a), "to": list(b), "fallback": True})
                occupied.add(("input", *b))
    doc["links"], doc["mappings"] = normal_links, normal_maps
    Graph(doc).validate()
    return doc


def add_node(doc, next_id, kind, config, preset, parent, position, node_id=None):
    def add(kind, parent, position, node_preset=preset, ident=None):
        nonlocal next_id
        if ident is None:
            ident = next_id
            next_id += 1
        doc["nodes"].append(dict(id=ident, kind=kind, config=config, preset=node_preset,
                                 parent=parent, position=position, values={}))
        return ident

    node_id = add(kind, parent, position, ident=node_id)
    if not config:
        return node_id, next_id
    if kind == "point":
        balance = add("balance", node_id, [30, 50], "")
        geometry = add("geometry", node_id, [340, 50], "")
        profile = add("profile", node_id, [650, 50], "")
        for child in (geometry, profile):
            for key in schema("balance", config)[0]:
                doc["links"].append({"from": [balance, "input." + key], "to": [child, key],
                                     "fallback": True})
        if config == "dipole":
            doc["links"].append({"from": [geometry, "shape"], "to": [profile, "surface_geometry"]})
        if config == "frc":
            doc["links"].append({"from": [balance, "K_rr"], "to": [profile, "K_rr"]})
        for key in schema("point", config)[0]:
            doc["mappings"].append(dict(parent=node_id, direction="input", pin=key, child=[balance,key]))
        for child, child_kind in ((balance, "balance"), (geometry, "geometry"), (profile, "profile")):
            for key in schema(child_kind, config)[1]:
                doc["mappings"].append(dict(parent=node_id, direction="output", pin=key, child=[child,key]))
    if kind == "popcon":
        scan = add("scan", node_id, [40, 70])
        window = add("window", node_id, [430, 70])
        doc["links"].append({"from": [scan, "grid"], "to": [window, "grid"]})
        for direction, ports in zip(("input", "output"), schema(kind, config)):
            for key in ports:
                child = window if key in ("ge", "le", "mask") else scan
                doc["mappings"].append(dict(parent=node_id, direction=direction,
                                            pin=key, child=[child, key]))
    return node_id, next_id


def remove_node(doc, graph, node_id):
    graph.nodes[node_id]
    removed = {node_id}
    while True:
        more = {n["id"] for n in graph.nodes.values() if n["parent"] in removed} - removed
        if not more:
            break
        removed.update(more)
    doc["nodes"] = [n for n in doc["nodes"] if n["id"] not in removed]
    doc["links"] = [e for e in graph.links if not removed.intersection((e["from"][0], e["to"][0]))]
    doc["mappings"] = [m for m in graph.maps if m["parent"] not in removed and m["child"][0] not in removed]


def edit(doc, action, next_id):
    graph = Graph(doc)
    op = action["op"]
    node_id = action.get("id")
    if op == "create":
        node_id, next_id = add_node(doc, next_id, action["kind"], action.get("config", ""),
                                    action.get("preset", ""), action["parent"], action["position"])
    elif op == "configure":
        node = graph.nodes[node_id]
        config = action["config"]
        if config != node["config"]:
            index = doc["nodes"].index(node)
            remove_node(doc, graph, node_id)
            replacement = len(doc["nodes"])
            _, next_id = add_node(doc, next_id, node["kind"], config, "", node["parent"],
                                  node["position"], node_id)
            doc["nodes"].insert(index, doc["nodes"].pop(replacement))
    elif op == "delete":
        remove_node(doc, graph, node_id)
    elif op == "move_many":
        for move in action["nodes"]:
            graph.nodes[move["id"]]["position"] = move["position"]
    elif op == "move":
        graph.nodes[node_id]["position"] = action["position"]
    elif op in ("set", "reset", "embed"):
        values, key = graph.nodes[node_id]["values"], action["pin"]
        if op == "reset":
            values.pop(key, None)
        elif op == "embed":
            path = Path(action["path"])
            values[key] = {"name": path.name, "base64": base64.b64encode(path.read_bytes()).decode()}
        else:
            values[key] = action["value"]
    elif op == "geometry_variant":
        node = graph.nodes[node_id]
        if node["config"] != "stellarator":
            raise ValueError("Geometry variants apply to stellarators")
        params = {**defaults(node), **node["values"]}
        mode = action["mode"]
        variant = params.get("geometry_variants", {}).get(mode)
        if not isinstance(variant, dict):
            raise ValueError(f"No {mode} geometry variant for this preset")
        # Clear conflicting representations as in the original preset selector.
        for key in ("shape", "equilibrium", "rc", "zs", "delta_h", "iota", "Vp_override", "Sw_override"):
            node["values"][key] = None
        for key in ("rc", "zs", "delta_h", "etabar", "shape", "iota", "Vp_override", "Sw_override"):
            if key in variant:
                node["values"][key] = variant[key]
    elif op == "preset":
        graph.nodes[node_id]["preset"] = action["preset"]
    elif op in ("connect", "disconnect"):
        if op == "disconnect" or action.get("replace"):
            doc["links"] = [e for e in graph.links if e["to"] != action["to"]]
        if op == "connect":
            if action.get("replace"):
                doc["mappings"] = [m for m in graph.maps
                                   if m["direction"] != "input" or m["child"] != action["to"]]
            doc["links"].append({"from": action["from"], "to": action["to"]})
    elif op == "expose":
        owner, side, key, child = (action[k] for k in ("parent", "direction", "pin", "child"))
        if not key or key in graph.ports(graph.nodes[owner], side):
            raise ValueError("Enter a unique interface pin name")
        desc = graph.descriptor(child, side)
        graph.nodes[owner].setdefault("ports", {}).setdefault(side, {})[key] = dict(desc)
        doc["mappings"].append(dict(parent=owner, direction=side, pin=key, child=child))
    elif op == "remove_port":
        owner, side, key = (action[k] for k in ("parent", "direction", "pin"))
        del graph.nodes[owner]["ports"][side][key]
        graph.nodes[owner]["values"].pop(key, None)
        end = "to" if side == "input" else "from"
        doc["links"] = [e for e in graph.links if e[end] != [owner, key]]
        doc["mappings"] = [m for m in graph.maps if not (m["direction"] == side and
                           ((m["parent"], m["pin"]) == (owner, key) or m["child"] == [owner,key]))]
    elif op in ("map", "unmap"):
        mapping = {k: action[k] for k in ("parent", "direction", "pin", "child")}
        if op == "map":
            doc["mappings"].append(mapping)
        else:
            doc["mappings"].remove(mapping)
    else:
        raise ValueError(f"Unknown edit: {op}")
    Graph(doc).validate()
    return node_id, next_id
