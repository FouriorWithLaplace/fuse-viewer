"""Local typed worker for VSC initialization and numerical calculation."""
import io
from pathlib import Path
import sys

sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "third_party" / "vsc"))
from graph import add_node, empty, migrate_parameter_bundles, KINDS
from physics import REGISTRY, calculate, clean, defaults, schema
from wire import read_value, write_value


def prepare():
    configurations = []
    for config, spec in REGISTRY.items():
        kinds = [k for k in KINDS if k != "import" or config in ("tokamak", "stellarator")]
        definitions = {}
        presets = list(spec.presets)
        for kind in kinds:
            inputs, outputs = schema(kind, config)
            template = empty()
            add_node(template, 1, kind, config, "", 0, [0, 0])
            baseline = defaults(dict(kind=kind, config=config, preset=""))
            overrides = {}
            for preset in presets:
                values = defaults(dict(kind=kind, config=config, preset=preset))
                overrides[preset] = {k: v for k, v in values.items()
                                     if k in spec.presets[preset] or k not in baseline}
            definitions[kind] = dict(inputs=inputs, outputs=outputs, defaults=baseline,
                                     presets=overrides, template=template)
        contours = [dict(field=c["f"], label=c["label"], levels=c["lv"], scale=c.get("scale", 1),
                         color=int(c["c"].lstrip("#"), 16), weight=c.get("w", 1.6), visible=c.get("on", False))
                    for c in spec.contour_spec]
        configurations.append(dict(config=config, presets=presets, definitions=definitions, contours=contours))
    return clean(dict(kinds=KINDS, configurations=configurations))


def serve():
    source, sink = sys.stdin.buffer, sys.stdout.buffer
    # Physics diagnostics must not enter the binary channel.
    sys.stdout = sys.stderr
    while True:
        try:
            req = read_value(source)
        except EOFError:
            return
        reply = io.BytesIO()
        try:
            op = req["op"]
            if op == "prepare":
                result = prepare()
            elif op == "calculate":
                result = calculate(req["kind"], req["config"], req["inputs"])
            elif op == "migrate_v3":
                result = migrate_parameter_bundles(req["document"])
            else:
                raise ValueError(f"Unknown operation: {op}")
            write_value(reply, {"result": result})
        except Exception as error:
            reply = io.BytesIO()
            write_value(reply, {"error": f"{type(error).__name__}: {error}"})
        sink.write(reply.getbuffer())
        sink.flush()


if __name__ == "__main__":
    serve()
