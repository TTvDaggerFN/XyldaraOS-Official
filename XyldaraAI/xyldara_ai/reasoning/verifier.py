# SPDX-License-Identifier: LicenseRef-XyldaraAI-Proprietary
"""Output cleaning and response verification."""
from __future__ import annotations

import re
from collections.abc import Iterable
from dataclasses import dataclass, field

_SPECIAL_TOKENS = (
    "<|im_start|>",
    "<|im_end|>",
    "<|endoftext|>",
    "<|eot_id|>",
    "<|start_header_id|>",
    "<|end_header_id|>",
)
_CONTROL_RE = re.compile(r"[\x00-\x08\x0b\x0c\x0e-\x1f\x7f]")


@dataclass
class VerificationResult:
    ok: bool
    text: str
    issues: list[str] = field(default_factory=list)

    def to_dict(self) -> dict[str, object]:
        return {"ok": self.ok, "issues": list(self.issues)}


def clean_response(text: str) -> str:
    text = (text or "").replace("\r\n", "\n").replace("\r", "\n")
    for token in _SPECIAL_TOKENS:
        text = text.replace(token, "")
    text = _CONTROL_RE.sub("", text)
    # Trim trailing spaces on each line and excess blank lines at the edges.
    text = "\n".join(line.rstrip() for line in text.split("\n"))
    return text.strip()


def verify_response(
    text: str,
    *,
    forbidden_secrets: Iterable[str] = (),
    min_chars: int = 1,
    max_chars: int = 24000,
) -> VerificationResult:
    cleaned = clean_response(text)
    issues: list[str] = []
    if len(cleaned) < min_chars:
        issues.append("response is empty or too short")
    if len(cleaned) > max_chars:
        issues.append("response is longer than the configured maximum")
    for secret in forbidden_secrets:
        if secret and len(secret) >= 6 and secret in cleaned:
            issues.append("response contains a configured secret")
            break
    if any(token in (text or "") for token in _SPECIAL_TOKENS):
        issues.append("response contained raw model control tokens")
    return VerificationResult(not issues, cleaned, issues)
