# SPDX-License-Identifier: LicenseRef-XyldaraAI-Proprietary
"""Provider interface and shared streaming helpers."""
from __future__ import annotations

import json
import time
from abc import ABC, abstractmethod
from collections.abc import Iterator
from typing import Any

from ..types import (
    ChatMessage,
    ModelInfo,
    ProviderHealth,
    ProviderReply,
    StreamChunk,
    ToolCall,
    ToolCallFragment,
    Usage,
)


class ToolCallAccumulator:
    """Rebuild complete tool calls from streamed argument fragments."""

    def __init__(self) -> None:
        self._calls: dict[int, dict[str, Any]] = {}

    def add(self, fragments: list[ToolCallFragment]) -> None:
        for fragment in fragments:
            entry = self._calls.setdefault(
                fragment.index,
                {"id": None, "name": "", "arguments": []},
            )
            if fragment.id:
                entry["id"] = fragment.id
            if fragment.name:
                entry["name"] += fragment.name
            if fragment.arguments_fragment:
                entry["arguments"].append(fragment.arguments_fragment)

    def __bool__(self) -> bool:
        return bool(self._calls)

    def finalize(self) -> list[ToolCall]:
        calls: list[ToolCall] = []
        for index in sorted(self._calls):
            entry = self._calls[index]
            raw = "".join(entry["arguments"]).strip()
            arguments: dict[str, Any] = {}
            valid = True
            if raw:
                try:
                    parsed = json.loads(raw)
                except json.JSONDecodeError:
                    valid = False
                else:
                    if isinstance(parsed, dict):
                        arguments = parsed
                    else:
                        valid = False
            calls.append(
                ToolCall(
                    id=str(entry["id"] or f"call_{index}"),
                    name=str(entry["name"] or ""),
                    arguments=arguments,
                    raw_arguments=raw,
                    arguments_valid=valid,
                )
            )
        return calls


class Provider(ABC):
    name = "provider"

    def ensure_available(self) -> None:
        """Prepare external resources if this provider owns them."""

    @abstractmethod
    def health(self) -> ProviderHealth:
        raise NotImplementedError

    @abstractmethod
    def list_models(self) -> list[ModelInfo]:
        raise NotImplementedError

    @abstractmethod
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
        raise NotImplementedError

    def chat(
        self,
        messages: list[ChatMessage],
        *,
        tools: list[dict[str, Any]] | None = None,
        temperature: float = 0.25,
        max_tokens: int = 384,
        timeout: float | None = None,
        response_format: dict[str, Any] | None = None,
    ) -> ProviderReply:
        started = time.perf_counter()
        text_parts: list[str] = []
        accumulator = ToolCallAccumulator()
        finish_reason: str | None = None
        usage = Usage()
        model = ""
        for chunk in self.stream_chat(
            messages,
            tools=tools,
            temperature=temperature,
            max_tokens=max_tokens,
            timeout=timeout,
            response_format=response_format,
        ):
            if chunk.content:
                text_parts.append(chunk.content)
            if chunk.tool_calls:
                accumulator.add(chunk.tool_calls)
            if chunk.finish_reason:
                finish_reason = chunk.finish_reason
            if chunk.usage:
                usage = Usage.from_dict(chunk.usage)
            if chunk.model:
                model = chunk.model
        return ProviderReply(
            text="".join(text_parts),
            model=model or self.name,
            tool_calls=accumulator.finalize(),
            finish_reason=finish_reason,
            usage=usage,
            latency_ms=(time.perf_counter() - started) * 1000.0,
        )
