"""Compare desktop graph outputs with a separate interpreter running reference VSC."""
import argparse
import hashlib
import json
import math
from pathlib import Path
import subprocess
import sys
import tempfile

import h5py
from netCDF4 import Dataset
import numpy as np

ROOT = Path(__file__).resolve().parents[1]
BUNDLED = ROOT / "third_party/vsc"
MODES = [
    ("tokamak", "ITER", {"geom_model": 1}), ("tokamak", "ITER", {"geom_model": 2}),
    ("tokamak", "ITER", {"use_tauE": 0, "fT": 0, "H_fac": 1.1}),
    ("tokamak", "ITER", {"use_tauE": 0, "tauE_scaling": "st"}),
    ("tokamak", "ITER", {"use_tauE": 0, "tauE_scaling": "itpa20"}),
    ("mirror", "BEAM", {"use_tauE": 0, "Te0": 0}), ("mirror", "BEAM", {"use_tauC": 1}),
    ("frc", "FRC-DT", {"use_tauE": 0, "sep_model": "ma_xie", "m": 4}),
    ("frc", "FRC-DT", {"use_tauE": 0, "sep_model": "ma_xie", "m": 4, "f_shape": 0.8}),
    ("frc", "FRC-DT", {"geom_weighted": 1}), ("dipole", "Dipole-DD", {"ring_model": 0}),
    ("stellarator", "HELIAS", {"use_tauE": 0, "fT": 0}),
    ("tokamak", "ITER", {"cyclotron_B_nonuniform": 1, "imp_name": "W", "fimp": 0.00001}),
]


def shape_digest(shape):
    # Compare every nested coordinate and metadata field without passing the
    # large arrays for all stellarator presets between the two interpreters.
    encoded = json.dumps(shape, sort_keys=True, separators=(",", ":"), allow_nan=False)
    return hashlib.sha256(encoded.encode()).hexdigest()


def oracle(reference, full):
    sys.path.insert(0, str(reference))
    from polyfusion.configs.base import REGISTRY
    from polyfusion.io import run_case
    from polyfusion.scan import scan2d, best_region_mask
    cases = [(s.name, p, {}) for s in REGISTRY.values() for p in
             (s.presets if full else [next(iter(s.presets))])]
    points = []
    for config, preset, overrides in cases + MODES:
        result = run_case(overrides, config=config, preset=preset)
        fields = result.get("outputs", {})
        shape = result.get("shape")
        # Model 0 returns empty curves. Its visible double ellipse is sampled
        # by the reference web client instead.
        if config == "tokamak" and shape and not shape["lcfs"]["R"]:
            shape = None
        points.append([config, preset, overrides, {k: None if isinstance(v, float) and
                       not math.isfinite(v) else v for k, v in fields.items()}, result.get("errors", []),
                       shape_digest(shape) if shape else None, result.get("shape_warning")])
    grids = {}
    for config, spec in REGISTRY.items():
        d = spec.scan_defaults
        x = np.linspace(d["xmin"], d["xmax"], 3)
        y = np.linspace(d["ymin"], d["ymax"], 4)
        grid = scan2d(spec, next(iter(spec.presets.values())), d["xkey"], d["ykey"], x, y)
        grids[config] = {"fields": {k: np.where(np.isfinite(v), v, None).T.tolist()
                                    for k, v in grid.items() if isinstance(v, np.ndarray)},
                         "errors": grid["scan_errors"], "mask": best_region_mask(grid, **spec.best_window).T.tolist()}
    print(json.dumps(dict(points=points, grids=grids), allow_nan=False))


def equilibrium_files(directory):
    """Small known-boundary equilibria in all three accepted on-disk formats."""
    gfile = directory / "circle.geqdsk"
    n = 21
    d = np.linspace(-1, 1, n)
    values = [2, 2, 3, 2, 0, 3, 0, 0, .64, 2, 1e6, *([0] * 9)]
    values.extend([6] * n + [0] * (3 * n))
    values.extend((d[:, None] ** 2 + d[None, :] ** 2).flatten())
    values.extend([1] * n)
    def lines(values):
        return "\n".join("".join(f"{v:16.9E}" for v in values[i:i + 5]) for i in range(0, len(values), 5))
    theta = np.linspace(0, 2 * np.pi, 64, endpoint=False)
    coords = np.c_[3 + .8 * np.cos(theta), .8 * np.sin(theta)].flatten()
    gfile.write_text(f"circle {n} {n}\n" + lines(values) + "\n64 0\n" + lines(coords))
    vmec = directory / "wout.nc"
    with Dataset(vmec, "w") as ds:
        ds.createDimension("s", 3)
        ds.createDimension("mn", 3)
        for key, dims, values in [
            ("nfp", (), 5), ("ns", (), 3), ("xm", ("mn",), [0,1,1]), ("xn", ("mn",), [0,0,5]),
            ("rmnc", ("s","mn"), [[5.5,0,0],[5.5,.4,.1],[5.5,.55,.12]]),
            ("zmns", ("s","mn"), [[0,0,0],[0,.4,.1],[0,.55,.12]]),
            ("iotaf", ("s",), [.7,.8,.9]), ("raxis_cc", ("mn",),[5.5,.12,0]),
            ("zaxis_cs", ("mn",), [0,-.12,0]), ("Rmajor_p", (),5.5), ("Aminor_p", (),.55),
            ("volume_p", (),30), ("b0", (),2.5)]:
            ds.createVariable(key, "f8", dims)[...] = values
    desc = directory / "desc.h5"
    with h5py.File(desc, "w") as f:
        eq = f.create_group("_equilibria/0")
        for key, values in {
            "_NFP": 4, "_surface/_NFP": 4,
            "_surface/_R_basis/_modes": [[0,0,0],[0,1,0],[0,1,1]],
            "_surface/_Z_basis/_modes": [[0,-1,0],[0,-1,-1]],
            "_surface/_R_lmn": [5,.5,.1], "_surface/_Z_lmn": [.5,.1],
            "_axis/_NFP": 4, "_axis/_R_basis/_modes": [[0,0,0],[0,0,1]],
            "_axis/_Z_basis/_modes": [[0,0,-1]], "_axis/_R_n": [5,.1], "_axis/_Z_n": [-.1],
            "_iota/_basis/_modes": [[0,0,0],[2,0,0]], "_iota/_params": [.4,.09],
        }.items():
            eq.create_dataset(key, data=values)
    return [gfile, vmec, desc]


def compare(reference, full):
    expected = json.loads(subprocess.check_output([sys.executable, "-B", __file__, "--oracle",
                          "--reference", str(reference), *(["--full"] if full else [])]))
    sys.path[:0] = [str(ROOT / "src/VSC"), str(BUNDLED)]
    from graph import edit, empty, migrate_parameter_bundles
    from physics import calculate, defaults, schema, REGISTRY
    from runtime import Evaluation
    for cfg, preset, overrides, fields, errors, reference_shape, warning in expected["points"]:
        doc = empty()
        edit(doc, dict(op="create",kind="point",config=cfg,preset=preset,parent=0,position=[0,0]), 1)
        doc["nodes"][0]["values"].update(overrides)
        graph = Evaluation(doc, {}, {})
        try:
            graph.run(1)
            values = graph.cache[1].outputs
        except ValueError as error:
            assert errors and all(s in str(error) for s in errors), (cfg, preset, error)
            print(cfg, preset, overrides, "validation matches", errors)
            continue
        assert not errors
        assert values.keys() <= schema("point", cfg)[1].keys()
        for k, value in fields.items():
            if isinstance(value, (float, int)):
                assert math.isclose(value, values[k], rel_tol=1e-9, abs_tol=1e-10), (cfg,preset,k)
            else:
                assert values[k] == value, (cfg,preset,k)
        assert values.get("shape") or values.get("shape_warning")
        assert values.get("shape_warning") == warning, (cfg, preset, "geometry warning")
        if reference_shape:
            assert shape_digest(values["shape"]) == reference_shape, (cfg, preset, "geometry")
        print(cfg, preset, overrides, "matches")
    # Migrating an archived v3 line preserves dynamic geometry variant changes.
    doc = empty()
    for ident, kind in ((1, "parameters"), (2, "point")):
        edit(doc, dict(op="create", kind=kind, config="stellarator", preset="W7-X",
                       position=[0,0], parent=0), ident)
    doc["links"].append({"from":[1,"parameters"],"to":[2,"parameters"]})
    migrate_parameter_bundles(doc)
    edit(doc, {"op":"geometry_variant","id":1,"mode":"axis"}, 6)
    evaluation = Evaluation(doc, {}, {})
    evaluation.run(2)
    fields = evaluation.cache[2].outputs
    assert "input.shape" not in fields and fields["input.rc"] and fields["input.zs"]

    # Publish a typed output from an independently assembled user composite.
    doc = empty()
    edit(doc, dict(op="create",kind="group",config="tokamak",preset="",parent=0,position=[0,0]), 1)
    edit(doc, dict(op="create",kind="balance",config="tokamak",preset="ITER",parent=1,position=[0,0]), 2)
    edit(doc, dict(op="expose",parent=1,direction="output",pin="power",child=[2,"Pfus"]), 3)
    evaluation = Evaluation(json.loads(json.dumps(doc)), {}, {})
    evaluation.run(1)
    assert evaluation.cache[1].outputs["power"] == evaluation.cache[2].outputs["Pfus"]

    # Reconnecting a parent to an equivalent parameter node still edits the
    # active wiring. The cached output remains available until the next play.
    doc = empty()
    next_id = 1
    for kind in ("parameters", "parameters", "point"):
        _, next_id = edit(doc, dict(op="create", kind=kind, config="tokamak",
                          preset="ITER", parent=0, position=[0,0]), next_id)
    edit(doc, dict(op="expose", parent=3, direction="output", pin="power", child=[4,"Pfus"]), next_id)
    edit(doc, {"op":"connect","from":[1,"Ti0"],"to":[3,"Ti0"]}, next_id)
    cache = {}
    Evaluation(doc, cache, {}).run(3)
    before = cache[3].outputs["power"]
    edit(doc, {"op":"connect","replace":True,"from":[2,"Ti0"],"to":[3,"Ti0"]}, next_id)
    evaluation = Evaluation(doc, cache, {})
    assert evaluation.state(3) == evaluation.state(4) == "Stale"
    assert evaluation.view(3)["results"]["power"] == before
    evaluation.run(3)
    assert evaluation.state(3) == "Ready" and cache[4].count == 2 and cache[3].outputs["power"] == before

    for cfg, baseline in expected["grids"].items():
        values = defaults(dict(kind="scan", config=cfg, preset=next(iter(REGISTRY[cfg].presets))))
        out = calculate("scan", cfg, {**values, "nx": 3, "ny": 4})
        for k, matrix in baseline["fields"].items():
            np.testing.assert_allclose(np.asarray(out[k], float), np.asarray(matrix, float),
                                       rtol=1e-9, atol=1e-10, equal_nan=True)
        assert out["scan_errors"] == baseline["errors"]
        actual = calculate("window", cfg, {"grid":out["grid"], **REGISTRY[cfg].best_window})
        assert actual["mask"] == baseline["mask"]
    with tempfile.TemporaryDirectory() as td:
        files = equilibrium_files(Path(td))
        if full:
            source = reference / "polyfusion/tests/data/test_1.geqdsk"
            if source.is_file():
                files.append(source)
        for path in files:
            cfg, preset = ("tokamak","ITER") if path.suffix == ".geqdsk" else ("stellarator","HELIAS")
            doc = empty()
            for i, kind in enumerate(("import","point"), 1):
                edit(doc, dict(op="create", kind=kind, config=cfg, preset=preset, parent=0, position=[0,0]), i)
            edit(doc, dict(op="embed", id=1, pin="file", path=str(path)), 3)
            fields = ("geom_model", "eq", "R0", "A", "kappa", "delta") if cfg == "tokamak" else (
                "R0", "a", "N_fp", "shape", "iota", "Vp_override", "Sw_override", "equilibrium", "B0")
            for key in fields:
                edit(doc, {"op":"connect","from":[1,key],"to":[2,key]}, 3)
            if path.parent == Path(td):
                path.unlink()
            graph = Evaluation(json.loads(json.dumps(doc)), {}, {})
            graph.run(1)
            graph.run(2)
            result = graph.cache[2].outputs
            if cfg == "tokamak":
                assert len(result["input.eq"]["boundary"]["R"]) >= 64
            else:
                eq = result["input.equilibrium"]
                assert eq["source"]["filename"] == path.name
                assert result["Vp"] == eq["metrics"]["Vp_m3"]
                if path.suffix == ".h5":
                    assert eq["warnings"] and result["input.B0"] == REGISTRY[cfg].presets[preset]["B0"]
            assert math.isfinite(result["Pfus"]) and result["shape"]
            print(path.name, "embedded import -> operating point OK")
    print(len(expected["points"]), "reference operating points/modes and five complete scan grids checked")


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("--reference", type=Path, default=BUNDLED)
    parser.add_argument("--oracle", action="store_true")
    parser.add_argument("--full", action="store_true")
    options = parser.parse_args()
    (oracle if options.oracle else compare)(options.reference, options.full)
