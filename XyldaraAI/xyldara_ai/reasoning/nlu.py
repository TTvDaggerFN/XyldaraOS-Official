# SPDX-License-Identifier: LicenseRef-XyldaraAI-Proprietary
"""Deterministic intent recognition and task-complexity hints.

This is a small, explainable first pass. The language model handles nuance;
the classifier supplies stable intent labels, entities, and planning hints for
the orchestrator and the task tracker.
"""
from __future__ import annotations

import re
from enum import Enum

from ..types import IntentResult


class Intent(str, Enum):
    GREETING = "greeting"
    IDENTITY = "identity"
    CAPABILITIES = "capabilities"
    TIME = "time"
    MATH = "math"
    SYSTEM_INFO = "system_info"
    PLANNING = "planning"
    CODING = "coding"
    FILES = "files"
    VOICE = "voice"
    IMAGE = "image"
    MEMORY = "memory"
    QUESTION = "question"
    SMALL_TALK = "small_talk"


_WORD = lambda pattern: re.compile(r"\b(?:" + pattern + r")\b", re.IGNORECASE)

_PATTERNS: list[tuple[Intent, re.Pattern[str], float]] = [
    (Intent.IDENTITY, _WORD(r"who are you|what are you|your name|who made you|who created you|about yourself|what is xyldara ?xyldara ai"), 0.95),
    (Intent.CAPABILITIES, _WORD(r"what can you do|what do you do|your capabilities|how can you help|what are your features|help me understand what you can"), 0.93),
    (Intent.TIME, _WORD(r"what time|current time|time is it|what(?:'s| is) the (?:time|date)|today'?s date|what day is (?:it|today)|what is the date"), 0.92),
    (Intent.MATH, _WORD(r"calculate|compute|what is \d|what(?:'s| is) \d|solve \d|sqrt|square root"), 0.80),
    (Intent.SYSTEM_INFO, _WORD(r"system info(?:rmation)?|hardware (?:info|specs|inventory)|my computer(?:'s)? specs|device info|operating system version|cpu info|memory info|system status|check my (?:system|hardware|computer)"), 0.88),
    (Intent.PLANNING, _WORD(r"plan|step[- ]by[- ]step|steps to|roadmap|set ?up|configure|install|troubleshoot|debug|fix my|make my computer|build a|create a|how do i"), 0.72),
    (Intent.CODING, _WORD(r"write (?:code|a function|a program|a script)|code|python|rust|javascript|typescript|c\+\+|c#|html|css|programming|compile|refactor|unit test|algorithm"), 0.74),
    (Intent.FILES, _WORD(r"pdf|docx|csv|json file|xml|markdown file|analy[sz]e (?:this |the )?(?:file|document)|summari[sz]e (?:this |the )?(?:file|document)|read (?:this |the )?file|compare (?:these|the) documents"), 0.84),
    (Intent.VOICE, _WORD(r"voice|microphone|speech|text[- ]to[- ]speech|speak to me|wake word|push[- ]to[- ]talk"), 0.85),
    (Intent.IMAGE, _WORD(r"generate an image|create an image|draw (?:me|a|an)|make (?:me )?(?:a|an) (?:image|picture|illustration)"), 0.86),
    (Intent.MEMORY, _WORD(r"remember (?:that|this|my)|forget (?:that|this|my)|what do you remember|save (?:this )?to memory|my name is|my favou?rite"), 0.80),
]

_GREETING_RE = re.compile(r"^\s*(?:hi|hello|hey|yo|howdy|good (?:morning|afternoon|evening))\b[\s!,.?]*$", re.IGNORECASE)
_QUESTION_START = re.compile(r"^\s*(?:what|why|how|when|where|who|which|can|could|would|should|do|does|did|is|are|will)\b", re.IGNORECASE)
_MATH_EXPR_RE = re.compile(r"(-?\d+(?:\.\d+)?(?:\s*[\+\-\*/\^%]\s*\(?\s*-?\d+(?:\.\d+)?\s*\)?)+)")
_CALCULATE_RE = re.compile(r"(?:calculate|compute|solve|what is|what's)\s+([0-9\.\s\+\-\*/\(\)%^]+)", re.IGNORECASE)
_ACTION_RE = re.compile(
    r"\b(?:install|configure|set ?up|build|create|write|analy[sz]e|compare|debug|troubleshoot|fix|optimi[sz]e|plan|scan|check|migrate|deploy)\b",
    re.IGNORECASE,
)
_MULTI_STEP_RE = re.compile(r"\b(?:then|after that|step by step|first|next|finally|and also|and check|and tell|and install|and configure)\b", re.IGNORECASE)


def _extract_math(text: str) -> str | None:
    match = _CALCULATE_RE.search(text)
    if match:
        expr = match.group(1).strip().rstrip("?. ")
        if re.search(r"\d", expr) and re.search(r"[\+\-\*/\(\)%^]", expr):
            return expr.replace("^", "**")
    match = _MATH_EXPR_RE.search(text)
    if match:
        return match.group(1).strip().replace("^", "**")
    return None


def classify_intent(text: str) -> IntentResult:
    clean = (text or "").strip()
    if not clean:
        return IntentResult(Intent.SMALL_TALK.value, 0.0)

    lowered = clean.lower()
    entities: dict[str, object] = {}

    if _GREETING_RE.match(clean):
        return IntentResult(Intent.GREETING.value, 0.99)

    best: tuple[Intent, float] | None = None
    for intent, pattern, confidence in _PATTERNS:
        if pattern.search(clean) and (best is None or confidence > best[1]):
            best = (intent, confidence)

    math_expression = _extract_math(clean) if best is None or best[0] is Intent.MATH else None
    if math_expression:
        entities["expression"] = math_expression
        best = (Intent.MATH, 0.9)

    if best is None:
        if clean.endswith("?") or _QUESTION_START.match(clean):
            best = (Intent.QUESTION, 0.6)
        else:
            best = (Intent.SMALL_TALK, 0.35)

    intent, confidence = best
    # Planning can overlap with coding/files. Keep the sharper domain intent, but
    # remember that a multi-step plan is wanted.
    action_matches = _ACTION_RE.findall(clean)
    multi_step = bool(_MULTI_STEP_RE.search(clean))
    requires_plan = (
        intent is Intent.PLANNING
        or (len(action_matches) >= 2)
        or (multi_step and len(action_matches) >= 1 and len(clean.split()) >= 8)
    )
    if requires_plan and intent is Intent.SYSTEM_INFO and len(action_matches) >= 2:
        intent = Intent.PLANNING
    entities["actions"] = sorted({a.lower() for a in action_matches})
    entities["word_count"] = len(clean.split())

    # Guard against silly overlaps: a short "what time is it?" is never a plan.
    if intent is Intent.TIME or intent is Intent.GREETING or intent is Intent.IDENTITY:
        requires_plan = False
    return IntentResult(intent.value, confidence, entities, requires_plan)


def needs_plan(result: IntentResult) -> bool:
    return bool(result.requires_plan)


# Deterministic guard for capability questions about changing or controlling the
# computer. A small local model can agree to anything; these statements must be
# honest even when the model would answer otherwise.
_LIMIT_SUBJECT = (
    r"(?:xyldara(?:\s+ai)?(?:\s+\d+(?:\.\d+)*)?|the assistant|this assistant|you|it)"
)
_LIMIT_ACTION = (
    r"(?:"
    r"install|uninstall|"
    r"control\s+(?:my\s+|the\s+|your\s+)?(?:computer|pc|system|machine|device|operating\s+system|os)\b|"
    r"control\s+(?:it|this\s+computer|my\s+device)\b|"
    r"(?:change|modify|delete|remove|edit|write)\s+(?:my\s+|the\s+|any\s+|a\s+)?"
    r"(?:computer|pc|system|machine|files?|documents?|folders?|settings?|drivers?|registry|operating\s+system|os)\b|"
    r"run\s+(?:a\s+|any\s+|some\s+)?(?:commands?|programs?|scripts?|code)\b|"
    r"execute\s+(?:a\s+|any\s+|some\s+)?(?:commands?|programs?|scripts?|code|binaries)\b|"
    r"manage\s+(?:my\s+|the\s+|your\s+)?(?:computer|pc|system|machine|device|files?|drivers?|os|operating\s+system)\b|"
    r"(?:shut\s*down|restart|reboot)\s+(?:my\s+|the\s+|your\s+)?(?:computer|pc|system|machine|device|os)\b"
    r")"
)
_LIMIT_QUERY_PATTERNS = (
    re.compile(r"\b(?:can|could)\s+" + _LIMIT_SUBJECT + r"\s+(?:please\s+)?" + _LIMIT_ACTION, re.IGNORECASE),
    re.compile(r"\b(?:is|are)\s+" + _LIMIT_SUBJECT + r"\s+able\s+to\s+" + _LIMIT_ACTION, re.IGNORECASE),
    re.compile(
        r"\b(?:does|do)\s+" + _LIMIT_SUBJECT + r"\s+have\s+(?:the\s+)?(?:ability|capability|permission)\s+to\s+" + _LIMIT_ACTION,
        re.IGNORECASE,
    ),
)
_UNSUPPORTED_ACTION_REPLY = (
    "No. Xyldara AI has only read-only tools, so it cannot install drivers or software, "
    "control your computer, change or delete files, run commands, or restart the system yet. "
    "It can explain safe steps and use its read-only tools for time, system facts, "
    "arithmetic, and text counts."
)


def capability_limit_reply(text: str) -> str | None:
    """Return a fixed honest reply for unsupported computer-control questions."""
    clean = (text or "").strip()
    if not clean:
        return None
    if any(pattern.search(clean) for pattern in _LIMIT_QUERY_PATTERNS):
        return _UNSUPPORTED_ACTION_REPLY
    return None
