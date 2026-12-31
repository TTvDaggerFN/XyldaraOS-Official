# SPDX-License-Identifier: LicenseRef-XyldaraAI-Proprietary
"""Shared data types for the Xyldara AI core."""
from __future__ import annotations

from dataclasses import dataclass, field
from typing import Any


@dataclass
class ChatMessage:
    role: str
    content: str = ""
    name: str | None = None
    tool_calls: list[dict[str, Any]] | None = None
    tool_call_id: str | None = None
    timestamp: float | None = None

    def to_api(self) -> dict[str, Any]:
        data: dict[str, Any] = {"role": self.role}
        if self.content is not None and (self.content != "" or self.role != "assistant" or not self.tool_calls):
            data["content"] = self.content
        elif self.tool_calls:
            data["content"] = None
        if self.name:
            data["name"] = self.name
        if self.tool_calls:
            data["tool_calls"] = self.tool_calls
        if self.tool_call_id:
            data["tool_call_id"] = self.tool_call_id
        return data

    @classmethod
    def from_dict(cls, raw: dict[str, Any]) -> "ChatMessage":
        return cls(
            role=str(raw.get("role", "user")),
            content=str(raw.get("content") or ""),
            name=raw.get("name"),
            tool_calls=raw.get("tool_calls"),
            tool_call_id=raw.get("tool_call_id"),
            timestamp=raw.get("timestamp"),
        )


@dataclass
class ToolCallFragment:
    index: int
    id: str | None = None
    name: str | None = None
    arguments_fragment: str | None = None


@dataclass
class ToolCall:
    id: str
    name: str
    arguments: dict[str, Any] = field(default_factory=dict)
    raw_arguments: str = ""
    arguments_valid: bool = True


@dataclass
class StreamChunk:
    content: str = ""
    tool_calls: list[ToolCallFragment] = field(default_factory=list)
    finish_reason: str | None = None
    usage: dict[str, int] | None = None
    model: str | None = None


@dataclass
class Usage:
    prompt_tokens: int | None = None
    completion_tokens: int | None = None
    total_tokens: int | None = None

    @classmethod
    def from_dict(cls, raw: dict[str, Any] | None) -> "Usage":
        raw = raw or {}
        return cls(
            prompt_tokens=_as_int(raw.get("prompt_tokens")),
            completion_tokens=_as_int(raw.get("completion_tokens")),
            total_tokens=_as_int(raw.get("total_tokens")),
        )

    def to_dict(self) -> dict[str, int | None]:
        return {
            "prompt_tokens": self.prompt_tokens,
            "completion_tokens": self.completion_tokens,
            "total_tokens": self.total_tokens,
        }


def _as_int(value: Any) -> int | None:
    try:
        return int(value) if value is not None else None
    except (TypeError, ValueError):
        return None


@dataclass
class ProviderReply:
    text: str
    model: str
    tool_calls: list[ToolCall] = field(default_factory=list)
    finish_reason: str | None = None
    usage: Usage = field(default_factory=Usage)
    latency_ms: float = 0.0


@dataclass
class ProviderHealth:
    ok: bool
    detail: str = ""
    provider: str = ""
    model: str | None = None


@dataclass
class ModelInfo:
    id: str
    name: str
    source: str = "local"
    path: str | None = None
    size_bytes: int | None = None
    quantization: str | None = None
    active: bool = False

    def to_dict(self) -> dict[str, Any]:
        return {
            "id": self.id,
            "name": self.name,
            "source": self.source,
            "path": self.path,
            "size_bytes": self.size_bytes,
            "quantization": self.quantization,
            "active": self.active,
        }


@dataclass
class IntentResult:
    intent: str
    confidence: float
    entities: dict[str, Any] = field(default_factory=dict)
    requires_plan: bool = False

    def to_dict(self) -> dict[str, Any]:
        return {
            "intent": self.intent,
            "confidence": self.confidence,
            "entities": self.entities,
            "requires_plan": self.requires_plan,
        }


@dataclass
class ToolExecution:
    tool: str
    arguments: dict[str, Any]
    ok: bool
    content: str
    error: str | None = None
    permission: str = "auto"
    duration_ms: float = 0.0

    def to_dict(self) -> dict[str, Any]:
        return {
            "tool": self.tool,
            "arguments": self.arguments,
            "ok": self.ok,
            "content": self.content,
            "error": self.error,
            "permission": self.permission,
            "duration_ms": round(self.duration_ms, 2),
        }


@dataclass
class EngineEvent:
    type: str
    data: dict[str, Any] = field(default_factory=dict)

    def to_dict(self) -> dict[str, Any]:
        return {"type": self.type, "data": self.data}
