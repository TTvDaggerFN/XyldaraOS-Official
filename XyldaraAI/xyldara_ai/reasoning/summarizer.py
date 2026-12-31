# SPDX-License-Identifier: LicenseRef-XyldaraAI-Proprietary
"""Deterministic extractive context compression.

Xyldara AI 0.2.0 does not call a second model to summarize history. It keeps a
compact, faithful record of older user and assistant turns instead. This costs
no tokens, cannot invent facts, and makes context limits predictable.
"""
from __future__ import annotations

from ..types import ChatMessage


def _one_line(text: str, limit: int) -> str:
    compact = " ".join((text or "").split())
    if len(compact) <= limit:
        return compact
    return compact[: max(1, limit - 1)].rstrip() + "…"


def summarize_extractive(
    messages: list[ChatMessage],
    *,
    max_chars: int = 1200,
    previous_summary: str = "",
) -> str:
    """Build a bounded summary of older conversation turns."""
    budget = max(160, max_chars)
    parts: list[str] = []
    if previous_summary.strip():
        parts.append(previous_summary.strip())

    lines: list[str] = []
    for message in messages:
        if message.role not in ("user", "assistant"):
            continue
        text = _one_line(message.content, 180)
        if not text:
            continue
        prefix = "User" if message.role == "user" else "Assistant"
        lines.append(f"- {prefix}: {text}")

    if lines:
        parts.append("Earlier conversation (compressed):\n" + "\n".join(lines))

    combined = "\n".join(parts)
    if len(combined) <= budget:
        return combined

    header = "Earlier conversation (compressed):\n"
    trimmed = combined
    # Keep the newest lines first when the older summary is too large.
    if header in combined:
        before, after = combined.split(header, 1)
        prefix = (before.strip() + "\n") if before.strip() else ""
        room = budget - len(prefix) - len(header) - 1
        kept = after[-max(0, room):]
        newline = kept.find("\n")
        if newline > 0:
            kept = kept[newline + 1 :]
        trimmed = prefix + header + "…" + kept
    return trimmed[:budget].rstrip()
