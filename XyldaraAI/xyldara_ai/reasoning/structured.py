# SPDX-License-Identifier: LicenseRef-XyldaraAI-Proprietary
"""Strict extraction of JSON objects from small-model text output."""
from __future__ import annotations

import json
import re
from typing import Any

from ..errors import StructuredOutputError

_FENCE_RE = re.compile(r"^```(?:json|JSON)?\s*(.*?)\s*```$", re.DOTALL)


def _strip_fence(text: str) -> str:
    stripped = text.strip()
    match = _FENCE_RE.match(stripped)
    return match.group(1).strip() if match else stripped


def _balanced_objects(text: str) -> list[str]:
    """Return top-level {...} candidates, ignoring braces inside JSON strings."""
    candidates: list[str] = []
    depth = 0
    start = -1
    in_string = False
    escaped = False
    for index, char in enumerate(text):
        if in_string:
            if escaped:
                escaped = False
            elif char == "\\":
                escaped = True
            elif char == '"':
                in_string = False
            continue
        if char == '"':
            in_string = True
        elif char == "{":
            if depth == 0:
                start = index
            depth += 1
        elif char == "}" and depth > 0:
            depth -= 1
            if depth == 0 and start >= 0:
                candidates.append(text[start : index + 1])
                start = -1
    return candidates


def extract_json_object(text: str, *, max_chars: int = 20000) -> dict[str, Any]:
    """Extract one JSON object from plain or fenced model output.

    Raises StructuredOutputError when no valid JSON object is present.
    """
    if not isinstance(text, str) or not text.strip():
        raise StructuredOutputError("empty structured output")
    if len(text) > max_chars:
        raise StructuredOutputError("structured output is too large")

    body = _strip_fence(text)
    candidates = [body]
    candidates.extend(_balanced_objects(body))

    seen: set[str] = set()
    for candidate in candidates:
        candidate = candidate.strip()
        if not candidate.startswith("{") or candidate in seen:
            continue
        seen.add(candidate)
        try:
            value = json.loads(candidate)
        except json.JSONDecodeError:
            continue
        if isinstance(value, dict):
            return value
    raise StructuredOutputError("no valid JSON object found in model output")
