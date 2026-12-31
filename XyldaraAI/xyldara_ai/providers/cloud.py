# SPDX-License-Identifier: LicenseRef-XyldaraAI-Proprietary
"""Opt-in OpenAI-compatible cloud provider.

Cloud use requires ``cloud.enabled = true``, a configured model, and an API key
read from the environment variable named by ``cloud.api_key_env``. The key is
never written to config, logs, or error messages.
"""
from __future__ import annotations

import http.client
import json
import os
import socket
import time
import urllib.error
import urllib.request
from collections.abc import Iterator
from typing import Any
from urllib.parse import urlsplit

from ..errors import (
    ProviderError,
    ProviderProtocolError,
    ProviderTimeout,
    ProviderUnavailable,
)
from ..types import (
    ChatMessage,
    ModelInfo,
    ProviderHealth,
    StreamChunk,
    ToolCallFragment,
)
from .base import Provider

_MAX_RETRY_DELAY = 5.0


class _CloudHttpError(ProviderError):
    def __init__(self, status: int, message: str, retry_after: float | None = None) -> None:
        super().__init__(message)
        self.status = status
        self.retry_after = retry_after


def _redact(text: str, secret: str | None) -> str:
    if secret and len(secret) >= 6:
        return text.replace(secret, "[REDACTED]")
    return text


def _short_error_body(raw: bytes, secret: str | None = None, limit: int = 300) -> str:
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
    text = " ".join(_redact(text, secret).split())
    return text[:limit]


def _parse_retry_after(value: str | None) -> float | None:
    if value is None:
        return None
    try:
        return max(0.0, float(value.strip()))
    except (TypeError, ValueError):
        return None


def _is_retryable(exc: Exception) -> bool:
    if isinstance(exc, (ProviderUnavailable, ProviderTimeout)):
        return True
    if isinstance(exc, _CloudHttpError):
        return exc.status == 429 or 500 <= exc.status <= 599
    return False


class CloudProvider(Provider):
    """OpenAI-compatible ``/models`` and ``/chat/completions`` client."""

    name = "cloud"

    def __init__(
        self,
        *,
        base_url: str,
        model: str,
        api_key_env: str = "XYLDARA_AI_CLOUD_API_KEY",
        api_key: str | None = None,
        timeout: float = 120.0,
        max_retries: int = 2,
        backoff_base: float = 0.25,
    ) -> None:
        parsed = urlsplit(base_url if "://" in base_url else f"https://{base_url}")
        if parsed.scheme not in ("http", "https") or not parsed.hostname:
            raise ProviderError(f"Invalid cloud base URL: {base_url!r}")
        if parsed.username or parsed.password:
            raise ProviderError("Cloud base URL must not contain credentials; use cloud.api_key_env")
        self.scheme = parsed.scheme
        self.host = parsed.hostname
        self.port = parsed.port or (443 if self.scheme == "https" else 80)
        self.base_path = parsed.path.rstrip("/")
        self.base_url = base_url.rstrip("/")
        self.model = model
        self.api_key_env = api_key_env
        self._explicit_key = api_key or None
        self.timeout = float(timeout)
        self.max_retries = max(0, int(max_retries))
        self.backoff_base = max(0.0, float(backoff_base))

    # ------------------------------------------------------------------ keys
    @property
    def api_key(self) -> str | None:
        if self._explicit_key:
            return self._explicit_key
        return os.environ.get(self.api_key_env) or None

    def _headers(self, *, stream: bool = False, json_body: bool = True) -> dict[str, str]:
        headers = {"Accept": "text/event-stream" if stream else "application/json"}
        if json_body:
            headers["Content-Type"] = "application/json"
        key = self.api_key
        if key:
            headers["Authorization"] = f"Bearer {key}"
        return headers

    def _url(self, path: str) -> str:
        return f"{self.base_url}{path}"

    def _connection(self, timeout: float) -> http.client.HTTPConnection:
        if self.scheme == "https":
            return http.client.HTTPSConnection(self.host, self.port, timeout=timeout)
        return http.client.HTTPConnection(self.host, self.port, timeout=timeout)

    # --------------------------------------------------------------- retries
    def _wait(self, attempt: int, exc: Exception) -> None:
        delay = min(self.backoff_base * (2**attempt), _MAX_RETRY_DELAY)
        if isinstance(exc, _CloudHttpError) and exc.retry_after is not None:
            delay = min(exc.retry_after, _MAX_RETRY_DELAY)
        if delay > 0:
            time.sleep(delay)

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
            self._url(path),
            data=data,
            method=method,
            headers=self._headers(json_body=payload is not None),
        )
        request_timeout = float(timeout or self.timeout)
        try:
            with urllib.request.urlopen(request, timeout=request_timeout) as response:
                raw = response.read()
        except urllib.error.HTTPError as exc:
            retry_after = _parse_retry_after(exc.headers.get("Retry-After") if exc.headers else None)
            body = _short_error_body(exc.read(4096), self.api_key)
            raise _CloudHttpError(exc.code, f"cloud HTTP {exc.code}: {body}", retry_after) from exc
        except (socket.timeout, TimeoutError) as exc:
            raise ProviderTimeout(f"cloud request timed out after {request_timeout}s") from exc
        except (urllib.error.URLError, ConnectionError, OSError) as exc:
            reason = getattr(exc, "reason", exc)
            raise ProviderUnavailable(
                f"cloud endpoint unreachable at {self.base_url}: {_redact(str(reason), self.api_key)}"
            ) from exc
        try:
            parsed = json.loads(raw.decode("utf-8", "replace"))
        except json.JSONDecodeError as exc:
            raise ProviderProtocolError("cloud endpoint returned invalid JSON") from exc
        if not isinstance(parsed, dict):
            raise ProviderProtocolError("cloud endpoint returned JSON that is not an object")
        if parsed.get("error"):
            raise ProviderError(f"cloud error: {_short_error_body(raw, self.api_key)}")
        return parsed

    def _request_json(
        self,
        method: str,
        path: str,
        payload: dict[str, Any] | None = None,
        *,
        timeout: float | None = None,
    ) -> dict[str, Any]:
        last_error: ProviderError | None = None
        for attempt in range(self.max_retries + 1):
            try:
                return self._http_json(method, path, payload, timeout=timeout)
            except ProviderError as exc:
                last_error = exc
                if attempt < self.max_retries and _is_retryable(exc):
                    self._wait(attempt, exc)
                    continue
                raise
        raise last_error or ProviderError("cloud request failed")

    # ----------------------------------------------------------- provider API
    def ensure_available(self) -> None:
        health = self.health()
        if not health.ok:
            raise ProviderUnavailable(f"Cloud provider is not ready: {health.detail}")

    def health(self) -> ProviderHealth:
        if not self.api_key:
            return ProviderHealth(
                ok=False,
                detail=f"API key is not set in {self.api_key_env}",
                provider=self.name,
            )
        if not self.model:
            return ProviderHealth(ok=False, detail="cloud model is not configured", provider=self.name)
        try:
            models = self.list_models()
        except ProviderError as exc:
            return ProviderHealth(ok=False, detail=str(exc), provider=self.name)
        ids = [m.id for m in models]
        if ids and self.model not in ids:
            return ProviderHealth(
                ok=False,
                detail=f"model {self.model!r} not listed; available: {', '.join(ids[:5])}",
                provider=self.name,
            )
        return ProviderHealth(ok=True, detail="ok", provider=self.name, model=self.model)

    def list_models(self) -> list[ModelInfo]:
        payload = self._request_json("GET", "/models", timeout=min(self.timeout, 15.0))
        models: list[ModelInfo] = []
        data = payload.get("data")
        if isinstance(data, list):
            for entry in data:
                if not isinstance(entry, dict):
                    continue
                model_id = str(entry.get("id") or "")
                if not model_id:
                    continue
                models.append(
                    ModelInfo(
                        id=model_id,
                        name=str(entry.get("name") or model_id),
                        source="cloud",
                    )
                )
        return models

    def _path(self, suffix: str) -> str:
        return f"{self.base_path}{suffix}"

    def _open_stream(
        self,
        payload: dict[str, Any],
        timeout: float,
    ) -> tuple[http.client.HTTPConnection, http.client.HTTPResponse]:
        connection = self._connection(timeout)
        body = json.dumps(payload).encode("utf-8")
        try:
            connection.request("POST", self._path("/chat/completions"), body=body, headers=self._headers(stream=True))
            response = connection.getresponse()
        except (socket.timeout, TimeoutError) as exc:
            connection.close()
            raise ProviderTimeout(f"cloud request timed out after {timeout}s") from exc
        except (OSError, http.client.HTTPException) as exc:
            connection.close()
            raise ProviderUnavailable(
                f"cloud endpoint unreachable at {self.base_url}: {_redact(str(exc), self.api_key)}"
            ) from exc
        if response.status != 200:
            raw = response.read(4096)
            retry_after = _parse_retry_after(response.getheader("Retry-After"))
            connection.close()
            raise _CloudHttpError(
                response.status,
                f"cloud HTTP {response.status}: {_short_error_body(raw, self.api_key)}",
                retry_after,
            )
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
        if not self.api_key:
            raise ProviderUnavailable(f"cloud API key is not set in {self.api_key_env}")
        if not self.model:
            raise ProviderUnavailable("cloud model is not configured")
        request_timeout = float(timeout or self.timeout)
        payload: dict[str, Any] = {
            "model": self.model,
            "messages": [message.to_api() for message in messages],
            "stream": True,
            "stream_options": {"include_usage": True},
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
        last_error: ProviderError | None = None
        for attempt in range(self.max_retries + 1):
            try:
                connection, response = self._open_stream(payload, request_timeout)
                break
            except ProviderError as exc:
                last_error = exc
                connection = None
                if attempt < self.max_retries and _is_retryable(exc):
                    self._wait(attempt, exc)
                    continue
                raise
        if response is None or connection is None:
            raise last_error or ProviderUnavailable("cloud stream could not start")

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
                    chunk = json.loads(data)
                except json.JSONDecodeError as exc:
                    raise ProviderProtocolError("cloud endpoint sent an invalid stream event") from exc
                if not isinstance(chunk, dict):
                    continue
                if chunk.get("error"):
                    raw = json.dumps(chunk).encode("utf-8")
                    raise ProviderError(f"cloud stream error: {_short_error_body(raw, self.api_key)}")
                model = chunk.get("model") or self.model
                usage = chunk.get("usage") if isinstance(chunk.get("usage"), dict) else None
                choices = chunk.get("choices")
                if not isinstance(choices, list) or not choices:
                    if usage:
                        yield StreamChunk(usage=usage, model=str(model))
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
                        content=str(content) if isinstance(content, str) else "",
                        tool_calls=fragments,
                        finish_reason=str(finish_reason) if finish_reason else None,
                        usage=usage,
                        model=str(model) if model else None,
                    )
        except (socket.timeout, TimeoutError) as exc:
            raise ProviderTimeout("cloud stream timed out") from exc
        except ProviderError:
            raise
        except (ConnectionError, OSError, http.client.HTTPException) as exc:
            raise ProviderUnavailable(
                f"cloud stream disconnected: {_redact(str(exc), self.api_key)}"
            ) from exc
        finally:
            try:
                connection.close()
            except OSError:
                pass


def cloud_provider_from_config(config: Any) -> CloudProvider:
    cloud = config.cloud
    return CloudProvider(
        base_url=cloud.base_url,
        model=cloud.model,
        api_key_env=cloud.api_key_env,
        timeout=cloud.request_timeout,
        max_retries=cloud.max_retries,
    )
