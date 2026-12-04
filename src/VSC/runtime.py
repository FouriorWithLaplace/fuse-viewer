"""Python graph evaluator used by the numerical reference tests."""
import hashlib
import json
from dataclasses import dataclass
from functools import lru_cache
from weakref import proxy

from graph import COMPOSITE_KINDS, Graph, check_value
from physics import REGISTRY, calculate, defaults


@dataclass
class Result:
    config: str
    signature: bytes
    outputs: dict
    count: int


class UpstreamError(ValueError):
    pass


class MissingOutput(UpstreamError):
    pass


def digest(value):
    return hashlib.sha256(json.dumps(value, sort_keys=True, separators=(",", ":")).encode()).digest()


class Evaluation:
    def __init__(self, document, cache, failures):
        self.graph = Graph(document)
        self.cache = cache
        self.failures = failures
        # Per evaluation pass, never shared between documents.
        # Do not bind a cache back to self: large scan matrices should be released
        # as soon as this request finishes, without waiting for cyclic GC.
        owner = proxy(self)
        self.binding = lru_cache(None)(lambda ident, key: owner._binding(ident, key))
        self.state = lru_cache(None)(lambda ident: owner._state(ident))
        self.signature = lru_cache(None)(lambda ident: owner._signature(ident))
        self.node_defaults = {i: defaults(n) for i, n in self.graph.nodes.items()}

    def _binding(self, ident, key):
        endpoint = (ident, key)
        node = self.graph.nodes[ident]
        source = self.graph.sources.get(endpoint)
        if source and endpoint in self.graph.auto_matches:
            try:
                value = self.output(*source)
                if value is not None:
                    return value, f"#{source[0]}.{source[1]}"
            except MissingOutput:
                pass
        if source and endpoint not in self.graph.fallbacks:
            return self.output(*source), f"#{source[0]}.{source[1]}"
        inherited = None
        if endpoint in self.graph.inlets:
            parent, pin = self.graph.inlets[endpoint]
            value, origin = self.binding(parent, pin)
            if origin == "Explicitly unset":
                return None, origin
            if origin != "Unset":
                inherited = (value, f"Parent #{parent}.{pin}")
                if origin not in ("Preset", "Solver default"):
                    return inherited
        if key in node["values"]:
            if node["values"][key] is None:
                return None, "Explicitly unset"
            return node["values"][key], "Override"
        if source:
            try:
                value = self.output(*source, allow_unset=True)
                return value, "Explicitly unset" if value is None else f"#{source[0]}.{source[1]}"
            except MissingOutput:
                pass
        if inherited is not None:
            return inherited
        values = self.node_defaults[ident]
        if key in values:
            preset = REGISTRY[node["config"]].presets.get(node["preset"], {})
            return values[key], "Preset" if key in preset else "Solver default"
        return None, "Unset"

    def inputs(self, ident):
        node = self.graph.nodes[ident]
        direction = "output" if node["kind"] == "parameters" else "input"
        values = {}
        for key, descriptor in self.graph.ports(node, direction).items():
            value, origin = self.binding(ident, key)
            if origin not in ("Unset", "Explicitly unset"):
                check_value(value, descriptor, key)
                values[key] = int(value) if descriptor["type"] == "integer" else value
        return values

    def output(self, ident, key, allow_unset=False):
        node = self.graph.nodes[ident]
        if node["kind"] == "parameters":
            value, origin = self.binding(ident, key)
            if allow_unset and origin == "Explicitly unset":
                return None
            if origin in ("Unset", "Explicitly unset"):
                raise MissingOutput(f"Missing source value: #{ident}.{key}")
            return value
        if self.state(ident) != "Ready":
            raise UpstreamError(f"Run upstream #{ident} ({node['kind']}) first: {self.state(ident)}")
        if key not in self.cache[ident].outputs:
            raise MissingOutput(f"Output #{ident}.{key} is unavailable for this result")
        return self.cache[ident].outputs[key]

    def children(self, ident):
        return [i for i, n in self.graph.nodes.items() if n["parent"] == ident]

    def input_wiring(self, ident):
        wiring = {}
        for key in self.graph.ports(self.graph.nodes[ident], "input"):
            endpoint = (ident, key)
            path = []
            while endpoint in self.graph.inlets:
                endpoint = self.graph.inlets[endpoint]
                path.append(("mapping", endpoint))
            if endpoint in self.graph.sources:
                path.append(("link", self.graph.sources[endpoint], endpoint in self.graph.fallbacks))
            if path:
                wiring[key] = path
        return wiring

    def _signature(self, ident):
        node = self.graph.nodes[ident]
        if node["kind"] in COMPOSITE_KINDS:
            children = self.children(ident)
            if any(self.state(i) != "Ready" for i in children):
                raise UpstreamError("Subgraph needs evaluation")
            members = [(i, self.signature(i).hex()) for i in children]
            mappings = [m for m in self.graph.maps if m["parent"] == ident]
            return digest((members, mappings, self.inputs(ident), self.input_wiring(ident)))
        return digest((node["kind"], node["config"], self.inputs(ident),
                       self.input_wiring(ident)))

    def _state(self, ident):
        if not self.graph.nodes[ident]["config"]:
            return "Choose configuration"
        if self.graph.nodes[ident]["kind"] == "parameters":
            return "Ready"
        if ident in self.failures:
            return "Error"
        old = self.cache.get(ident)
        if not old or old.config != self.graph.nodes[ident]["config"]:
            return "Not run"
        try:
            return "Ready" if old.signature == self.signature(ident) else "Stale"
        except (KeyError, ValueError):
            return "Stale"

    def invalidate_memos(self):
        self.state.cache_clear()
        self.binding.cache_clear()
        self.signature.cache_clear()

    def run(self, ident, force=True):
        node = self.graph.nodes[ident]
        kind = node["kind"]
        if not node["config"]:
            raise ValueError(f"Choose a configuration in Detail for #{ident} ({kind})")
        if kind == "parameters" or not force and self.state(ident) == "Ready":
            return
        try:
            if kind in COMPOSITE_KINDS:
                self.inputs(ident)  # Check all external dependencies before starting children.
                self.run_children(ident)
                outputs = {}
                for (owner, key), (child, pin) in self.graph.outlets.items():
                    if owner == ident:
                        # Optional VSC outputs (e.g. invalid_fields) may be absent.
                        if self.graph.nodes[child]["kind"] == "parameters" or pin in self.cache[child].outputs:
                            outputs[key] = self.output(child, pin)
            else:
                inputs = self.inputs(ident)
                if kind == "import" and "file" not in inputs:
                    raise ValueError("Missing input: file")
                outputs = calculate(kind, node["config"], inputs)
            signature = self.signature(ident)
            previous = self.cache.get(ident)
            config = node["config"]
            count = previous.count + 1 if previous and previous.config == config else 1
            self.cache[ident] = Result(config, signature, outputs, count)
            self.failures.pop(ident, None)
        except Exception as error:
            self.failures[ident] = str(error)
            raise
        finally:
            self.invalidate_memos()

    def run_children(self, parent):
        done = set()

        def visit(ident):
            if ident in done:
                return
            for target, source in self.graph.sources.items():
                if target[0] == ident:
                    visit(source[0])
            self.run(ident, force=False)
            done.add(ident)

        for ident in self.children(parent):
            visit(ident)

    def view(self, selected=0):
        nodes = []
        for ident, node in self.graph.nodes.items():
            copied = {k: node[k] for k in ("id", "parent", "kind", "config", "preset", "position")}
            copied["ports"] = node.get("ports", {})
            copied["inputs"] = self.graph.ports(node, "input")
            copied["outputs"] = self.graph.ports(node, "output")
            copied["status"] = self.state(ident)
            copied["error"] = self.failures.get(ident, "")
            result = self.cache.get(ident)
            copied["runs"] = result.count if result and result.config == node["config"] else 0
            nodes.append(copied)
        detail = {}
        if selected in self.graph.nodes:
            node = self.graph.nodes[selected]
            direction = "output" if node["kind"] == "parameters" else "input"
            for key in self.graph.ports(node, direction):
                try:
                    value, origin = self.binding(selected, key)
                    if key == "file" and value:
                        value = value["name"]
                except (KeyError, ValueError) as error:
                    value, origin = None, str(error)
                detail[key] = dict(value=value, source=origin)
        result = self.cache.get(selected) if selected in self.graph.nodes else None
        if result and result.config != self.graph.nodes[selected]["config"]:
            result = None
        return dict(nodes=nodes, selected=selected, links=self.graph.links, mappings=self.graph.maps,
                    detail=detail, results=result.outputs if result else {})
