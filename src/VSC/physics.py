"""Typed node ports and numerical operations backed by the bundled VSC."""
import base64
import dataclasses
import inspect
import math
from functools import lru_cache
from typing import get_type_hints

import numpy as np

from polyfusion.configs.base import REGISTRY
from polyfusion.docs_generator import _param_row, _output_row
from polyfusion.equilibrium_import import parse_equilibrium_bytes, equilibrium_to_stellarator_params
from polyfusion.eqdsk import parse_geqdsk, equilibrium_geometry
from polyfusion.io import SHAPE_WARNING
from polyfusion.scan import scan2d, best_region_mask


def port(kind="number", unit="", quantity="", description=""):
    return dict(type=kind, unit=unit, quantity=quantity, description=description)


def clean(value):
    """Use None for nonfinite numbers and preserve VSC's validity fields."""
    if isinstance(value, np.ndarray):
        return clean(value.tolist())
    if isinstance(value, np.generic):
        return clean(value.item())
    if isinstance(value, dict):
        return {k: clean(v) for k, v in value.items()}
    if isinstance(value, (list, tuple)):
        return [clean(v) for v in value]
    if isinstance(value, float) and not math.isfinite(value):
        return None
    return value


def field_port(spec, key, output=False, kind="number"):
    row = (_output_row if output else _param_row)(key, "en")
    # Complement the manual with units assigned by VSC's plotting metadata.
    fallback = {"Te_line_geom": "keV", "Ti_line_geom": "keV", "Te0_used": "keV",
                "nbar_geom": "m⁻³", "n_Sudo": "m⁻³", "C_sec_mean": "m", "C_wall_mean": "m",
                "a_vol": "m", "A_flux": "m²", "Sp_geom": "m²", "shaf_shift": "m",
                "etabar": "m⁻¹", "PL_ISS04": "MW", "te_resid": "MW", "Pth": "MW",
                "P_LH": "MW", "tau_ITPA20": "s", "P_alpha_loss": "MW", "tau_m": "s",
                "tau_Past": "s", "tau_gd": "s", "tau_rho": "s", "phi_i": "keV",
                "phi_e": "keV", "lambda_ii": "m", "B0": "T", "B_int": "T", "ni0": "m⁻³",
                "tau_classical": "s", "tau_Bohm": "s", "Eth_e": "MJ", "B_in": "T", "B_out": "T"}
    unit = row.get("unit") or fallback.get(key, "")
    if unit in ("string", "object", "array", "0/1", "int", "-", "—"):
        unit = ""
    # Dimensionless fields still have distinct meanings (gain, elongation, ...).
    quantity = unit or key
    return port(kind, unit, quantity, row["desc"])


@lru_cache
def catalog(config):
    spec = REGISTRY[config]
    signature = inspect.signature(spec._solve)
    inputs, defaults = {}, {}
    for key in dict.fromkeys([*spec.params, *(k for p in spec.presets.values() for k in p if k in signature.parameters)]):
        if key in spec.integer_params or key == "icase":
            kind = "integer"
        elif key in ("imp_name", "tauE_scaling", "sep_model"):
            kind = "string"
        elif key in ("eq", "equilibrium", "geometry_variants", "shape"):
            kind = "object"
        elif key in ("rc", "zs"):
            kind = "vector"
        else:
            kind = "number"
        inputs[key] = field_port(spec, key, kind=kind)
        parameter = signature.parameters.get(key)
        if parameter and key not in spec.required and parameter.default not in (None, inspect.Parameter.empty):
            defaults[key] = parameter.default
    result_type = get_type_hints(spec._solve)["return"]
    outputs = {f.name: field_port(spec, f.name, True, "string" if str(f.type) in ("str", "<class 'str'>") else "number")
               for f in dataclasses.fields(result_type)}
    outputs["valid"] = port(quantity="valid")
    outputs["invalid_fields"] = port("string", quantity="invalid_fields")
    return inputs, outputs, defaults


# Paths preserve section/frame/surface nesting while exposing numerical coordinates
# as ordinary connectable arrays. The complete VSC shape is retained as well.
_COORDINATES = {
    "tokamak": {"lcfs.R": 1, "lcfs.Z": 1, "wall.R": 1, "wall.Z": 1, "axis.R": 1,
                "axis.Z": 1, "flux.R": 2, "flux.Z": 2},
    "mirror": {"z": 1, "radius": 1, "B": 1},
    "frc": {**{f"{group}.{key}": 1 for group in ("separatrix", "o_points", "x_points", "null_points")
               for key in ("z", "r")}, "wall.z": 1, "wall.r_upper": 1, "wall.r_lower": 1,
            **{f"{group}.{key}": 2 for group in ("surfaces", "open_lines") for key in ("z", "r")}},
    "dipole": {"surfaces.r": 2, "surfaces.z": 2, "profile.rho_U": 1, "profile.n": 1,
               "profile.T": 1, "profile.L": 1},
    "stellarator": {"axis.R": 1, "axis.Z": 1, **{f"{group}.{curve}{key}": rank
                    for group in ("sections", "frames")
                    for curve, rank in (("", 2), ("wall.", 2), ("surfaces.", 3))
                    for key in ("R", "Z")}},
}


_SHAPE_SCALARS = {
    "tokamak": ("geom_model", "shaf_shift"), "mirror": ("Vp", "Sp", "Sw"),
    "frc": ("m_shape", "f_shape_calc", "p_shape"), "dipole": ("profile.U_ratio",),
    "stellarator": ("a", "a_disp", "g", "frame_range.frac_min", "frame_range.frac_max", "frame_range.n_frames"),
}

_SURFACE_FIELDS = {
    "frc": {"surfaces.psi": ("vector", "")},
    "dipole": {"surfaces.L": ("vector", "m")},
    "stellarator": {f"{group}.{field}": (kind, "")
                    for group in ("sections", "frames")
                    for field, kind in (("elong", "vector"), ("frac", "vector"),
                                        ("surfaces.rho", "matrix"), ("surfaces.surface_scale", "matrix"))},
}


def shape_ports(config):
    ports = {"shape": port("object", quantity="computed geometry")}
    for path, rank in _COORDINATES[config].items():
        unit = ("T" if path == "B" else "" if path in ("profile.rho_U", "profile.n", "profile.T") else "m")
        ports["shape." + path] = port({1: "vector", 2: "matrix", 3: "tensor3"}[rank], unit, unit or path)
    for key in _SHAPE_SCALARS[config]:
        unit = {"a": "m", "a_disp": "m", "g": "m", "shaf_shift": "m", "Vp": "m³", "Sp": "m²", "Sw": "m²"}.get(key, "")
        ports["shape." + key] = port("number", unit, unit or key)
    for path, (kind, unit) in _SURFACE_FIELDS.get(config, {}).items():
        ports["shape." + path] = port(kind, unit, unit or path)
    return ports


def project_path(value, keys):
    if not keys:
        return value
    if isinstance(value, list):
        return [project_path(x, keys) for x in value]
    return project_path(value[keys[0]], keys[1:])


def shape_values(config, shape):
    result = {"shape": shape}
    for path in (*_COORDINATES[config], *_SHAPE_SCALARS[config], *_SURFACE_FIELDS.get(config, {})):
        try:
            result["shape." + path] = project_path(shape, path.split("."))
        except KeyError:
            continue
    return result


def legacy_tokamak(params):
    # The reference web client constructs double ellipses when VSC's model 0
    # returns an empty shape. Return those same sampled coordinates as arrays.
    R0, delta, kappa = (params[k] for k in ("R0", "delta", "kappa"))
    a = R0 / params["A"]
    left = np.arange(0.5 * np.pi, 1.502 * np.pi, 0.01)
    right = np.arange(1.5 * np.pi, 2.502 * np.pi, 0.01)
    def contour(radius):
        R = R0 - delta * radius + radius * np.r_[(1-delta)*np.cos(left), (1+delta)*np.cos(right)]
        Z = radius * kappa * np.sin(np.r_[left, right])
        return {"R": R, "Z": Z}
    return {"lcfs": contour(a), "wall": contour(a + max(0, params.get("g", 0))),
            "axis": {"R": [R0], "Z": [0]}, "flux": [contour(a * i / 5) for i in range(1, 5)],
            "geom_model": 0, "shaf_shift": 0.0}


def profiles(config, params, outputs, shape):
    if config == "dipole":
        data = shape["profile"]
        return {"rho": data["rho_U"], "density_profile": data["n"], "temperature_profile": data["T"]}
    rho = np.linspace(0, 1, 101)
    if config == "frc":
        density = np.cosh(outputs["K_rr"] * (2 * rho**2 - 1))**-2
        temperature = np.ones_like(rho)
    else:
        density = (1 - rho**2)**params.get("Sn", 0.5)
        temperature = (1 - rho**2)**params.get("ST", 1.0)
    return {"rho": rho, "density_profile": density, "temperature_profile": temperature}


def scan_controls(spec):
    defaults = dict(spec.scan_defaults, nx=21, ny=21)
    ports = {key: port("string" if key in ("xkey", "ykey") else
                       "integer" if key in ("nx", "ny") else "number", quantity=key)
             for key in defaults}
    return ports, defaults


@lru_cache
def schema(kind, config):
    if not config:
        return {}, {}
    spec = REGISTRY[config]
    params, fields, _ = catalog(config)
    base = params
    grids = {k: dict(p, type="matrix") for k, p in fields.items() if p["type"] == "number"}
    grid = port("object", quantity=config + " grid")
    criteria = {key: port("object", quantity="thresholds " + key) for key in ("ge", "le")}
    scan_out = {"grid": grid, "x": port("vector"), "y": port("vector"),
                "xkey": port("string", quantity="xkey"), "ykey": port("string", quantity="ykey"),
                "x_value": port(quantity="scan x operating point"), "y_value": port(quantity="scan y operating point"),
                **grids, "xx": port("matrix"), "yy": port("matrix"),
                "scan_errors": port("object"), "n_invalid": port("integer")}
    # Geometry is also available as a single structured value for downstream consumers.
    if kind == "group":
        return {}, {}
    if kind == "parameters":
        return {}, base
    balance_out = {**fields, **{"input." + key: desc for key, desc in params.items()}}
    geometry_out = {**shape_ports(config), "shape_warning": port("object")}
    profile_out = {k: port("vector", quantity=k) for k in ("rho", "density_profile", "temperature_profile")}
    if kind == "plot_popcon":
        return {**{k: scan_out[k] for k in ("grid", "x", "y", "xkey", "ykey", "x_value", "y_value")},
                "mask": port("bool_matrix")}, {}
    if kind == "plot_geometry":
        return {"shape": port("object", quantity="computed geometry")}, {}
    if kind == "plot_profile":
        return {k: profile_out[k] for k in ("rho", "density_profile", "temperature_profile")}, {}
    if kind == "point":
        return base, {**balance_out, **geometry_out, **profile_out}
    if kind == "balance":
        return base, balance_out
    if kind == "geometry":
        return base, geometry_out
    if kind == "profile":
        profile_in = dict(base)
        if config == "dipole":
            profile_in["surface_geometry"] = geometry_out["shape"]
        if config == "frc":
            profile_in["K_rr"] = fields["K_rr"]
        return profile_in, profile_out
    if kind == "scan":
        return {**base, **scan_controls(spec)[0]}, scan_out
    if kind == "window":
        return {"grid": grid, **grids, **criteria}, {"mask": port("bool_matrix")}
    if kind == "popcon":
        return {**base, **scan_controls(spec)[0], **criteria}, {**scan_out, "mask": port("bool_matrix")}
    if kind == "import" and config in ("tokamak", "stellarator"):
        outputs = ["geom_model", "eq", "R0", "A", "kappa", "delta", "BT0", "Ip", "cyclotron_B_nonuniform"]
        inputs = {"file": port("file", quantity="equilibrium file")}
        if config == "stellarator":
            outputs = ["R0", "a", "N_fp", "shape", "iota", "Vp_override", "Sw_override", "equilibrium", "B0"]
            inputs["B0"] = params["B0"]
        return inputs, {key: params[key] for key in outputs}
    raise ValueError(f"Unsupported node: {config}/{kind}")


def defaults(node):
    kind, config, preset = node["kind"], node["config"], node["preset"]
    if not config:
        return {}
    spec = REGISTRY[config]
    inputs = {}
    if kind in ("parameters", "point", "balance", "geometry", "profile", "scan", "popcon"):
        inputs.update(catalog(config)[2])
        if preset:
            inputs.update({k: v for k, v in spec.presets[preset].items() if k in catalog(config)[0] and v is not None})
    if kind in ("scan", "popcon"):
        inputs.update(scan_controls(spec)[1])
    if kind in ("window", "popcon"):
        inputs.update({k: spec.best_window.get(k, {}) for k in ("ge", "le")})
    if kind == "import" and config == "stellarator" and preset:
        inputs["B0"] = spec.presets[preset]["B0"]
    return inputs


def read_equilibrium(config, inputs):
    source = inputs["file"]
    content = base64.b64decode(source["base64"], validate=True)
    if config == "tokamak":
        eq = equilibrium_geometry(parse_geqdsk(content.decode()))
        params = {"geom_model": 2, "eq": eq, "R0": eq["R0"], "A": eq["R0"] / eq["a"],
                  "kappa": eq["kappa"], "delta": eq["delta"]}
        for key, field in (("BT0", "bt0"), ("Ip", "ip")):
            if eq[field] > 0:
                params[key] = eq[field]
        if (eq.get("cyclotron_B25") or 0) > 0:
            params["cyclotron_B_nonuniform"] = 1
    else:
        imported = parse_equilibrium_bytes(content, source["name"])
        if imported.get("B0_T") is None and inputs.get("B0") is None:
            raise ValueError("Missing input: B0 (the equilibrium has no reference field)")
        params = equilibrium_to_stellarator_params(imported, inputs.get("B0"))
        params.pop("_geom_mode")
    return params


def geometry(config, params, outputs=None):
    spec = REGISTRY[config]
    if config == "tokamak" and params.get("geom_model", 0) == 0:
        return legacy_tokamak(params)
    if spec.shape_fn:
        return spec.shape_fn(params)
    # The mirror solver uses the same sin² geometry for the VSC registry path.
    from polyfusion.geometry import get_geometry
    result = outputs or spec.solve(params)
    geom = get_geometry("sin2_simple")(a_c=params["a_c"], L_c=params["L_c"],
        B_vac=params["B_vac"], R_mirror=params["R_mirror"], beta=result["beta"],
        f_throat=params.get("f_throat", 0.1), g=params.get("g", 0))
    length = params["L_c"] * (0.5 + params.get("f_throat", 0.1))
    z = np.linspace(-length, length, 121)
    return {"z": z, "B": [geom.B(v) for v in z], "radius": [geom.a(v) for v in z],
            "Vp": geom.volume(), "Sp": geom.surface(), "Sw": geom.wall_surface()}


def calculate(kind, config, inputs):
    spec = REGISTRY[config]
    if kind == "import":
        return clean(read_equilibrium(config, inputs))
    if kind == "window":
        data = dict(inputs.get("grid", {}))
        for key in catalog(config)[1]:
            if key in inputs:
                data[key] = inputs[key]
        matrices = {k: np.asarray(v, dtype=float) for k, v in data.items()
                    if isinstance(v, list) and v and isinstance(v[0], list)}
        if not matrices:
            raise ValueError("Missing input: grid or a field matrix")
        shape = next(iter(matrices.values())).shape
        if len(shape) != 2 or any(v.shape != shape for v in matrices.values()):
            raise ValueError("Window matrices must have matching dimensions")
        matrices.setdefault("xx", np.zeros(shape))
        for key in set(inputs["ge"]) | set(inputs["le"]):
            if key not in matrices:
                raise ValueError(f"Missing threshold field: {key}")
        return {"mask": best_region_mask(matrices, inputs["ge"], inputs["le"]).tolist()}
    params = {k: inputs[k] for k in catalog(config)[0] if k in inputs and inputs[k] is not None}
    if kind == "scan":
        xkey, ykey = inputs["xkey"], inputs["ykey"]
        if xkey == ykey:
            raise ValueError("Choose two distinct scan axes")
        if min(inputs["nx"], inputs["ny"]) < 1:
            raise ValueError("nx and ny must be positive")
        x = np.linspace(inputs["xmin"], inputs["xmax"], inputs["nx"])
        y = np.linspace(inputs["ymin"], inputs["ymax"], inputs["ny"])
        result = scan2d(spec, params, xkey, ykey, x, y)
        # Match the VSC web contract: matrix[row y][column x].
        grids = {k: clean(v.T) for k, v in result.items() if isinstance(v, np.ndarray)}
        axes = {"xkey": xkey, "ykey": ykey,
                **{axis: params[key] for axis, key in (("x_value", xkey), ("y_value", ykey)) if key in params}}
        return {**grids, "x": x.tolist(), "y": y.tolist(), "grid": {**grids, **axes}, **axes,
                "scan_errors": result["scan_errors"], "n_invalid": int(np.sum(result["valid"] < 0.5))}
    errors = spec.validate(params)
    if errors:
        raise ValueError("; ".join(errors))
    if kind == "geometry":
        try:
            return clean(shape_values(config, geometry(config, params)))
        except Exception:
            # The reference single-point contract retains a valid power balance
            # when its optional shape reconstruction encounters a domain error.
            return {"shape_warning": dict(SHAPE_WARNING)}
    if kind == "profile":
        shape = inputs.get("surface_geometry")
        if config == "dipole" and shape is None:
            shape = geometry(config, params)
        fields = {}
        if config == "frc":
            fields = {"K_rr": inputs["K_rr"]} if "K_rr" in inputs else spec.solve(params)
        return clean(profiles(config, params, fields, shape))
    if kind == "balance":
        return clean({**spec.solve(params), **{"input." + key: value for key, value in params.items()}})
    raise ValueError(f"Unknown atomic calculation: {kind}")
