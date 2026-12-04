"""VSC-native assistant agent: narrow tool loop over configuration metadata and solver runs."""

from __future__ import annotations

import json
import math
import os
import re
import urllib.error
import urllib.parse
import urllib.request
from dataclasses import dataclass
from pathlib import Path
from typing import Any, Callable

from polyfusion.configs.base import REGISTRY
from polyfusion.io import list_configs, run_case

DEFAULT_BASE_URL = "https://api.codexzh.com/v1"
DEFAULT_MODEL = "gpt-5.5"
MAX_REQUEST_BYTES = 32_768
MAX_MESSAGES = 20
MAX_MESSAGE_CHARS = 4_000
MAX_TOOL_ITERATIONS = 12
MAX_OUTPUT_BYTES = 24_000
UPSTREAM_TIMEOUT = 30
UPSTREAM_RETRY_ATTEMPTS = 3
ALLOWED_TOOLS = {
    "list_configurations",
    "describe_metadata",
    "search_vsc_knowledge",
    "run_case",
}
KNOWLEDGE_DIR = Path(__file__).with_name("knowledge_base").resolve()
MAX_KNOWLEDGE_QUERY_CHARS = 240
MAX_KNOWLEDGE_RESULTS = 4
MAX_KNOWLEDGE_EXCERPT_CHARS = 700
CONFIG_DIAGNOSTIC_FIELDS = {
    "tokamak": ("Pwall", "q95", "q", "betaN", "betaT", "nbar_o_nGw", "H98", "HST", "ignited"),
    "mirror": ("Pwall", "beta", "Ptrans", "P_end_flux", "P_coll_flux", "tau_E", "ntau", "Past_domain", "R_mc", "ignited"),
    "frc": ("Pwall", "beta", "x_s", "s_param", "s_over_E", "flux_p", "tau_E", "ntau", "tauN_o_taueta", "ignited"),
    "dipole": ("Pwall", "beta_in", "beta_out", "U_ratio", "p_slope", "ntau", "Ptrans", "ignited"),
    "stellarator": ("Pwall", "betaT", "beta_o_limit", "nbar_o_Sudo", "H_ISS04", "tau_ISS04", "iota", "ignited"),
}
SUMMARY_FIELDS = {
    "tokamak": (
        "valid", "ignited", "Pfus", "Qfus", "Qfus_raw", "Pheat", "Pwall",
        "Pbrem", "Pcycl", "P_line", "Ptrans", "H98", "betaN", "betaT",
        "nbar_o_nGw", "q", "q95", "tauE_used", "Vp", "Sw",
    ),
    "mirror": (
        "valid", "ignited", "Pfus", "Qfus", "Qfus_raw", "Pheat", "Pwall",
        "P_end_flux", "P_coll_flux", "Pbrem", "Pcycl", "Ptrans", "tau_E",
        "ntau", "beta", "Past_domain", "R_mc", "A_throat", "Zeff",
    ),
    "frc": (
        "valid", "ignited", "Pfus", "Qfus", "Qfus_raw", "Pheat", "Pwall",
        "Pbrem", "Pcycl", "Ptrans", "tau_E", "ntau", "beta", "x_s",
        "s_param", "s_over_E", "flux_p", "tau_eta", "tauN_o_taueta",
    ),
    "dipole": (
        "valid", "ignited", "Pfus", "Qfus", "Qfus_raw", "Pheat", "Pwall",
        "Pbrem", "Pcycl", "Ptrans", "tau_E", "ntau", "beta_in", "beta_out",
        "U_ratio", "L_in", "Vp", "Sw",
    ),
    "stellarator": (
        "valid", "ignited", "Pfus", "Qfus", "Qfus_raw", "Pheat", "Pwall",
        "Pbrem", "Pcycl", "P_line", "Ptrans", "H_ISS04", "tau_ISS04",
        "betaT", "beta_o_limit", "nbar_o_Sudo", "iota", "Vp", "Sw",
    ),
}


class AgentError(Exception):
    """User-readable agent failure with an HTTP-ish status code."""

    def __init__(self, code: str, message: str, status: int = 400):
        super().__init__(message)
        self.code = code
        self.message = message
        self.status = status

    def to_dict(self) -> dict[str, str]:
        return {"error": self.code, "message": self.message}


@dataclass
class ProviderConfig:
    api_key: str
    base_url: str = DEFAULT_BASE_URL
    model: str = DEFAULT_MODEL
    timeout: int = UPSTREAM_TIMEOUT


_RUNTIME_PROVIDER_CONFIG: ProviderConfig | None = None


@dataclass
class ToolCall:
    id: str
    name: str
    arguments: dict[str, Any]


Provider = Callable[[list[dict[str, Any]], ProviderConfig], dict[str, Any]]


SYSTEM_PROMPT = """You are the domain agent embedded in VSC (VeloAlpha System Code), a multi-configuration 0-D fusion screening workstation.

Interpretation and terminology:
- Parse each request into hard constraints, objectives, preferences, and missing information. Preserve stated units and distinguish a limit (for example B <= 3 T) from a chosen operating value.
- Qfus versus q/q95: Q or Qfus means fusion gain Pfus/Pheat. Lower-case q is the cylindrical tokamak safety factor; q95 is the shaped edge safety factor. If wording such as 'q > 3' could change the design objective, explain the two meanings and ask one concise question before running. Do not silently choose.
- 'compact' is an optimization preference to reduce characteristic size or volume while retaining feasibility; it is not a numeric size constraint. State the size metric you use and ask for a hard envelope only when it is decision-critical.
- Always map magnetic-field caps to the correct parameter per configuration: tokamak BT0, stellarator B0, FRC B_e, dipole B_ring, and mirror B_vac in the central cell with B_throat = B_vac * R_mirror. Never substitute an invented parameter.

VSC design workflow:
1. Identify or clarify the confinement configuration and reaction. For noncritical omissions, use the nearest documented preset as a labelled baseline assumption.
2. Use search_vsc_knowledge and inspect configuration metadata before selecting parameters, formulas, red lines, or a starting scheme; do not invent parameter names.
3. For a requested design, run baseline and candidate cases. This is bounded engineering exploration, not a formal optimizer. Never claim exhaustive search or formal optimization.
4. Reject valid=0 cases. Compare fusion gain together with configuration-specific limits, confinement assumptions, radiation, wall loading, and geometry; high Q alone is not feasibility.
5. If no tested case meets all stated constraints, say so and identify the binding constraints instead of fabricating a solution.
6. Present a report-style answer: interpreted requirement; assumptions; tested inputs; key outputs; red-line checks; recommended candidate; sensitivity/next steps; VSC limitations. Clearly distinguish calculated results from engineering judgement.
7. UI synchronization: for one simple, explicit parameter edit or one requested operating point, call run_case with apply_to_ui=true so the validated inputs appear in the main VSC workspace. For a design request, explore without UI synchronization, then select exactly one recommended valid candidate and run it last with apply_to_ui=true and show_popcon=true. The final answer must name that recommendation and briefly interpret its POPCON screening result and limitations. Never make a sequence of exploratory cases flicker through the user's workspace.

Scientific and security boundaries:
- VSC is a 0-D screening, concept-screening, and trend-comparison model. It does not establish coil, blanket, material, stability-control, thermal-hydraulic, licensing, or net-electric feasibility.
- Configuration maturity and confinement closures differ. State material assumptions such as prescribed tauE or H-factor.
- Use only the provided VSC tools. Never claim shell, arbitrary file, SQL, arbitrary URL, or generic code execution. Never request or reveal credentials.
- reply in the user's language; use the language used by the user's latest message unless explicitly asked otherwise.
"""

FINAL_SYNTHESIS_PROMPT = """Tool budget reached. Do not call tools. Synthesize the final VSC answer from the evidence already collected, state assumptions and limitations, and clearly identify any missing information."""

WORKSPACE_SYNC_DISABLED_PROMPT = """The user has disabled workspace synchronization for this request. Do not set apply_to_ui=true on run_case calls; report evaluated cases in the answer only."""


def _emit_agent_event(
    callback: Callable[[dict[str, Any]], None] | None,
    event_type: str,
    phase: str,
    message: str,
) -> None:
    if callback is not None:
        callback({"type": event_type, "phase": phase, "message": message})


def _emit_workspace_update(
    callback: Callable[[dict[str, Any]], None] | None,
    update: dict[str, Any],
) -> None:
    if callback is not None:
        callback({"type": "workspace_update", "update": update})


def _is_design_request(messages: list[dict[str, str]]) -> bool:
    latest = messages[-1]["content"].lower() if messages else ""
    return any(
        term in latest
        for term in ("design", "recommend", "optimiz", "方案", "设计", "推荐", "优化")
    )


def _tool_progress_message(name: str, *, finished: bool) -> tuple[str, str]:
    labels = {
        "list_configurations": ("metadata", "Reviewing VSC configuration options."),
        "describe_metadata": ("metadata", "Reading VSC parameter definitions."),
        "search_vsc_knowledge": ("knowledge", "Searching VSC engineering knowledge."),
        "run_case": ("simulation", "Running a candidate VSC operating point."),
    }
    phase, message = labels[name]
    return phase, ("Completed: " + message) if finished else message


def chat(
    request: dict[str, Any],
    provider: Provider | None = None,
    on_event: Callable[[dict[str, Any]], None] | None = None,
) -> dict[str, Any]:
    """Run the bounded VSC assistant loop and return a compact chat response."""
    messages = _validate_request(request)
    sync_workspace = request.get("sync_workspace", True)
    if not isinstance(sync_workspace, bool):
        raise AgentError("bad_request", "sync_workspace must be boolean.")
    cfg = _provider_config()
    call_provider = provider or _call_openai_compatible
    upstream_messages: list[dict[str, Any]] = [
        {"role": "system", "content": SYSTEM_PROMPT},
        *(
            [{"role": "system", "content": WORKSPACE_SYNC_DISABLED_PROMPT}]
            if not sync_workspace
            else []
        ),
        *_history_for_provider(messages),
    ]
    transcript: list[dict[str, Any]] = []
    is_design_request = _is_design_request(messages)
    last_valid_update: dict[str, Any] | None = None
    emitted_workspace_update = False
    _emit_agent_event(on_event, "progress", "analysis", "Analyzing VSC design request.")

    for _ in range(MAX_TOOL_ITERATIONS):
        raw = call_provider(upstream_messages, cfg)
        assistant = _parse_assistant_message(raw)
        content = assistant.get("content") or ""
        tool_calls = _extract_tool_calls(assistant)
        if content:
            transcript.append({"type": "assistant_draft", "content": _cap_text(content, 2_000)})
        if not tool_calls:
            if sync_workspace and is_design_request and not emitted_workspace_update and last_valid_update:
                _emit_workspace_update(on_event, last_valid_update)
            response = {
                "reply": _cap_text(content or "I could not produce a response.", MAX_OUTPUT_BYTES),
                "messages_used": len(messages),
                "transcript": transcript[-8:],
            }
            _emit_agent_event(on_event, "final", "complete", "Final response ready.")
            return response
        upstream_messages.append(_assistant_message_for_tools(assistant, tool_calls))
        for call in tool_calls:
            phase, message = _tool_progress_message(call.name, finished=False)
            _emit_agent_event(on_event, "progress", phase, message)
            try:
                result = execute_tool(
                    call.name, call.arguments, sync_workspace=sync_workspace
                )
            except AgentError as exc:
                # Feed validation failures back as a tool result so the model
                # can correct its own arguments instead of failing the request.
                result = {"error": exc.code, "message": exc.message}
            if (
                call.name == "run_case"
                and not result.get("errors")
                and result.get("valid", 1.0) != 0.0
            ):
                last_valid_update = {
                    "config": result.get("config"),
                    "preset": result.get("preset"),
                    "inputs": result.get("inputs") or {},
                    "view": "popcon",
                }
            if result.get("ui_update"):
                _emit_workspace_update(on_event, result["ui_update"])
                emitted_workspace_update = True
            phase, message = _tool_progress_message(call.name, finished=True)
            _emit_agent_event(on_event, "progress", phase, message)
            transcript.append(
                {
                    "type": "tool_result",
                    "tool": call.name,
                    "input": _safe_tool_input(call.name, call.arguments),
                    "result": _compact_tool_result(result),
                }
            )
            upstream_messages.append(
                {
                    "role": "tool",
                    "tool_call_id": call.id,
                    "content": _cap_json(result, MAX_OUTPUT_BYTES),
                }
            )
    _emit_agent_event(on_event, "progress", "synthesis", "Summarizing collected VSC evidence.")
    upstream_messages.append({"role": "system", "content": FINAL_SYNTHESIS_PROMPT})
    raw = (
        _call_openai_compatible(upstream_messages, cfg, allow_tools=False)
        if provider is None
        else call_provider(upstream_messages, cfg)
    )
    assistant = _parse_assistant_message(raw)
    content = assistant.get("content") or ""
    if sync_workspace and is_design_request and not emitted_workspace_update and last_valid_update:
        _emit_workspace_update(on_event, last_valid_update)
    response = {
        "reply": _cap_text(content or "I could not produce a final response.", MAX_OUTPUT_BYTES),
        "messages_used": len(messages),
        "transcript": transcript[-8:],
    }
    _emit_agent_event(on_event, "final", "complete", "Final response ready.")
    return response


def execute_tool(
    name: str,
    arguments: dict[str, Any] | None,
    *,
    sync_workspace: bool = True,
) -> dict[str, Any]:
    """Execute one allowlisted VSC-domain tool after server-side validation."""
    if name not in ALLOWED_TOOLS:
        raise AgentError("tool_not_allowed", f"Tool is not allowed: {name}", 400)
    args = arguments or {}
    if not isinstance(args, dict):
        raise AgentError("invalid_tool_arguments", "Tool arguments must be an object.", 400)
    if name == "list_configurations":
        return {"configs": list_configs()}
    if name == "describe_metadata":
        config = _validate_config(args.get("config")) if args.get("config") else None
        meta = list_configs()
        return {"configs": {config: meta[config]} if config else meta}
    if name == "search_vsc_knowledge":
        if set(args) - {"query", "limit"}:
            raise AgentError("invalid_tool_arguments", "Knowledge search accepts only query and limit.")
        limit = _validate_knowledge_limit(args.get("limit", 3))
        result = search_vsc_knowledge(args.get("query"), limit=limit)
        return {"version": _knowledge_version(), **result}
    if name == "run_case":
        config = _validate_config(args.get("config", "tokamak"))
        preset = _validate_preset(config, args.get("preset"))
        apply_to_ui = args.get("apply_to_ui", False)
        if not isinstance(apply_to_ui, bool):
            raise AgentError("invalid_tool_arguments", "apply_to_ui must be boolean.")
        show_popcon = args.get("show_popcon", False)
        if not isinstance(show_popcon, bool):
            raise AgentError("invalid_tool_arguments", "show_popcon must be boolean.")
        overrides = _validate_overrides(config, args.get("overrides") or {}, preset=preset)
        result = run_case(overrides, preset=preset, config=config)
        if result.get("errors"):
            return {
                "config": result.get("config"),
                "preset": preset,
                "inputs": result.get("inputs") or {},
                "errors": result.get("errors") or [],
                "summary": {},
            }
        outputs = result.get("outputs") or {}
        response = {
            "config": result.get("config"),
            "preset": preset,
            "inputs": result.get("inputs") or {},
            "valid": outputs.get("valid", 1.0),
            "summary": {
                k: outputs.get(k)
                for k in SUMMARY_FIELDS[config]
                if k in outputs
            },
            "diagnostics": _diagnostics(config, outputs),
            "feasibility": _feasibility_diagnostics(config, outputs),
            "warnings": _warnings(outputs, result),
        }
        if apply_to_ui and sync_workspace and outputs.get("valid") != 0.0:
            response["ui_update"] = {
                "config": config,
                "preset": preset,
                "inputs": result.get("inputs") or {},
                "view": "popcon" if show_popcon else None,
            }
        return response
    raise AssertionError(name)

def _provider_config() -> ProviderConfig:
    """Load the immutable deployment provider configuration.

    Provider credentials and endpoint selection are deployment concerns.  They
    must never be mutable through a browser request or a remote API call.
    Tests and trusted in-process callers can still inject a ``provider`` into
    :func:`chat` without changing this process-wide configuration.
    """
    api_key = os.environ.get("VSC_AGENT_API_KEY", "").strip()
    if not api_key:
        raise AgentError(
            "missing_api_key",
            "VSC assistant is not configured. Set VSC_AGENT_API_KEY on the server.",
            503,
        )
    return ProviderConfig(
        api_key=api_key,
        base_url=os.environ.get("VSC_AGENT_BASE_URL", DEFAULT_BASE_URL).rstrip("/"),
        model=os.environ.get("VSC_AGENT_MODEL", DEFAULT_MODEL),
    )


def configure_provider(request: dict[str, Any]) -> dict[str, Any]:
    """Reject legacy request-driven provider mutation.

    The old Web UI endpoint accepted a key, model, and arbitrary provider URL,
    then stored them in process-global state.  Keeping the symbol makes old
    callers fail closed with a stable migration error rather than silently
    reintroducing that unsafe behavior.
    """
    raise AgentError(
        "provider_config_immutable",
        "Provider configuration is deployment-managed and cannot be changed at runtime.",
        410,
    )


def provider_status() -> dict[str, Any]:
    """Return non-sensitive deployment metadata without exposing the endpoint."""
    api_key = os.environ.get("VSC_AGENT_API_KEY", "").strip()
    model = os.environ.get("VSC_AGENT_MODEL", DEFAULT_MODEL).strip() or DEFAULT_MODEL
    return {"configured": bool(api_key), "model": model}


def _validate_provider_url(value: Any) -> str:
    if not isinstance(value, str) or not value.strip() or len(value) > 2_048:
        raise AgentError("invalid_provider_url", "API URL is required and must be at most 2048 characters.")
    raw = value.strip().rstrip("/")
    parsed = urllib.parse.urlsplit(raw)
    if parsed.scheme not in {"http", "https"} or not parsed.netloc:
        raise AgentError("invalid_provider_url", "API URL must be a complete http or https URL.")
    if parsed.query or parsed.fragment:
        raise AgentError("invalid_provider_url", "API URL must not include a query string or fragment.")
    return raw


def _validate_provider_key(value: Any) -> str:
    if not isinstance(value, str) or not value.strip() or len(value) > 4_096:
        raise AgentError("invalid_provider_key", "API key is required and must be at most 4096 characters.")
    return value.strip()


def _validate_provider_model(value: Any) -> str:
    if value in (None, ""):
        return DEFAULT_MODEL
    if not isinstance(value, str) or not value.strip() or len(value.strip()) > 200:
        raise AgentError("invalid_provider_model", "Model must be a non-empty string up to 200 characters.")
    return value.strip()


def _validate_request(request: dict[str, Any]) -> list[dict[str, str]]:
    if not isinstance(request, dict):
        raise AgentError("bad_request", "Request body must be a JSON object.")
    messages = request.get("messages")
    if not isinstance(messages, list) or not messages:
        raise AgentError("bad_request", "messages must be a non-empty list.")
    if len(messages) > MAX_MESSAGES:
        raise AgentError("bad_request", f"messages is limited to {MAX_MESSAGES} items.")
    out: list[dict[str, str]] = []
    for item in messages:
        if not isinstance(item, dict):
            raise AgentError("bad_request", "Each message must be an object.")
        role = item.get("role")
        content = item.get("content")
        if role not in ("user", "assistant") or not isinstance(content, str):
            raise AgentError("bad_request", "Each message needs role user/assistant and string content.")
        text = content.strip()
        if not text:
            continue
        out.append({"role": role, "content": _cap_text(text, MAX_MESSAGE_CHARS)})
    if not out or out[-1]["role"] != "user":
        raise AgentError("bad_request", "The last non-empty message must be from the user.")
    return out[-MAX_MESSAGES:]


def _history_for_provider(messages: list[dict[str, str]]) -> list[dict[str, Any]]:
    return [{"role": m["role"], "content": m["content"]} for m in messages]


def _call_openai_compatible(
    messages: list[dict[str, Any]], cfg: ProviderConfig, *, allow_tools: bool = True
) -> dict[str, Any]:
    payload = {
        "model": cfg.model,
        "messages": messages,
        "temperature": 0.2,
    }
    if allow_tools:
        payload["tools"] = _tool_schema()
        payload["tool_choice"] = "auto"
    else:
        payload["tool_choice"] = "none"
    data = json.dumps(payload).encode("utf-8")
    req = urllib.request.Request(
        f"{cfg.base_url}/chat/completions",
        data=data,
        method="POST",
        headers={"Content-Type": "application/json", "Authorization": f"Bearer {cfg.api_key}"},
    )
    for attempt in range(UPSTREAM_RETRY_ATTEMPTS):
        try:
            with urllib.request.urlopen(req, timeout=cfg.timeout) as resp:
                raw = resp.read(MAX_OUTPUT_BYTES + 1)
            break
        except urllib.error.HTTPError as exc:
            raise AgentError("provider_error", f"Provider returned HTTP {exc.code}.", 502) from exc
        except OSError as exc:
            if attempt + 1 == UPSTREAM_RETRY_ATTEMPTS:
                raise AgentError("provider_error", f"Provider request failed: {exc}", 502) from exc
    if len(raw) > MAX_OUTPUT_BYTES:
        raise AgentError("provider_error", "Provider response exceeded output limit.", 502)
    try:
        return json.loads(raw.decode("utf-8"))
    except (UnicodeDecodeError, json.JSONDecodeError) as exc:
        raise AgentError("malformed_provider_output", "Provider returned malformed JSON.", 502) from exc


def _parse_assistant_message(raw: dict[str, Any]) -> dict[str, Any]:
    try:
        message = raw["choices"][0]["message"]
    except (KeyError, IndexError, TypeError) as exc:
        raise AgentError("malformed_provider_output", "Provider response missing choices[0].message.", 502) from exc
    if not isinstance(message, dict):
        raise AgentError("malformed_provider_output", "Provider message is not an object.", 502)
    return message


def _extract_tool_calls(message: dict[str, Any]) -> list[ToolCall]:
    calls = message.get("tool_calls") or []
    if not calls:
        return []
    if not isinstance(calls, list) or len(calls) > 4:
        raise AgentError("malformed_provider_output", "Provider returned invalid tool_calls.", 502)
    out: list[ToolCall] = []
    for i, call in enumerate(calls):
        fn = (call or {}).get("function") or {}
        name = fn.get("name")
        raw_args = fn.get("arguments") or "{}"
        try:
            args = json.loads(raw_args) if isinstance(raw_args, str) else raw_args
        except json.JSONDecodeError as exc:
            raise AgentError("malformed_provider_output", "Provider tool arguments are malformed JSON.", 502) from exc
        out.append(ToolCall(str(call.get("id") or f"tool-{i}"), name, args))
    return out


def _assistant_message_for_tools(message: dict[str, Any], calls: list[ToolCall]) -> dict[str, Any]:
    return {
        "role": "assistant",
        "content": message.get("content") or "",
        "tool_calls": [
            {"id": c.id, "type": "function", "function": {"name": c.name, "arguments": json.dumps(c.arguments)}}
            for c in calls
        ],
    }


def _tool_schema() -> list[dict[str, Any]]:
    return [
        {"type": "function", "function": {"name": "list_configurations", "description": "List VSC configurations, presets, scan defaults, and fields.", "parameters": {"type": "object", "properties": {}, "additionalProperties": False}}},
        {"type": "function", "function": {"name": "describe_metadata", "description": "Describe VSC metadata for all configurations or one configuration.", "parameters": {"type": "object", "properties": {"config": {"type": "string"}}, "additionalProperties": False}}},
        {"type": "function", "function": {"name": "search_vsc_knowledge", "description": "Search the bundled, read-only VSC fusion glossary, parameter mappings, feasibility guidance, and starting design schemes. Use this before interpreting specialist or ambiguous design language.", "parameters": {"type": "object", "properties": {"query": {"type": "string", "maxLength": MAX_KNOWLEDGE_QUERY_CHARS}, "limit": {"type": "integer", "minimum": 1, "maximum": MAX_KNOWLEDGE_RESULTS}}, "required": ["query"], "additionalProperties": False}}},
        {"type": "function", "function": {"name": "run_case", "description": "Run a validated VSC case. preset is a top-level field, never inside overrides; overrides must list only tunable input parameters. Keep apply_to_ui false for exploration. For the final recommended design, set apply_to_ui=true and show_popcon=true.", "parameters": {"type": "object", "properties": {"config": {"type": "string"}, "preset": {"type": "string"}, "overrides": {"type": "object"}, "apply_to_ui": {"type": "boolean"}, "show_popcon": {"type": "boolean"}}, "required": ["config"], "additionalProperties": False}}},
    ]


def search_vsc_knowledge(query: Any, *, limit: int = 3) -> dict[str, Any]:
    """Search fixed bundled Markdown documents; callers cannot supply paths."""
    if not isinstance(query, str):
        raise AgentError("invalid_knowledge_query", "Knowledge query must be text.")
    query = " ".join(query.strip().split())
    if not query or len(query) > MAX_KNOWLEDGE_QUERY_CHARS:
        raise AgentError(
            "invalid_knowledge_query",
            f"Knowledge query is limited to 1-{MAX_KNOWLEDGE_QUERY_CHARS} characters.",
        )
    if not KNOWLEDGE_DIR.is_dir():
        raise AgentError("knowledge_unavailable", "Bundled VSC knowledge is unavailable.", 503)

    terms = _knowledge_terms(query)
    ranked: list[tuple[int, str, str]] = []
    for path in sorted(KNOWLEDGE_DIR.glob("*.md")):
        resolved = path.resolve()
        if resolved.parent != KNOWLEDGE_DIR:
            continue
        text = path.read_text(encoding="utf-8")
        for section in re.split(r"\n(?=#{1,3}\s)", text):
            body = section.strip()
            if not body:
                continue
            lower = body.lower()
            score = 8 if query.lower() in lower else 0
            score += sum(2 if term in lower else 0 for term in terms)
            if score:
                ranked.append((score, path.name, _cap_text(body, MAX_KNOWLEDGE_EXCERPT_CHARS)))
    ranked.sort(key=lambda item: (-item[0], item[1], len(item[2])))
    return {
        "query": query,
        "results": [
            {"source": source, "excerpt": excerpt}
            for _, source, excerpt in ranked[:limit]
        ],
    }

def _validate_knowledge_limit(value: Any) -> int:
    if isinstance(value, bool):
        raise AgentError("invalid_tool_arguments", "Knowledge limit must be an integer.")
    if value is None:
        return 3
    if not isinstance(value, int):
        raise AgentError("invalid_tool_arguments", "Knowledge limit must be an integer.")
    return max(1, min(MAX_KNOWLEDGE_RESULTS, value))


def _knowledge_version() -> str:
    readme = KNOWLEDGE_DIR / "README.md"
    if not readme.is_file():
        return "unknown"
    match = re.search(r"^Version:\s*(\S+)", readme.read_text(encoding="utf-8"), re.M)
    return match.group(1) if match else "unknown"


def _knowledge_terms(query: str) -> set[str]:
    lower = query.lower()
    terms = set(re.findall(r"[a-z0-9_]+", lower))
    cjk_runs = re.findall(r"[\u3400-\u9fff]+", lower)
    for run in cjk_runs:
        terms.add(run)
        terms.update(run[i : i + 2] for i in range(max(0, len(run) - 1)))
    return {term for term in terms if term}


def _validate_config(config: Any) -> str:
    if not isinstance(config, str) or config not in REGISTRY:
        raise AgentError("invalid_config", f"Unknown configuration: {config!r}.")
    return config


def _validate_preset(config: str, preset: Any) -> str | None:
    if preset in (None, ""):
        return None
    if not isinstance(preset, str) or preset not in REGISTRY[config].presets:
        raise AgentError("invalid_preset", f"Unknown preset for {config}: {preset!r}.")
    return preset


def _validate_overrides(config: str, overrides: Any, preset: str | None = None) -> dict[str, Any]:
    if not isinstance(overrides, dict):
        raise AgentError("invalid_parameters", "overrides must be an object.")
    spec = REGISTRY[config]
    allowed = set(spec.params)
    clean: dict[str, Any] = {}
    for key, value in overrides.items():
        if key not in allowed:
            raise AgentError("invalid_parameters", f"Parameter is not valid for {config}: {key}.")
        if isinstance(value, bool):
            clean[key] = value
        elif isinstance(value, (int, float)):
            if not math.isfinite(float(value)):
                raise AgentError("invalid_parameters", f"Parameter must be finite: {key}.")
            clean[key] = float(value) if key != "icase" else int(value)
        elif key in {"imp_name", "tauE_scaling", "sep_model"} and isinstance(value, str):
            clean[key] = value
        elif key in {"eq", "shape", "equilibrium"} and isinstance(value, dict):
            clean[key] = value
        elif key in {"rc", "zs", "geometry_variants"} and isinstance(value, list):
            clean[key] = value
        else:
            raise AgentError("invalid_parameters", f"Unsupported value for parameter {key}.")
    base = dict(spec.presets[preset]) if preset else {}
    errors = spec.validate({**base, **clean})
    bad = [e for e in errors if any(e.startswith(f"{k} ") or e.startswith(f"{k} must") for k in clean)]
    if bad:
        raise AgentError("invalid_parameters", "; ".join(bad))
    return clean


def _diagnostics(config: str, outputs: dict[str, Any]) -> dict[str, Any]:
    fields = CONFIG_DIAGNOSTIC_FIELDS.get(config, ())
    return {key: outputs.get(key) for key in fields if key in outputs}


def _feasibility_diagnostics(config: str, outputs: dict[str, Any]) -> dict[str, list[str]]:
    red_lines: list[str] = []
    feasibility: list[str] = []

    def add_le(key: str, limit: float, label: str | None = None) -> None:
        value = outputs.get(key)
        if isinstance(value, (int, float)) and math.isfinite(float(value)):
            status = "pass" if float(value) <= limit else "exceeds"
            red_lines.append(f"{label or key}: {float(value):.4g} <= {limit:g} ({status})")

    def add_ge(key: str, limit: float, label: str | None = None) -> None:
        value = outputs.get(key)
        if isinstance(value, (int, float)) and math.isfinite(float(value)):
            status = "pass" if float(value) >= limit else "below"
            red_lines.append(f"{label or key}: {float(value):.4g} >= {limit:g} ({status})")

    if outputs.get("valid") == 0.0:
        feasibility.append("Reject: solver marked valid=0.")
    else:
        feasibility.append("Numeric validity: valid=1 for this 0-D VSC point.")
    if isinstance(outputs.get("Pwall"), (int, float)):
        feasibility.append(f"Wall loading Pwall={float(outputs['Pwall']):.4g} MW/m^2; compare with project-specific wall limits.")
    if isinstance(outputs.get("Pheat"), (int, float)):
        if float(outputs["Pheat"]) <= 0:
            feasibility.append("0-D power account indicates ignition (Pheat<=0); this is not engineering feasibility.")
        else:
            feasibility.append(f"External heating remains Pheat={float(outputs['Pheat']):.4g} MW.")

    spec = REGISTRY[config]
    for key, limit in (spec.best_window or {}).get("ge", {}).items():
        add_ge(key, float(limit))
    for key, limit in (spec.best_window or {}).get("le", {}).items():
        add_le(key, float(limit))
    for key, limit in (spec.optional_window or {}).get("ge", {}).items():
        add_ge(key, float(limit), f"optional {key}")
    for key, limit in (spec.optional_window or {}).get("le", {}).items():
        add_le(key, float(limit), f"optional {key}")

    if config == "mirror":
        feasibility.append("Mirror feasibility is sensitive to end-loss and collector heat-flux handling.")
    elif config == "dipole":
        feasibility.append("Dipole cases rely on prescribed tauE credibility and pressure-profile assumptions.")

    return {"red_lines": red_lines, "feasibility": feasibility}


def _warnings(outputs: dict[str, Any], result: dict[str, Any]) -> list[str]:
    warnings: list[str] = []
    if outputs.get("valid") == 0.0:
        warnings.append("Solver marked this point invalid.")
    invalid = outputs.get("invalid_fields")
    if invalid:
        warnings.append(f"Invalid output fields: {invalid}.")
    if result.get("errors"):
        warnings.extend(str(e) for e in result["errors"])
    return warnings


def _safe_tool_input(name: str, args: dict[str, Any]) -> dict[str, Any]:
    if name != "run_case":
        return dict(args or {})
    return {"config": args.get("config"), "preset": args.get("preset"), "overrides": args.get("overrides") or {}, "apply_to_ui": bool(args.get("apply_to_ui", False)), "show_popcon": bool(args.get("show_popcon", False))}


def _compact_tool_result(result: dict[str, Any]) -> dict[str, Any]:
    out = dict(result)
    if "inputs" in out and isinstance(out["inputs"], dict):
        out["inputs"] = dict(list(out["inputs"].items())[:40])
    if "configs" in out:
        out["configs"] = {k: {"label": v.get("label"), "presets": v.get("presets"), "params": v.get("params")} for k, v in out["configs"].items()}
    return out


def _cap_text(text: str, limit: int) -> str:
    return text if len(text) <= limit else text[: limit - 1] + "..."


def _cap_json(value: Any, limit: int) -> str:
    return _cap_text(json.dumps(value, ensure_ascii=False, default=str), limit)
