# SPDX-License-Identifier: LicenseRef-XyldaraAI-Proprietary
"""Ollama HTTP provider (local inference)."""
from __future__ import annotations

import http.client
import json
import socket
import time
import urllib.error
import urllib.request
from collections.abc import Iterator
from typing import Any
from urllib.parse import urlsplit

from ..errors import ProviderError, ProviderProtocolError, ProviderTimeout, ProviderUnavailable
from ..types import (
    ChatMessage,
    ModelInfo,
    ProviderHealth,
    StreamChunk,
    ToolCallFragment,
)
from .base import Provider


class OllamaProvider(Provider):
    name = "ollama"

    def __init__(
        self,
        *,
        base_url: str = "http://127.0.0.1:11434",
        model: str = "qwen2.5:0.5b",
        timeout: float = 120.0,
    ) -> None:
        parsed = urlsplit(base_url if "://" in base_url else f"http://{base_url}")
        if parsed.scheme not in ("http", "https") or not parsed.hostname:
            raise ProviderError(f"Invalid Ollama URL: {base_url!r}")
        self.scheme = parsed.scheme
        self.host = parsed.hostname
        self.port = parsed.port or (443 if parsed.scheme == "https" else 80)
        self.base_path = parsed.path.rstrip("/")
        self.base_url = base_url.rstrip("/")
        self.model = model
        self.timeout = timeout

    def _connection(self, timeout: float) -> http.client.HTTPConnection:
        if self.scheme == "https":
            return http.client.HTTPSConnection(self.host, self.port, timeout=timeout)
        return http.client.HTTPConnection(self.host, self.port, timeout=timeout)

    def _get_json(self, path: str, timeout: float = 10.0) -> dict[str, Any]:
        url = self.base_url + path
        try:
            with urllib.request.urlopen(url, timeout=timeout) as response:
                raw = response.read()
        except urllib.error.HTTPError as exc:
            body = exc.read(2048).decode("utf-8", "replace").strip()
            raise ProviderError(f"Ollama HTTP {exc.code}: {body[:240]}") from exc
        except (urllib.error.URLError, socket.timeout, TimeoutError, ConnectionError, OSError) as exc:
            raise ProviderUnavailable(f"Ollama unreachable at {self.base_url}: {exc}") from exc
        try:
            parsed = json.loads(raw.decode("utf-8", "replace"))
        except json.JSONDecodeError as exc:
            raise ProviderProtocolError("Ollama returned invalid JSON") from exc
        if not isinstance(parsed, dict):
            raise ProviderProtocolError("Ollama returned JSON that is not an object")
        return parsed

    def list_models(self) -> list[ModelInfo]:
        payload = self._get_json("/api/tags")
        models: list[ModelInfo] = []
        for entry in payload.get("models", []):
            if not isinstance(entry, dict) or not entry.get("name"):
                continue
            models.append(
                ModelInfo(
                    id=str(entry["name"]),
                    name=str(entry["name"]),
                    source="ollama",
                    size_bytes=entry.get("size") if isinstance(entry.get("size"), int) else None,
                    quantization=(
                        str(entry.get("details", {}).get("quantization_level"))
                        if isinstance(entry.get("details"), dict)
                        and entry["details"].get("quantization_level")
                        else None
                    ),
                )
            )
        return models

    def health(self) -> ProviderHealth:
        try:
            models = self.list_models()
        except ProviderError as exc:
            return ProviderHealth(ok=False, detail=str(exc), provider=self.name)
        names = [m.id for m in models]
        if self.model not in names and models:
            return ProviderHealth(
                ok=False,
                detail=f"model {self.model!r} not found; available: {', '.join(names[:5])}",
                provider=self.name,
            )
        return ProviderHealth(ok=True, detail="ok", provider=self.name, model=self.model)

    def ensure_available(self) -> None:
        health = self.health()
        if not health.ok:
            raise ProviderUnavailable(f"Ollama is not ready: {health.detail}")

    def _ollama_messages(self, messages: list[ChatMessage]) -> list[dict[str, Any]]:
        output: list[dict[str, Any]] = []
        for message in messages:
            entry: dict[str, Any] = {"role": message.role, "content": message.content or ""}
            if message.role == "assistant" and message.tool_calls:
                calls = []
                for call in message.tool_calls:
                    function = call.get("function", {}) if isinstance(call, dict) else {}
                    arguments = function.get("arguments", {})
                    if isinstance(arguments, str):
                        try:
                            arguments = json.loads(arguments)
                        except json.JSONDecodeError:
                            arguments = {}
                    calls.append(
                        {
                            "function": {
                                "name": function.get("name", ""),
                                "arguments": arguments if isinstance(arguments, dict) else {},
                            }
                        }
                    )
                entry["tool_calls"] = calls
            if message.role == "tool" and message.name:
                entry["tool_name"] = message.name
            output.append(entry)
        return output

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
            "model": self.model,
            "messages": self._ollama_messages(messages),
            "stream": True,
            "options": {"temperature": temperature, "num_predict": max_tokens},
        }
        if tools:
            payload["tools"] = tools
        if response_format:
            payload["format"] = "json" if response_format.get("type") == "json_object" else response_format

        last_error: Exception | None = None
        connection: http.client.HTTPConnection | None = None
        response: http.client.HTTPResponse | None = None
        for attempt in range(2):
            try:
                connection = self._connection(request_timeout)
                connection.request(
                    "POST",
                    self.base_path + "/api/chat",
                    body=json.dumps(payload).encode("utf-8"),
                    headers={"Content-Type": "application/json", "Accept": "application/x-ndjson"},
                )
                response = connection.getresponse()
                if response.status != 200:
                    raw = response.read(4096).decode("utf-8", "replace").strip()
                    connection.close()
                    connection = None
                    raise ProviderError(f"Ollama HTTP {response.status}: {raw[:300]}")
                break
            except ProviderError as exc:
                last_error = exc
                message = str(exc)
                if attempt == 0 and ("HTTP 429" in message or "HTTP 5" in message):
                    time.sleep(0.25)
                    continue
                raise
            except (socket.timeout, TimeoutError) as exc:
                raise ProviderTimeout(f"Ollama request timed out after {request_timeout}s") from exc
            except (ConnectionError, OSError) as exc:
                last_error = ProviderUnavailable(f"Ollama unreachable at {self.base_url}: {exc}")
                if attempt == 0:
                    time.sleep(0.25)
                    continue
                raise last_error
        if connection is None or response is None:
            raise last_error or ProviderUnavailable("Ollama stream could not start")

        tool_count = 0
        try:
            while True:
                raw_line = response.readline()
                if not raw_line:
                    break
                line = raw_line.decode("utf-8", "replace").strip()
                if not line:
                    continue
                try:
                    event = json.loads(line)
                except json.JSONDecodeError as exc:
                    raise ProviderProtocolError("Ollama sent an invalid stream event") from exc
                if not isinstance(event, dict):
                    continue
                if event.get("error"):
                    raise ProviderError(f"Ollama error: {event['error']}")
                message = event.get("message") if isinstance(event.get("message"), dict) else {}
                content = str(message.get("content") or "")
                fragments: list[ToolCallFragment] = []
                raw_calls = message.get("tool_calls")
                if isinstance(raw_calls, list):
                    for call in raw_calls:
                        if not isinstance(call, dict):
                            continue
                        function = call.get("function") if isinstance(call.get("function"), dict) else {}
                        arguments = function.get("arguments", {})
                        if isinstance(arguments, dict):
                            arguments_text = json.dumps(arguments)
                        else:
                            arguments_text = str(arguments)
                        fragments.append(
                            ToolCallFragment(
                                index=tool_count,
                                id=str(call.get("id") or f"ollama_call_{tool_count}"),
                                name=str(function.get("name") or ""),
                                arguments_fragment=arguments_text,
                            )
                        )
                        tool_count += 1
                done = bool(event.get("done"))
                finish_reason = None
                if done:
                    finish_reason = "tool_calls" if tool_count else "stop"
                usage = None
                if done and (event.get("prompt_eval_count") is not None or event.get("eval_count") is not None):
                    prompt_tokens = int(event.get("prompt_eval_count") or 0)
                    completion_tokens = int(event.get("eval_count") or 0)
                    usage = {
                        "prompt_tokens": prompt_tokens,
                        "completion_tokens": completion_tokens,
                        "total_tokens": prompt_tokens + completion_tokens,
                    }
                if content or fragments or finish_reason:
                    yield StreamChunk(
                        content=content,
                        tool_calls=fragments,
                        finish_reason=finish_reason,
                        usage=usage,
                        model=self.model,
                    )
        except (socket.timeout, TimeoutError) as exc:
            raise ProviderTimeout("Ollama stream timed out") from exc
        except (ConnectionError, OSError) as exc:
            raise ProviderUnavailable(f"Ollama stream disconnected: {exc}") from exc
        finally:
            try:
                connection.close()
            except OSError:
                pass
