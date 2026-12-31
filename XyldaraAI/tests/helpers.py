# SPDX-License-Identifier: LicenseRef-XyldaraAI-Proprietary
"""Shared test helpers: fake providers and app config builders."""
from __future__ import annotations

import json
from collections.abc import Iterator
from pathlib import Path
from typing import Any

from xyldara_ai.config import AppConfig, load_config
from xyldara_ai.errors import ProviderUnavailable
from xyldara_ai.providers.base import Provider
from xyldara_ai.types import (
    ChatMessage,
    ModelInfo,
    ProviderHealth,
    StreamChunk,
    ToolCallFragment,
)


def make_config(tmp_path: str | Path, **overrides: Any) -> AppConfig:
    return load_config(env={"XYLDARA_AI_CACHE_DIR": str(tmp_path)}, overrides=overrides or None)


def text_chunks(text: str, parts: int = 2) -> list[StreamChunk]:
    if not text:
        return [StreamChunk(content="", finish_reason="stop", model="fake-model")]
    if parts <= 1 or len(text) < parts:
        return [StreamChunk(content=text, finish_reason="stop", model="fake-model")]
    size = max(1, len(text) // parts)
    chunks: list[StreamChunk] = []
    for index in range(0, len(text), size):
        chunks.append(StreamChunk(content=text[index : index + size], model="fake-model"))
    chunks.append(StreamChunk(content="", finish_reason="stop", model="fake-model"))
    return chunks


def tool_call_chunks(
    calls: list[tuple[str, str, dict[str, Any]]],
    *,
    streamed: bool = True,
) -> list[StreamChunk]:
    """Build tool-call chunks. Each call is (id, name, arguments)."""
    chunks: list[StreamChunk] = []
    for index, (call_id, name, arguments) in enumerate(calls):
        raw = json.dumps(arguments)
        if streamed and len(raw) > 2:
            first, rest = raw[: len(raw) // 2], raw[len(raw) // 2 :]
            chunks.append(
                StreamChunk(
                    tool_calls=[
                        ToolCallFragment(index=index, id=call_id, name=name, arguments_fragment=first)
                    ],
                    model="fake-model",
                )
            )
            chunks.append(
                StreamChunk(
                    tool_calls=[ToolCallFragment(index=index, arguments_fragment=rest)],
                    model="fake-model",
                )
            )
        else:
            chunks.append(
                StreamChunk(
                    tool_calls=[
                        ToolCallFragment(index=index, id=call_id, name=name, arguments_fragment=raw)
                    ],
                    model="fake-model",
                )
            )
    chunks.append(StreamChunk(finish_reason="tool_calls", model="fake-model"))
    return chunks


class FakeProvider(Provider):
    name = "fake"

    def __init__(self, scripts: list[list[StreamChunk]] | None = None, *, healthy: bool = True):
        self.scripts = list(scripts or [])
        self.healthy = healthy
        self.requests: list[dict[str, Any]] = []
        self.model = "fake-model"
        self.ensure_calls = 0

    def queue(self, chunks: list[StreamChunk]) -> None:
        self.scripts.append(chunks)

    def queue_text(self, text: str, parts: int = 2) -> None:
        self.scripts.append(text_chunks(text, parts))

    def ensure_available(self) -> None:
        self.ensure_calls += 1
        if not self.healthy:
            raise ProviderUnavailable("fake provider is not available")

    def health(self) -> ProviderHealth:
        return ProviderHealth(
            ok=self.healthy,
            detail="ok" if self.healthy else "unavailable",
            provider=self.name,
            model=self.model if self.healthy else None,
        )

    def list_models(self) -> list[ModelInfo]:
        return [ModelInfo(id=self.model, name=self.model, source=self.name)]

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
        self.requests.append(
            {
                "messages": list(messages),
                "tools": tools,
                "temperature": temperature,
                "max_tokens": max_tokens,
                "timeout": timeout,
                "response_format": response_format,
            }
        )
        if not self.scripts:
            yield from text_chunks("Default fake reply.")
            return
        script = self.scripts.pop(0)
        for item in script:
            if isinstance(item, Exception):
                raise item
            yield item
