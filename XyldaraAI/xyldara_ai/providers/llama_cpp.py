# SPDX-License-Identifier: LicenseRef-XyldaraAI-Proprietary
"""llama.cpp server provider and managed local server launcher."""
from __future__ import annotations

import atexit
import http.client
import json
import os
import socket
import subprocess
import time
import urllib.error
import urllib.request
from collections.abc import Iterator
from pathlib import Path
from typing import Any

from ..errors import ProviderError, ProviderProtocolError, ProviderTimeout, ProviderUnavailable
from ..types import (
    ChatMessage,
    ModelInfo,
    ProviderHealth,
    StreamChunk,
    ToolCallFragment,
)
from .base import Provider


def _short_error_body(raw: bytes, limit: int = 300) -> str:
    text = raw.decode("utf-8", "replace").strip()
    try:
        parsed = json.loads(text)
        if isinstance(parsed, dict):
            err = parsed.get("error")
            if isinstance(err, dict):
                text = str(err.get("message") or err.get("code") or text)
            elif err:
                text = str(err)
    except json.JSONDecodeError:
        pass
    text = " ".join(text.split())
    return text[:limit]


def _is_retryable(exc: Exception) -> bool:
    if isinstance(exc, (ProviderUnavailable, ProviderTimeout)):
        return True
    if isinstance(exc, ProviderError):
        message = str(exc)
        return "HTTP 429" in message or "HTTP 5" in message
    return False


def _probe_health(host: str, port: int, timeout: float = 1.5) -> tuple[bool, str]:
    url = f"http://{host}:{port}/health"
    try:
        with urllib.request.urlopen(url, timeout=timeout) as response:
            raw = response.read(2048)
            try:
                payload = json.loads(raw.decode("utf-8", "replace"))
            except json.JSONDecodeError:
                payload = {}
            status = str(payload.get("status", "ok")).lower()
            if status in ("ok", "no slot available"):
                return True, "ok"
            return False, status or "not ready"
    except urllib.error.HTTPError as exc:
        return False, f"HTTP {exc.code}"
    except (urllib.error.URLError, TimeoutError, socket.timeout, ConnectionError, OSError) as exc:
        return False, str(getattr(exc, "reason", exc))


class LlamaServerManager:
    """Starts a local llama-server only when needed and only on localhost."""

    def __init__(
        self,
        *,
        runtime: Path,
        model: Path | None,
        cache_dir: Path,
        host: str = "127.0.0.1",
        port: int = 18081,
        context_size: int = 2048,
        threads: int = 2,
        startup_timeout: float = 90.0,
        managed: bool = True,
    ) -> None:
        self.runtime = Path(runtime)
        self.model = Path(model) if model is not None else None
        self.cache_dir = Path(cache_dir)
        self.host = host
        self.port = port
        self.context_size = context_size
        self.threads = threads
        self.startup_timeout = startup_timeout
        self.managed = managed
        self.log_path = self.cache_dir / "llama-server.log"
        self._process: subprocess.Popen[bytes] | None = None
        self._log_handle = None
        self._atexit_registered = False

    def build_command(self) -> list[str]:
        if not self.runtime.is_file() or not os.access(self.runtime, os.X_OK):
            raise ProviderUnavailable(
                f"llama.cpp runtime not found at {self.runtime}. "
                "Run XyldaraAI/scripts/setup-local-ai.sh or set XYLDARA_AI_RUNTIME."
            )
        if self.model is None or not self.model.is_file():
            raise ProviderUnavailable(
                "Local GGUF model not found. "
                "Run XyldaraAI/scripts/setup-local-ai.sh or set XYLDARA_AI_MODEL."
            )
        if self.host not in ("127.0.0.1", "localhost", "::1"):
            raise ProviderUnavailable(
                "Xyldara AI only launches llama-server on a loopback address."
            )
        return [
            str(self.runtime),
            "-m",
            str(self.model),
            "--host",
            self.host,
            "--port",
            str(self.port),
            "-c",
            str(self.context_size),
            "-t",
            str(self.threads),
            "-np",
            "1",
            "--no-webui",
            "-a",
            "xyldara-local",
        ]

    def _environment(self) -> dict[str, str]:
        env = os.environ.copy()
        runtime_dir = str(self.runtime.parent)
        existing = env.get("LD_LIBRARY_PATH", "")
        env["LD_LIBRARY_PATH"] = runtime_dir + ((":" + existing) if existing else "")
        env.setdefault("LLAMA_ARG_LOG_COLORS", "0")
        return env

    def runtime_version(self) -> str | None:
        if not self.runtime.is_file():
            return None
        try:
            result = subprocess.run(
                [str(self.runtime), "--version"],
                capture_output=True,
                text=True,
                timeout=10,
                env=self._environment(),
                check=False,
            )
        except (OSError, subprocess.SubprocessError):
            return None
        output = (result.stdout or "") + "\n" + (result.stderr or "")
        for line in output.splitlines():
            if line.strip():
                return line.strip()[:160]
        return None

    def tail_log(self, max_chars: int = 1600) -> str:
        try:
            text = self.log_path.read_text(encoding="utf-8", errors="replace")
        except OSError:
            return ""
        return text[-max_chars:].strip()

    def health(self) -> bool:
        return _probe_health(self.host, self.port, timeout=1.2)[0]

    def ensure_running(self) -> bool:
        """Return True if this call started a server, False if one was ready."""
        if self.health():
            return False
        if not self.managed:
            raise ProviderUnavailable(
                f"llama.cpp server is not reachable at http://{self.host}:{self.port} "
                "and managed startup is disabled. Start llama-server yourself or run "
                "with XYLDARA_AI_LLAMA_MANAGED=1."
            )
        command = self.build_command()
        self.cache_dir.mkdir(parents=True, exist_ok=True)
        self._log_handle = open(self.log_path, "ab", buffering=0)
        header = f"\n--- Xyldara AI starting llama-server on {self.host}:{self.port} ---\n".encode()
        self._log_handle.write(header)
        try:
            self._process = subprocess.Popen(
                command,
                stdin=subprocess.DEVNULL,
                stdout=self._log_handle,
                stderr=subprocess.STDOUT,
                cwd=str(self.runtime.parent),
                env=self._environment(),
                start_new_session=True,
            )
        except OSError as exc:
            self._close_log()
            raise ProviderUnavailable(f"Could not start llama-server: {exc}") from exc

        if not self._atexit_registered:
            atexit.register(self.shutdown)
            self._atexit_registered = True

        deadline = time.monotonic() + self.startup_timeout
        while time.monotonic() < deadline:
            if self.health():
                return True
            if self._process.poll() is not None:
                code = self._process.returncode
                tail = self.tail_log()
                self.shutdown()
                raise ProviderUnavailable(
                    f"llama-server exited with code {code} during startup. Log tail: {tail}"
                )
            time.sleep(0.15)
        tail = self.tail_log()
        self.shutdown()
        raise ProviderTimeout(
            f"llama-server did not become ready in {self.startup_timeout:.0f}s. Log tail: {tail}"
        )

    def shutdown(self) -> None:
        process = self._process
        self._process = None
        if process is not None and process.poll() is None:
            process.terminate()
            try:
                process.wait(timeout=5)
            except subprocess.TimeoutExpired:
                process.kill()
                try:
                    process.wait(timeout=2)
                except subprocess.TimeoutExpired:
                    pass
        self._close_log()

    def _close_log(self) -> None:
        try:
            if self._log_handle is not None:
                self._log_handle.close()
        finally:
            self._log_handle = None


class LlamaCppProvider(Provider):
    name = "llama.cpp"

    def __init__(
        self,
        *,
        host: str = "127.0.0.1",
        port: int = 18081,
        model: str | None = None,
        timeout: float = 120.0,
        api_key: str | None = None,
        manager: LlamaServerManager | None = None,
    ) -> None:
        self.host = host
        self.port = port
        self.model = model
        self.timeout = timeout
        self.api_key = api_key or None
        self.manager = manager
        self._resolved_model: str | None = model

    @property
    def base_url(self) -> str:
        return f"http://{self.host}:{self.port}"

    def _headers(self, json_body: bool = True) -> dict[str, str]:
        headers = {"Accept": "application/json"}
        if json_body:
            headers["Content-Type"] = "application/json"
        if self.api_key:
            headers["Authorization"] = f"Bearer {self.api_key}"
        return headers

    def ensure_available(self) -> None:
        if self.manager is not None:
            self.manager.ensure_running()
        health = self.health()
        if not health.ok:
            raise ProviderUnavailable(
                f"llama.cpp server at {self.base_url} is not ready ({health.detail})."
            )

    def health(self) -> ProviderHealth:
        ok, detail = _probe_health(self.host, self.port)
        models: list[str] = []
        model: str | None = None
        if ok:
            try:
                model = self._effective_model()
                models = [model]
            except ProviderError:
                pass
        return ProviderHealth(ok=ok, detail=detail, provider=self.name, model=model)

    def _http_json(
        self,
        method: str,
        path: str,
        payload: dict[str, Any] | None = None,
        *,
        timeout: float | None = None,
    ) -> dict[str, Any]:
        data = json.dumps(payload).encode("utf-8") if payload is not None else None
        request = urllib.request.Request(
            self.base_url + path,
            data=data,
            method=method,
            headers=self._headers(json_body=payload is not None),
        )
        try:
            with urllib.request.urlopen(request, timeout=timeout or self.timeout) as response:
                raw = response.read()
        except urllib.error.HTTPError as exc:
            body = _short_error_body(exc.read(4096))
            raise ProviderError(f"llama.cpp HTTP {exc.code}: {body}") from exc
        except (socket.timeout, TimeoutError) as exc:
            raise ProviderTimeout(f"llama.cpp request timed out after {timeout or self.timeout}s") from exc
        except (urllib.error.URLError, ConnectionError, OSError) as exc:
            reason = getattr(exc, "reason", exc)
            raise ProviderUnavailable(f"llama.cpp server unreachable at {self.base_url}: {reason}") from exc
        try:
            parsed = json.loads(raw.decode("utf-8", "replace"))
        except json.JSONDecodeError as exc:
            raise ProviderProtocolError("llama.cpp returned invalid JSON") from exc
        if not isinstance(parsed, dict):
            raise ProviderProtocolError("llama.cpp returned JSON that is not an object")
        if parsed.get("error"):
            raise ProviderError(f"llama.cpp error: {_short_error_body(raw)}")
        return parsed

    def _request_with_retry(
        self,
        method: str,
        path: str,
        payload: dict[str, Any] | None = None,
        *,
        timeout: float | None = None,
    ) -> dict[str, Any]:
        last_error: Exception | None = None
        for attempt in range(2):
            try:
                return self._http_json(method, path, payload, timeout=timeout)
            except ProviderError as exc:
                last_error = exc
                if attempt == 0 and _is_retryable(exc):
                    time.sleep(0.25)
                    continue
                raise
        raise last_error or ProviderError("llama.cpp request failed")

    def list_models(self) -> list[ModelInfo]:
        payload = self._request_with_retry("GET", "/v1/models", timeout=min(self.timeout, 15.0))
        models: list[ModelInfo] = []
        data = payload.get("data")
        if isinstance(data, list):
            for entry in data:
                if not isinstance(entry, dict):
                    continue
                model_id = str(entry.get("id") or "")
                if not model_id:
                    continue
                meta = entry.get("meta") if isinstance(entry.get("meta"), dict) else {}
                models.append(
                    ModelInfo(
                        id=model_id,
                        name=Path(model_id).name if "/" in model_id or "\\" in model_id else model_id,
                        source="llama.cpp",
                        path=model_id if ("/" in model_id or "\\" in model_id) else None,
                        size_bytes=int(meta.get("size")) if isinstance(meta.get("size"), int) else None,
                        quantization=str(meta.get("ftype") or "") or None,
                    )
                )
            return models
        legacy = payload.get("models")
        if isinstance(legacy, list):
            for entry in legacy:
                if not isinstance(entry, dict):
                    continue
                model_id = str(entry.get("model") or entry.get("name") or "")
                if model_id:
                    models.append(ModelInfo(id=model_id, name=Path(model_id).name, source="llama.cpp"))
        return models

    def _effective_model(self) -> str:
        if self._resolved_model:
            return self._resolved_model
        try:
            models = self.list_models()
        except ProviderError:
            models = []
        if models:
            self._resolved_model = models[0].id
        else:
            self._resolved_model = self.model or "local"
        return self._resolved_model

    def _open_stream(
        self,
        payload: dict[str, Any],
        timeout: float,
    ) -> tuple[http.client.HTTPConnection, http.client.HTTPResponse]:
        connection = http.client.HTTPConnection(self.host, self.port, timeout=timeout)
        body = json.dumps(payload).encode("utf-8")
        try:
            connection.request("POST", "/v1/chat/completions", body=body, headers=self._headers(True))
            response = connection.getresponse()
        except (socket.timeout, TimeoutError) as exc:
            connection.close()
            raise ProviderTimeout(f"llama.cpp request timed out after {timeout}s") from exc
        except (ConnectionError, OSError) as exc:
            connection.close()
            raise ProviderUnavailable(f"llama.cpp server unreachable at {self.base_url}: {exc}") from exc
        if response.status != 200:
            raw = response.read(4096)
            connection.close()
            raise ProviderError(f"llama.cpp HTTP {response.status}: {_short_error_body(raw)}")
        return connection, response

    def stream_chat(
        self,
        messages: list[ChatMessage],
        *,
        tools: list[dict[str, Any]] | None = None,
        temperature: float = 0.25,
        max_tokens: int = 384,
        timeout: float | None = None,
        response_format: dict[str, Any] | None = None,
    ) -> Iterator[StreamChunk]:
        request_timeout = float(timeout or self.timeout)
        payload: dict[str, Any] = {
            "model": self._effective_model(),
            "messages": [message.to_api() for message in messages],
            "stream": True,
            "temperature": temperature,
            "max_tokens": max_tokens,
        }
        if tools:
            payload["tools"] = tools
            payload["tool_choice"] = "auto"
        if response_format:
            payload["response_format"] = response_format

        connection: http.client.HTTPConnection | None = None
        response: http.client.HTTPResponse | None = None
        last_error: Exception | None = None
        for attempt in range(2):
            try:
                connection, response = self._open_stream(payload, request_timeout)
                break
            except ProviderError as exc:
                last_error = exc
                connection = None
                if attempt == 0 and _is_retryable(exc):
                    time.sleep(0.25)
                    continue
                raise
        if response is None or connection is None:
            raise last_error or ProviderUnavailable("llama.cpp stream could not start")

        try:
            while True:
                raw_line = response.readline()
                if not raw_line:
                    break
                line = raw_line.decode("utf-8", "replace").strip()
                if not line or line.startswith(":"):
                    continue
                if not line.startswith("data:"):
                    continue
                data = line[5:].strip()
                if data == "[DONE]":
                    break
                try:
                    payload_chunk = json.loads(data)
                except json.JSONDecodeError as exc:
                    raise ProviderProtocolError("llama.cpp sent an invalid stream event") from exc
                if not isinstance(payload_chunk, dict):
                    continue
                if payload_chunk.get("error"):
                    raw = json.dumps(payload_chunk).encode()
                    raise ProviderError(f"llama.cpp stream error: {_short_error_body(raw)}")
                model = payload_chunk.get("model")
                usage = payload_chunk.get("usage") if isinstance(payload_chunk.get("usage"), dict) else None
                choices = payload_chunk.get("choices")
                if not isinstance(choices, list) or not choices:
                    if usage:
                        yield StreamChunk(usage=usage, model=model)
                    continue
                choice = choices[0] if isinstance(choices[0], dict) else {}
                delta = choice.get("delta") if isinstance(choice.get("delta"), dict) else {}
                content = delta.get("content")
                fragments: list[ToolCallFragment] = []
                raw_tool_calls = delta.get("tool_calls")
                if isinstance(raw_tool_calls, list):
                    for position, tool_call in enumerate(raw_tool_calls):
                        if not isinstance(tool_call, dict):
                            continue
                        function = tool_call.get("function") if isinstance(tool_call.get("function"), dict) else {}
                        fragments.append(
                            ToolCallFragment(
                                index=int(tool_call.get("index", position)),
                                id=str(tool_call["id"]) if tool_call.get("id") is not None else None,
                                name=str(function["name"]) if function.get("name") is not None else None,
                                arguments_fragment=(
                                    str(function["arguments"])
                                    if function.get("arguments") is not None
                                    else None
                                ),
                            )
                        )
                finish_reason = choice.get("finish_reason")
                if content or fragments or finish_reason or usage:
                    yield StreamChunk(
                        content=str(content) if content else "",
                        tool_calls=fragments,
                        finish_reason=str(finish_reason) if finish_reason else None,
                        usage=usage,
                        model=str(model) if model else None,
                    )
        except (socket.timeout, TimeoutError) as exc:
            raise ProviderTimeout("llama.cpp stream timed out") from exc
        except (ConnectionError, OSError) as exc:
            raise ProviderUnavailable(f"llama.cpp stream disconnected: {exc}") from exc
        finally:
            try:
                connection.close()
            except OSError:
                pass


def llama_provider_from_config(config: Any) -> tuple[LlamaCppProvider, LlamaServerManager]:
    """Build a provider and its managed server helper from AppConfig."""
    llama = config.llama_cpp
    model_path = config.model_path()
    manager = LlamaServerManager(
        runtime=llama.runtime,
        model=model_path,
        cache_dir=config.cache_dir,
        host=llama.host,
        port=llama.port,
        context_size=llama.context_size,
        threads=llama.threads,
        startup_timeout=llama.startup_timeout,
        managed=llama.managed,
    )
    api_key = os.environ.get(llama.api_key_env) if llama.api_key_env else None
    provider = LlamaCppProvider(
        host=llama.host,
        port=llama.port,
        model=None,
        timeout=llama.request_timeout,
        api_key=api_key,
        manager=manager,
    )
    return provider, manager
