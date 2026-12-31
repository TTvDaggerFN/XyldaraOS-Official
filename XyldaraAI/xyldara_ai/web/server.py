# SPDX-License-Identifier: LicenseRef-XyldaraAI-Proprietary
"""Small local HTTP server and SSE bridge for the Xyldara AI interface.

The server binds to localhost by default, has no cloud dependency, serves only
an allow-listed set of static files, rejects cross-origin POST requests, and
streams engine events as Server-Sent Events.
"""
from __future__ import annotations

import json
import os
import threading
import time
from collections.abc import Iterable
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
from typing import Any
from urllib.parse import urlsplit

from .. import COPYRIGHT, PRODUCT_ABBREVIATION, PRODUCT_NAME, TAGLINE, __version__, banner
from ..config import AppConfig
from ..engine import Engine, create_engine
from ..errors import XyldaraAIError
from ..providers.discovery import find_local_models
from ..providers.router import ModelRouter

STATIC_DIR = Path(__file__).resolve().parent / "static"
MAX_BODY_BYTES = 32768
MAX_MESSAGE_CHARS = 8000

_STATIC = {
    "/": ("index.html", "text/html; charset=utf-8"),
    "/index.html": ("index.html", "text/html; charset=utf-8"),
    "/app.css": ("app.css", "text/css; charset=utf-8"),
    "/app.js": ("app.js", "application/javascript; charset=utf-8"),
    "/favicon.svg": ("favicon.svg", "image/svg+xml"),
}

_SECURITY_HEADERS = {
    "X-Content-Type-Options": "nosniff",
    "X-Frame-Options": "DENY",
    "Referrer-Policy": "no-referrer",
    "Content-Security-Policy": (
        "default-src 'self'; script-src 'self'; style-src 'self'; img-src 'self' data:; "
        "connect-src 'self'; font-src 'self'; object-src 'none'; base-uri 'none'; "
        "frame-ancestors 'none'; form-action 'self'"
    ),
    "Permissions-Policy": "camera=(), microphone=(), geolocation=()",
}


class WebState:
    def __init__(
        self,
        engine: Engine,
        config: AppConfig,
        *,
        router: ModelRouter | None = None,
        host: str | None = None,
        port: int | None = None,
        extra_origins: Iterable[str] = (),
    ) -> None:
        self.engine = engine
        self.config = config
        self.router = router or engine.router
        self.host = host or config.web.host
        self.port = int(port if port is not None else config.web.port)
        self.started_at = time.time()
        self.chat_lock = threading.Lock()
        self.static_cache: dict[str, bytes] = {}
        self.static_dir = STATIC_DIR
        configured = list(extra_origins)
        env_origins = os.environ.get("XYLDARA_AI_ALLOWED_ORIGINS", "")
        configured.extend(part for part in env_origins.split(",") if part.strip())
        self.extra_origins = {item.strip().rstrip("/") for item in configured if item.strip()}

    def allowed_origins(self) -> set[str]:
        hosts = {self.host, "127.0.0.1", "localhost"}
        if self.host in ("0.0.0.0", "::"):
            hosts.update({"127.0.0.1", "localhost"})
        origins: set[str] = set(self.extra_origins)
        for host in hosts:
            display = f"[{host}]" if ":" in host and not host.startswith("[") else host
            origins.add(f"http://{display}:{self.port}")
        return origins

    def static_bytes(self, filename: str) -> bytes | None:
        if filename not in self.static_cache:
            path = self.static_dir / filename
            if not path.is_file():
                return None
            self.static_cache[filename] = path.read_bytes()
        return self.static_cache[filename]

    def status(self) -> dict[str, Any]:
        engine_status = self.engine.status()
        tools = []
        for name in self.engine.registry.names():
            tool = self.engine.registry.get(name)
            if tool is None:
                continue
            tools.append(
                {
                    "name": tool.name,
                    "description": tool.description,
                    "permission": tool.permission,
                    "requires_approval": bool(tool.requires_approval or tool.destructive),
                }
            )
        cloud_key_configured = bool(
            self.config.cloud.api_key_env and os.environ.get(self.config.cloud.api_key_env)
        )
        cloud_ready = bool(self.config.cloud.enabled and self.config.cloud.model and cloud_key_configured)
        engine_status.update(
            {
                "developer": "YeeYeeDevelopment",
                "copyright": COPYRIGHT,
                "tagline": TAGLINE,
                "mode": self.config.mode,
                "provider_preference": self.config.provider,
                "local_only": self.config.mode == "local-only",
                "streaming": True,
                "planner_enabled": self.config.generation.planner_enabled,
                "tools_detail": tools,
                "capabilities": {
                    "chat": True,
                    "streaming": True,
                    "read_only_tools": True,
                    "advisory_planner": True,
                    "web_interface": True,
                    "cloud": cloud_ready,
                    "persistent_memory": False,
                    "voice": False,
                    "files": False,
                    "image_generation": False,
                    "autopilot": False,
                    "os_control": False,
                },
                "cloud": {
                    "enabled": self.config.cloud.enabled,
                    "configured": cloud_ready,
                    "key_configured": cloud_key_configured,
                    "active": self.engine.provider_name == "cloud",
                    "base_url": self.config.cloud.base_url,
                    "model": self.config.cloud.model,
                },
                "not_built_yet": [
                    "Persistent memory and personalization",
                    "Voice input or speech output",
                    "File and document analysis",
                    "Image generation",
                    "Xyldara AutoPilot and Driver Scout",
                    "Operating-system control",
                    "OS keychain credential storage",
                    "Task-complexity and cost-based routing",
                ],
                "context_budget": self.config.generation.context_chars,
                "runtime": {
                    "python": "Python 3.12" if False else None,
                    "runtime_path": str(self.config.runtime_path),
                    "runtime_present": self.config.runtime_path.is_file(),
                    "model_path": str(self.config.model_path()) if self.config.model_path() else None,
                },
                "web": {
                    "host": self.host,
                    "port": self.port,
                    "uptime_seconds": round(time.time() - self.started_at, 1),
                },
            }
        )
        # Keep runtime free of a hard-coded interpreter string.
        engine_status["runtime"]["python"] = __import__("platform").python_version()
        return engine_status

    def models(self) -> dict[str, Any]:
        llama_provider = self.router.providers.get("llama.cpp") if self.router else None
        discovered = find_local_models(self.config, llama_provider)
        active_path = self.config.model_path()
        active_path_text = str(active_path) if active_path else None
        active_label = self.engine._model_label()
        for item in discovered:
            if item.path and active_path_text and str(Path(item.path).resolve()) == active_path_text:
                item.active = True
            elif item.source == self.engine.provider_name and not any(m.active for m in discovered):
                item.active = True
        return {
            "active": active_label,
            "active_path": active_path_text,
            "provider": self.engine.provider_name,
            "switching_supported": False,
            "note": (
                "Xyldara AI 0.2.0 shows the active route and local GGUF inventory. "
                "Change local models with XYLDARA_AI_MODEL or the config file; "
                "in-UI model switching is not built yet."
            ),
            "models": [item.to_dict() for item in discovered],
        }

    def session(self) -> dict[str, Any]:
        conv = self.engine.conversation
        return {
            "session_id": conv.session_id,
            "turn_count": conv.turn_count,
            "messages": conv.visible_turns(),
        }

    def shutdown_provider(self) -> None:
        manager = getattr(self.engine.provider, "manager", None)
        if manager is not None:
            try:
                manager.shutdown()
            except Exception:
                pass


def make_handler(state: WebState) -> type[BaseHTTPRequestHandler]:
    class Handler(BaseHTTPRequestHandler):
        server_version = f"XyldaraAI/{__version__}"
        sys_version = ""
        protocol_version = "HTTP/1.0"

        def log_message(self, fmt: str, *args: Any) -> None:  # keep terminal quiet
            return

        # ------------------------------------------------------------ helpers
        def _send_security_headers(self) -> None:
            for key, value in _SECURITY_HEADERS.items():
                self.send_header(key, value)

        def _send_bytes(self, status: int, body: bytes, content_type: str) -> None:
            self.send_response(status)
            self.send_header("Content-Type", content_type)
            self.send_header("Content-Length", str(len(body)))
            self._send_security_headers()
            self.end_headers()
            try:
                self.wfile.write(body)
            except (BrokenPipeError, ConnectionResetError):
                pass

        def _send_json(self, status: int, payload: dict[str, Any]) -> None:
            body = json.dumps(payload, ensure_ascii=False).encode("utf-8")
            self._send_bytes(status, body, "application/json; charset=utf-8")

        def _path(self) -> str:
            return urlsplit(self.path).path

        def _origin_ok(self) -> bool:
            origin = self.headers.get("Origin")
            if not origin:
                return True
            if origin in state.allowed_origins():
                return True
            # Same-origin requests through a reverse proxy / preview hostname
            # carry the same host in Origin and Host. A cross-site page cannot
            # forge the Host header in a browser request.
            parsed_origin = urlsplit(origin)
            host_header = self.headers.get("Host") or ""
            return (
                parsed_origin.scheme in ("http", "https")
                and bool(host_header)
                and parsed_origin.netloc.lower() == host_header.lower()
            )

        def _read_json(self) -> tuple[dict[str, Any] | None, tuple[int, str] | None]:
            content_type = (self.headers.get("Content-Type") or "").split(";")[0].strip().lower()
            if content_type != "application/json":
                return None, (415, "Content-Type must be application/json")
            try:
                length = int(self.headers.get("Content-Length", "0"))
            except ValueError:
                return None, (400, "Invalid Content-Length")
            if length <= 0:
                return None, (400, "Request body is empty")
            if length > MAX_BODY_BYTES:
                return None, (413, "Request body is too large")
            raw = self.rfile.read(length)
            try:
                parsed = json.loads(raw.decode("utf-8"))
            except (UnicodeDecodeError, json.JSONDecodeError):
                return None, (400, "Request body is not valid JSON")
            if not isinstance(parsed, dict):
                return None, (400, "Request body must be a JSON object")
            return parsed, None

        # --------------------------------------------------------------- GET
        def do_GET(self) -> None:  # noqa: N802
            path = self._path()
            if path in _STATIC:
                filename, content_type = _STATIC[path]
                data = state.static_bytes(filename)
                if data is None:
                    self._send_json(404, {"error": "Static asset is missing"})
                    return
                self._send_bytes(200, data, content_type)
                return
            if path == "/api/status":
                self._send_json(200, state.status())
                return
            if path == "/api/models":
                self._send_json(200, state.models())
                return
            if path == "/api/session":
                self._send_json(200, state.session())
                return
            if path == "/api/tasks":
                self._send_json(
                    200,
                    {"tasks": [task.to_dict() for task in state.engine.task_tracker.recent(10)]},
                )
                return
            self._send_json(404, {"error": "Not found"})

        # -------------------------------------------------------------- POST
        def do_POST(self) -> None:  # noqa: N802
            path = self._path()
            if not self._origin_ok():
                self._send_json(403, {"error": "Cross-origin requests are not allowed"})
                return
            if path == "/api/chat":
                self._handle_chat()
                return
            if path == "/api/cancel":
                cancelled = state.engine.cancel_current()
                self._send_json(200, {"ok": True, "cancelled_task": cancelled})
                return
            if path in ("/api/session/reset", "/api/reset"):
                if state.chat_lock.locked():
                    self._send_json(409, {"error": "Cannot reset the session while a reply is streaming"})
                    return
                state.engine.cancel_current()
                state.engine.conversation.clear()
                self._send_json(200, {"ok": True, "session": state.session()})
                return
            self._send_json(404, {"error": "Not found"})

        def _handle_chat(self) -> None:
            payload, error = self._read_json()
            if error is not None:
                self._send_json(error[0], {"error": error[1]})
                return
            assert payload is not None
            message = str(payload.get("message") or "").strip()
            if not message:
                self._send_json(400, {"error": "Message is empty"})
                return
            if len(message) > MAX_MESSAGE_CHARS:
                self._send_json(400, {"error": f"Message is longer than {MAX_MESSAGE_CHARS} characters"})
                return
            if not state.chat_lock.acquire(blocking=False):
                self._send_json(409, {"error": "A reply is already in progress. Wait or press Stop."})
                return

            self.send_response(200)
            self.send_header("Content-Type", "text/event-stream; charset=utf-8")
            self.send_header("Cache-Control", "no-cache, no-store")
            self.send_header("X-Accel-Buffering", "no")
            self.send_header("Connection", "close")
            self._send_security_headers()
            self.end_headers()
            self.close_connection = True
            events = state.engine.stream_turn(message)
            try:
                for event in events:
                    line = json.dumps(event.to_dict(), ensure_ascii=False, separators=(",", ":"))
                    try:
                        self.wfile.write(f"data: {line}\n\n".encode("utf-8"))
                        self.wfile.flush()
                    except (BrokenPipeError, ConnectionResetError, ConnectionAbortedError):
                        state.engine.cancel_current()
                        break
            except (BrokenPipeError, ConnectionResetError, ConnectionAbortedError):
                state.engine.cancel_current()
            finally:
                try:
                    events.close()
                except Exception:
                    pass
                state.chat_lock.release()

    return Handler


class XyldaraHTTPServer(ThreadingHTTPServer):
    daemon_threads = True
    allow_reuse_address = True


def create_server(
    engine: Engine,
    config: AppConfig,
    *,
    host: str | None = None,
    port: int | None = None,
    router: ModelRouter | None = None,
    extra_origins: Iterable[str] = (),
) -> tuple[XyldaraHTTPServer, WebState]:
    bind_host = host or config.web.host
    bind_port = int(port if port is not None else config.web.port)
    provisional = WebState(
        engine, config, router=router, host=bind_host, port=bind_port, extra_origins=extra_origins
    )
    server = XyldaraHTTPServer((bind_host, bind_port), make_handler(provisional))
    provisional.port = int(server.server_address[1])
    server.state = provisional  # type: ignore[attr-defined]
    return server, provisional


def run_web(config: AppConfig) -> int:
    try:
        engine = create_engine(config, approval_callback=None)
    except XyldaraAIError as exc:
        print(f"xyai: {exc}", flush=True)
        return 1
    server, state = create_server(engine, config)
    host, port = state.host, state.port
    display_host = "127.0.0.1" if host in ("0.0.0.0", "::") else host
    print(banner())
    print(f"Web interface: http://{display_host}:{port}", flush=True)
    print(
        f"Provider: {engine.provider_name} · Model: {engine._model_label()} · Mode: {config.mode}",
        flush=True,
    )
    print("Press Ctrl+C to stop.", flush=True)
    try:
        server.serve_forever(poll_interval=0.2)
    except KeyboardInterrupt:
        print("\nStopping Xyldara AI web interface.", flush=True)
    finally:
        server.shutdown()
        server.server_close()
        state.shutdown_provider()
    return 0


__all__ = ["WebState", "XyldaraHTTPServer", "create_server", "run_web", "PRODUCT_NAME"]
