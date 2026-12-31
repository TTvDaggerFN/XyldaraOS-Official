# SPDX-License-Identifier: LicenseRef-XyldaraAI-Proprietary
"""XYLDARA OS integration 0.1.0 preview for Xyldara AI.

This module connects the Xyldara AI core (0.2.0) to the local XYLDARA OS:

- ``collect_os_status`` reads read-only OS facts from /proc, /proc/sys,
  /usr/lib/os-release, os.statvfs, and the optional xyldara-hwd report at
  /run/xyldara/hardware.json. It never writes files, runs commands, or uses
  the network.
- ``make_os_registry`` adds one read-only tool, ``get_os_status``, to the four
  bundled Xyldara AI tools. Only the OS integration route registers it; the
  core 0.2.0 tool registry is unchanged.
- ``os_ask`` answers deterministic questions offline (OS facts, time,
  arithmetic, text counts, capability limits, capabilities, identity) without
  any model. Free-form questions use a local language model only when one is
  installed and ready; otherwise the reply says that no local model is
  installed. Cloud providers are never used.

The integration stays local-only: it forces routing mode ``local-only`` and
provider ``auto``.
"""
from __future__ import annotations

import getpass
import json
import os
import platform
import re
import socket
import time
from collections.abc import Mapping
from pathlib import Path
from typing import Any

from . import COPYRIGHT, PRODUCT_NAME, TAGLINE, __version__
from .config import AppConfig, load_config
from .errors import XyldaraAIError
from .providers.router import build_default_router
from .reasoning.nlu import Intent, capability_limit_reply, classify_intent
from .tools.builtin import make_default_registry, tool_calculate, tool_count_text, tool_get_current_time
from .tools.registry import Tool, ToolRegistry

INTEGRATION_NAME = "Xyldara AI OS Integration"
INTEGRATION_VERSION = "0.1.0"
OS_INTEGRATION_TOOL = "get_os_status"
HARDWARE_REPORT_PATH = "/run/xyldara/hardware.json"
MAX_MESSAGE_CHARS = 8000

_COUNT_RE = re.compile(
    r"^\s*count\s+(?:the\s+)?(words?|characters?|lines?|sentences?)\s+in[:\s]+(.*)$",
    re.IGNORECASE | re.DOTALL,
)


# --------------------------------------------------------------------- helpers
def _read_text(path: Path, max_bytes: int = 262144) -> str:
    try:
        with open(path, "r", encoding="utf-8", errors="replace") as handle:
            return handle.read(max_bytes)
    except OSError:
        return ""


def _parse_os_release(text: str) -> dict[str, str]:
    data: dict[str, str] = {}
    for raw_line in text.splitlines():
        line = raw_line.strip()
        if not line or line.startswith("#") or "=" not in line:
            continue
        key, value = line.split("=", 1)
        value = value.strip()
        if len(value) >= 2 and value[0] == value[-1] and value[0] in "\"'":
            value = value[1:-1]
        data[key.strip()] = value.replace('\\"', '"')
    return data


def _cpu_info(proc_root: Path) -> tuple[str, int]:
    text = _read_text(proc_root / "cpuinfo")
    model = ""
    logical = 0
    for line in text.splitlines():
        lowered = line.lower()
        if lowered.startswith("processor"):
            logical += 1
        elif not model and lowered.startswith("model name"):
            parts = line.split(":", 1)
            if len(parts) == 2:
                model = " ".join(parts[1].split())
    if logical <= 0:
        logical = os.cpu_count() or 0
    return (model or platform.processor() or "unknown CPU"), logical


def _memory_info(proc_root: Path) -> tuple[int | None, int | None]:
    total: int | None = None
    available: int | None = None
    for line in _read_text(proc_root / "meminfo").splitlines():
        parts = line.split()
        if len(parts) < 2:
            continue
        try:
            kib = int(parts[1])
        except ValueError:
            continue
        if parts[0] == "MemTotal:":
            total = kib // 1024
        elif parts[0] == "MemAvailable:":
            available = kib // 1024
    return total, available


def _uptime_seconds(proc_root: Path) -> int:
    text = _read_text(proc_root / "uptime").split()
    if text:
        try:
            return int(float(text[0]))
        except ValueError:
            pass
    return 0


def _session_name(environ: Mapping[str, str]) -> str:
    if environ.get("WAYLAND_DISPLAY"):
        return "wayland"
    session_type = (environ.get("XDG_SESSION_TYPE") or "").strip().lower()
    if session_type:
        return session_type
    if environ.get("DISPLAY"):
        return "x11"
    return "console"


def _current_user() -> str:
    try:
        return getpass.getuser()
    except Exception:
        return str(os.environ.get("USER") or "unknown")


def _hardware_summary(path: Path) -> dict[str, Any]:
    summary: dict[str, Any] = {
        "present": False,
        "path": str(path),
        "machine": "",
        "gpus": [],
        "network_interfaces": [],
        "audio_cards": [],
    }
    text = _read_text(path, 524288)
    if not text:
        return summary
    try:
        data = json.loads(text)
    except (json.JSONDecodeError, ValueError):
        return summary
    if not isinstance(data, dict):
        return summary
    system = data.get("system") if isinstance(data.get("system"), dict) else {}
    machine = " ".join(
        part for part in (str(system.get("vendor") or "").strip(), str(system.get("product") or "").strip()) if part
    )
    summary["present"] = True
    summary["machine"] = machine
    for item in data.get("gpus") or []:
        if isinstance(item, dict) and item.get("name"):
            summary["gpus"].append({"name": str(item["name"]), "driver": str(item.get("driver") or "")})
    network = data.get("network") if isinstance(data.get("network"), dict) else {}
    for item in network.get("interfaces") or []:
        if isinstance(item, dict) and item.get("name"):
            summary["network_interfaces"].append(
                {
                    "name": str(item["name"]),
                    "state": str(item.get("state") or ""),
                    "driver": str(item.get("driver") or ""),
                }
            )
    audio = data.get("audio") if isinstance(data.get("audio"), dict) else {}
    for item in audio.get("cards") or []:
        if isinstance(item, dict) and item.get("name"):
            summary["audio_cards"].append({"name": str(item["name"]), "driver": str(item.get("driver") or "")})
    return summary


# --------------------------------------------------------------- OS status API
def collect_os_status(
    *,
    os_release_paths: tuple[Path, ...] = (Path("/etc/os-release"), Path("/usr/lib/os-release")),
    proc_root: Path = Path("/proc"),
    run_root: Path = Path("/run"),
    disk_path: str = "/",
    environ: Mapping[str, str] | None = None,
) -> dict[str, Any]:
    """Return read-only XYLDARA OS facts for the assistant (no writes/commands)."""
    env = os.environ if environ is None else environ
    os_release: dict[str, str] = {}
    os_release_file = ""
    for path in os_release_paths:
        text = _read_text(path)
        if text.strip():
            os_release = _parse_os_release(text)
            os_release_file = str(path)
            break
    kernel = _read_text(proc_root / "sys/kernel/osrelease").strip() or platform.release()
    hostname = _read_text(proc_root / "sys/kernel/hostname").strip() or socket.gethostname()
    cpu_model, cpu_count = _cpu_info(proc_root)
    memory_total, memory_available = _memory_info(proc_root)
    disk_total: float | None = None
    disk_free: float | None = None
    try:
        stats = os.statvfs(disk_path)
        disk_total = round(stats.f_blocks * stats.f_frsize / (1024**3), 1)
        disk_free = round(stats.f_bavail * stats.f_frsize / (1024**3), 1)
    except OSError:
        pass
    return {
        "name": os_release.get("NAME") or platform.system(),
        "pretty": os_release.get("PRETTY_NAME") or platform.platform(),
        "version": os_release.get("VERSION_ID") or "",
        "id": os_release.get("ID") or "",
        "id_like": os_release.get("ID_LIKE") or "",
        "os_release_file": os_release_file,
        "kernel": kernel,
        "architecture": platform.machine(),
        "hostname": hostname,
        "user": _current_user(),
        "session": _session_name(env),
        "cpu_model": cpu_model,
        "cpu_count": cpu_count,
        "memory_total_mib": memory_total,
        "memory_available_mib": memory_available,
        "disk_mount": disk_path,
        "disk_total_gib": disk_total,
        "disk_free_gib": disk_free,
        "uptime_seconds": _uptime_seconds(proc_root),
        "hardware_report": _hardware_summary(run_root / "xyldara/hardware.json"),
        "read_only": True,
    }


def tool_get_os_status(arguments: dict[str, Any]) -> dict[str, Any]:
    return collect_os_status()


def make_os_registry() -> ToolRegistry:
    """Return the bundled tools plus the read-only ``get_os_status`` tool."""
    registry = make_default_registry()
    registry.register(
        Tool(
            name=OS_INTEGRATION_TOOL,
            description=(
                "Read read-only XYLDARA OS facts: OS release, kernel, hostname, CPU, memory, "
                "root disk space, uptime, session, and a summary of the xyldara-hwd hardware report. "
                "It does not read user files or change the system."
            ),
            parameters={"type": "object", "properties": {}, "additionalProperties": False},
            permission="system.read",
            handler=tool_get_os_status,
        )
    )
    return registry


def integration_config(overrides: Mapping[str, Any] | None = None) -> AppConfig:
    """Load the Xyldara AI config for the OS integration (local-only, no cloud)."""
    merged: dict[str, Any] = {"mode": "local-only", "provider": "auto"}
    if overrides:
        merged.update(overrides)
    return load_config(None, overrides=merged)


def assistant_status(config: AppConfig) -> dict[str, Any]:
    model = config.model_path()
    model_installed = bool(model and model.is_file() and model.stat().st_size > 0)
    runtime = config.runtime_path
    runtime_installed = bool(runtime.is_file() and os.access(runtime, os.X_OK))
    return {
        "product": PRODUCT_NAME,
        "version": __version__,
        "copyright": COPYRIGHT,
        "provider": "llama.cpp" if (model_installed and runtime_installed) else "offline",
        "model": model.name if (model_installed and model is not None) else "none",
        "model_installed": model_installed,
        "runtime_installed": runtime_installed,
        "cloud": False,
        "tools": make_os_registry().names(),
    }


def integration_status(config: AppConfig | None = None) -> dict[str, Any]:
    config = config or integration_config()
    return {
        "ok": True,
        "integration": {
            "name": INTEGRATION_NAME,
            "version": INTEGRATION_VERSION,
            "mode": "local-only",
            "offline_only": True,
            "read_only": True,
        },
        "assistant": assistant_status(config),
        "os": collect_os_status(),
    }


def _quote(value: Any) -> str:
    text = str(value).replace("\\", "/").replace('"', "'").replace("\n", " ")
    return f'"{text}"'


def format_status_text(status: Mapping[str, Any]) -> str:
    integration = status.get("integration") if isinstance(status.get("integration"), Mapping) else {}
    assistant = status.get("assistant") if isinstance(status.get("assistant"), Mapping) else {}
    facts = status.get("os") if isinstance(status.get("os"), Mapping) else {}
    hardware = facts.get("hardware_report") if isinstance(facts.get("hardware_report"), Mapping) else {}
    tools = assistant.get("tools") if isinstance(assistant.get("tools"), list) else []
    lines = [
        f"XYLDARA_AI_STATUS version={integration.get('version', INTEGRATION_VERSION)} "
        f"assistant={assistant.get('version', __version__)} provider={assistant.get('provider', 'offline')} "
        f"model={assistant.get('model', 'none')} "
        f"model_installed={1 if assistant.get('model_installed') else 0} "
        f"runtime_installed={1 if assistant.get('runtime_installed') else 0} tools={len(tools)}",
        f"XYLDARA_AI_OS name={_quote(facts.get('name', ''))} version={facts.get('version', '')} "
        f"pretty={_quote(facts.get('pretty', ''))} id={facts.get('id', '')} "
        f"kernel={facts.get('kernel', '')} arch={facts.get('architecture', '')}",
        f"XYLDARA_AI_HOST hostname={facts.get('hostname', '')} user={facts.get('user', '')} "
        f"session={facts.get('session', '')} cpu_model={_quote(facts.get('cpu_model', ''))} "
        f"cpu_count={facts.get('cpu_count', 0)} "
        f"memory_total_mib={facts.get('memory_total_mib') or 0} "
        f"memory_available_mib={facts.get('memory_available_mib') or 0} "
        f"disk_total_gib={facts.get('disk_total_gib') or 0} "
        f"disk_free_gib={facts.get('disk_free_gib') or 0} "
        f"uptime_seconds={facts.get('uptime_seconds', 0)} "
        f"hardware_report={'yes' if hardware.get('present') else 'no'}",
    ]
    return "\n".join(lines)


def format_system_answer(facts: Mapping[str, Any]) -> str:
    hardware = facts.get("hardware_report") if isinstance(facts.get("hardware_report"), Mapping) else {}
    if hardware.get("present"):
        gpus = hardware.get("gpus") if isinstance(hardware.get("gpus"), list) else []
        interfaces = (
            hardware.get("network_interfaces") if isinstance(hardware.get("network_interfaces"), list) else []
        )
        audio = hardware.get("audio_cards") if isinstance(hardware.get("audio_cards"), list) else []
        hardware_text = (
            f"present ({len(gpus)} GPU(s), {len(interfaces)} network interface(s), "
            f"{len(audio)} audio card(s))"
        )
    else:
        hardware_text = "not found"
    pretty = str(facts.get("pretty") or "unknown system")
    id_like = str(facts.get("id_like") or "").strip()
    system_line = f"System: {pretty}" + (f" ({id_like} base)" if id_like else "")
    total = facts.get("memory_total_mib")
    available = facts.get("memory_available_mib")
    if total:
        memory_line = f"Memory: {available if available is not None else 'unknown'} MiB free of {total} MiB"
    else:
        memory_line = "Memory: unavailable"
    disk_total = facts.get("disk_total_gib")
    disk_free = facts.get("disk_free_gib")
    if disk_total is not None and disk_free is not None:
        storage_line = f"Storage: {disk_free} GiB free of {disk_total} GiB on {facts.get('disk_mount', '/')}"
    else:
        storage_line = "Storage: unavailable"
    return "\n".join(
        [
            system_line,
            f"Kernel: {facts.get('kernel') or 'unknown'} on {facts.get('architecture') or 'unknown'}",
            f"Computer: {facts.get('hostname') or 'unknown'}",
            f"CPU: {facts.get('cpu_model') or 'unknown'} x{facts.get('cpu_count') or 0}",
            memory_line,
            storage_line,
            f"Session: {facts.get('user') or 'unknown'} on {facts.get('session') or 'unknown'}",
            f"Hardware report: {hardware_text}",
        ]
    )


# ------------------------------------------------------------- offline answers
def capabilities_reply() -> str:
    return (
        f"{PRODUCT_NAME} {__version__}, OS integration {INTEGRATION_VERSION} preview, runs locally in XYLDARA OS. "
        "Offline, I can read this computer's OS and hardware facts, tell the local and UTC time, "
        "do arithmetic, and count text. I cannot change files, run commands, install software or drivers, "
        "or control the computer, and I do not use the cloud."
    )


def identity_reply() -> str:
    return (
        f"I am {PRODUCT_NAME} {__version__}, developed by YeeYeeDevelopment, running locally in XYLDARA OS. "
        f"{TAGLINE}"
    )


GREETING_REPLY = (
    "Hello. I am Xyldara AI, running locally in XYLDARA OS. "
    "Ask me about this computer, the time, arithmetic, or text counts."
)


def fallback_text(config: AppConfig, reason: str = "") -> str:
    model = config.model_path()
    installed = bool(model and model.is_file())
    if not installed:
        return (
            "No local language model is installed, so free-form answers are off. "
            'Offline, I can answer questions about this computer (try "System info"), '
            "the time, arithmetic, and text counts."
        )
    detail = f" ({reason})" if reason else ""
    return (
        f"The local language model is not ready{detail}. "
        'Offline, I can answer questions about this computer (try "System info"), '
        "the time, arithmetic, and text counts."
    )


def _plural(count: int, word: str) -> str:
    return f"{count} {word}" + ("" if count == 1 else "s")


def _offline_answer(text: str, facts: Mapping[str, Any] | None = None) -> dict[str, Any] | None:
    guarded = capability_limit_reply(text)
    if guarded is not None:
        return {"route": "offline", "kind": "capability_guard", "tool": None, "text": guarded}
    count_match = _COUNT_RE.match(text)
    if count_match:
        counted = tool_count_text({"text": count_match.group(2).strip()})
        reply = (
            f"That text has {_plural(counted['words'], 'word')}, "
            f"{_plural(counted['characters'], 'character')}, "
            f"{_plural(counted['lines'], 'line')}, {_plural(counted['sentences'], 'sentence')}."
        )
        return {"route": "offline", "kind": "text_count", "tool": "count_text", "text": reply}
    intent = classify_intent(text)
    if intent.intent == Intent.TIME.value:
        data = tool_get_current_time({})
        reply = (
            f"Current time: {data['local_time']} {data['timezone']} "
            f"(UTC: {data['utc_time']}, {data['weekday']})."
        )
        return {"route": "offline", "kind": "time", "tool": "get_current_time", "text": reply}
    if intent.intent == Intent.MATH.value:
        expression = str(intent.entities.get("expression") or "").strip()
        if expression:
            try:
                result = tool_calculate({"expression": expression})
            except XyldaraAIError:
                result = None
            if result is not None:
                return {
                    "route": "offline",
                    "kind": "math",
                    "tool": "calculate",
                    "text": f"{result['expression']} = {result['result']}",
                }
    if intent.intent == Intent.SYSTEM_INFO.value:
        data = facts if facts is not None else collect_os_status()
        return {
            "route": "offline",
            "kind": "system_info",
            "tool": OS_INTEGRATION_TOOL,
            "text": format_system_answer(data),
        }
    if intent.intent == Intent.CAPABILITIES.value:
        return {"route": "offline", "kind": "capabilities", "tool": None, "text": capabilities_reply()}
    if intent.intent == Intent.IDENTITY.value:
        return {"route": "offline", "kind": "identity", "tool": None, "text": identity_reply()}
    if intent.intent == Intent.GREETING.value:
        return {"route": "offline", "kind": "greeting", "tool": None, "text": GREETING_REPLY}
    return None


def os_ask(
    text: str,
    *,
    config: AppConfig | None = None,
    facts: Mapping[str, Any] | None = None,
) -> dict[str, Any]:
    """Answer a question with the OS integration: offline first, local model second."""
    started = time.perf_counter()
    prompt = str(text or "").strip()
    if not prompt:
        raise ValueError("Message is empty.")
    if len(prompt) > MAX_MESSAGE_CHARS:
        raise ValueError(f"Message is too long (maximum {MAX_MESSAGE_CHARS} characters).")

    def result(payload: dict[str, Any], *, provider: str, model: str) -> dict[str, Any]:
        data = {"ok": True, **payload, "provider": provider, "model": model}
        data["duration_ms"] = round((time.perf_counter() - started) * 1000.0, 1)
        return data

    offline = _offline_answer(prompt, facts=facts)
    if offline is not None:
        return result(offline, provider="offline", model="none")

    config = config or integration_config()
    try:
        router = build_default_router(config)
        decision = router.select(preferred="auto", mode="local-only")
    except XyldaraAIError:
        return result(
            {"route": "fallback", "kind": "freeform", "tool": None, "text": fallback_text(config)},
            provider="offline",
            model="none",
        )

    # Imported lazily so the offline-only paths stay light.
    from .engine import Engine

    try:
        engine = Engine(
            decision.provider,
            config,
            provider_name=decision.name,
            registry=make_os_registry(),
        )
        turn = engine.complete_turn(prompt)
    except XyldaraAIError as exc:
        return result(
            {"route": "fallback", "kind": "freeform", "tool": None, "text": fallback_text(config, str(exc))},
            provider="offline",
            model="none",
        )
    if not turn.ok:
        return result(
            {
                "route": "fallback",
                "kind": "freeform",
                "tool": None,
                "text": fallback_text(config, turn.error or ""),
            },
            provider="offline",
            model="none",
        )
    return result(
        {"route": "model", "kind": "freeform", "tool": None, "text": turn.text},
        provider=decision.name,
        model=engine._model_label(),
    )


__all__ = [
    "INTEGRATION_NAME",
    "INTEGRATION_VERSION",
    "assistant_status",
    "capabilities_reply",
    "collect_os_status",
    "fallback_text",
    "format_status_text",
    "format_system_answer",
    "integration_config",
    "integration_status",
    "make_os_registry",
    "os_ask",
    "tool_get_os_status",
]
