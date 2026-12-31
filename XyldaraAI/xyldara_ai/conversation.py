# SPDX-License-Identifier: LicenseRef-XyldaraAI-Proprietary
"""Conversation state, context assembly, and session import/export."""
from __future__ import annotations

import json
import time
import uuid
from pathlib import Path
from typing import Any

from .reasoning.summarizer import summarize_extractive
from .types import ChatMessage


def _message_chars(message: ChatMessage) -> int:
    extra = 0
    if message.tool_calls:
        extra += len(json.dumps(message.tool_calls, separators=(",", ":")))
    return len(message.content or "") + extra + 24


class Conversation:
    """One chat session. Full history is kept in memory; older turns are
    compressed only in the model context view."""

    def __init__(self, *, max_context_chars: int = 5200, session_id: str | None = None):
        self.session_id = session_id or uuid.uuid4().hex[:12]
        self.max_context_chars = max(500, int(max_context_chars))
        self.messages: list[ChatMessage] = []
        self.created_at = time.time()
        self.updated_at = self.created_at
        self.turn_count = 0

    def add(self, message: ChatMessage) -> None:
        if message.timestamp is None:
            message.timestamp = time.time()
        self.messages.append(message)
        self.updated_at = message.timestamp

    def add_user(self, content: str) -> ChatMessage:
        message = ChatMessage(role="user", content=content)
        self.add(message)
        self.turn_count += 1
        return message

    def add_assistant(self, content: str) -> ChatMessage:
        message = ChatMessage(role="assistant", content=content)
        self.add(message)
        return message

    def clear(self) -> None:
        self.messages.clear()
        self.turn_count = 0
        self.created_at = self.updated_at = time.time()

    def history_messages(self) -> list[ChatMessage]:
        return [m for m in self.messages if m.role in ("user", "assistant")]

    def build_context(
        self,
        system_prompt: str,
        *,
        in_flight: list[ChatMessage] | None = None,
        max_chars: int | None = None,
    ) -> tuple[list[ChatMessage], dict[str, Any]]:
        """Assemble model messages within a character budget.

        Returns (messages, context_info). Older user/assistant turns are
        compressed into an extractive summary; the latest turns are kept
        verbatim. Tool-call messages from the current turn are in ``in_flight``
        and are never compressed.
        """
        budget = self.max_context_chars if max_chars is None else max(500, int(max_chars))
        in_flight = list(in_flight or [])
        history = self.history_messages()
        system_chars = len(system_prompt) + 24
        extra_chars = sum(_message_chars(m) for m in in_flight)
        available = max(300, budget - system_chars - extra_chars)

        kept: list[ChatMessage] = []
        used = 0
        split_index = len(history)
        # Always keep the latest message (the current user prompt) if possible.
        for index in range(len(history) - 1, -1, -1):
            size = _message_chars(history[index])
            if kept and used + size > available:
                break
            kept.insert(0, history[index])
            used += size
            split_index = index

        older = history[:split_index]
        summary = ""
        if older:
            # Reserve space for the summary message (24 chars of wrapper plus
            # text). If needed, move older kept turns into the compressed group.
            summary_overhead = 24
            summary_room = available - used - summary_overhead
            while len(kept) > 1 and summary_room < 160:
                moved = kept.pop(0)
                used -= _message_chars(moved)
                older.append(moved)
                summary_room = available - used - summary_overhead
            if summary_room >= 32:
                summary = summarize_extractive(
                    older, max_chars=min(1200, summary_room)
                )[:summary_room].rstrip()

        messages: list[ChatMessage] = [ChatMessage(role="system", content=system_prompt)]
        if summary:
            messages.append(ChatMessage(role="system", content=summary))
        messages.extend(kept)
        messages.extend(in_flight)
        info = {
            "history_messages": len(history),
            "kept_messages": len(kept),
            "summarized_messages": len(older),
            "context_chars": sum(_message_chars(m) for m in messages),
            "context_budget": budget,
            "compressed": bool(older),
        }
        return messages, info

    def visible_turns(self) -> list[dict[str, Any]]:
        """Messages for UI display (user/assistant only, no tool plumbing)."""
        return [
            {
                "role": m.role,
                "content": m.content,
                "timestamp": m.timestamp,
            }
            for m in self.messages
            if m.role in ("user", "assistant")
        ]

    def export_dict(self) -> dict[str, Any]:
        return {
            "format": "xyldara-ai-session",
            "version": 1,
            "session_id": self.session_id,
            "created_at": self.created_at,
            "updated_at": self.updated_at,
            "turn_count": self.turn_count,
            "messages": [
                {
                    "role": m.role,
                    "content": m.content,
                    "timestamp": m.timestamp,
                }
                for m in self.history_messages()
            ],
        }

    @classmethod
    def from_dict(cls, raw: dict[str, Any], *, max_context_chars: int = 5200) -> "Conversation":
        if raw.get("format") != "xyldara-ai-session":
            raise ValueError("not a Xyldara AI session file")
        conv = cls(max_context_chars=max_context_chars, session_id=str(raw.get("session_id") or "") or None)
        conv.created_at = float(raw.get("created_at") or time.time())
        conv.updated_at = float(raw.get("updated_at") or conv.created_at)
        for item in raw.get("messages", []):
            if not isinstance(item, dict) or item.get("role") not in ("user", "assistant"):
                continue
            conv.messages.append(
                ChatMessage(
                    role=item["role"],
                    content=str(item.get("content") or ""),
                    timestamp=item.get("timestamp"),
                )
            )
        conv.turn_count = sum(1 for m in conv.messages if m.role == "user")
        return conv

    def save_json(self, path: str | Path) -> Path:
        target = Path(path)
        target.write_text(json.dumps(self.export_dict(), indent=2) + "\n", encoding="utf-8")
        return target

    @classmethod
    def load_json(cls, path: str | Path, *, max_context_chars: int = 5200) -> "Conversation":
        raw = json.loads(Path(path).read_text(encoding="utf-8"))
        if not isinstance(raw, dict):
            raise ValueError("session file must contain a JSON object")
        return cls.from_dict(raw, max_context_chars=max_context_chars)
