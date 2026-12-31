# SPDX-License-Identifier: LicenseRef-XyldaraAI-Proprietary
"""Multi-step planning with model JSON output and deterministic fallback."""
from __future__ import annotations

import json
import re
from dataclasses import dataclass, field
from typing import Any

from ..errors import StructuredOutputError
from ..providers.base import Provider
from ..reasoning.structured import extract_json_object
from ..types import ChatMessage

_MAX_STEPS = 5


@dataclass
class PlanStep:
    title: str
    description: str = ""
    tool: str | None = None
    arguments: dict[str, Any] = field(default_factory=dict)

    def to_dict(self) -> dict[str, Any]:
        return {
            "title": self.title,
            "description": self.description,
            "tool": self.tool,
            "arguments": self.arguments,
            "actionable": bool(self.tool),
        }


@dataclass
class TaskPlan:
    goal: str
    steps: list[PlanStep]
    source: str = "heuristic"

    def to_dict(self) -> dict[str, Any]:
        return {
            "goal": self.goal,
            "steps": [step.to_dict() for step in self.steps],
            "source": self.source,
        }


def _match_tool(context: str, available_tools: set[str]) -> str | None:
    """Map a step title/description to a registered read-only tool.

    The model's raw ``tool`` field is ignored: small models often attach a
    random tool name to unrelated steps. Only specific phrases in the step
    text map to a tool, and every other step stays advisory.
    """
    haystack = context.lower()
    hints = (
        (
            (
                "system info", "system information", "hardware info", "hardware information",
                "hardware facts", "hardware check", "check hardware", "check the hardware",
                "hardware diagnostic", "hardware diagnostics", "hardware tool", "system facts",
                "system spec", "system specs", "inspect hardware", "inspect the hardware",
                "detect hardware", "read system", "read the system", "local system",
                "system health", "check system", "check the system",
            ),
            "get_system_info",
        ),
        (
            (
                "current time", "what time", "tell the time", "tell me the time", "clock",
                "current date", "date and time", "today's date", "time tool", "local time",
            ),
            "get_current_time",
        ),
        (
            (
                "calculate", "calculates", "calculated", "calculating", "calculation",
                "calculator", "compute", "computes", "computed", "computing", "arithmetic",
                "math", "mathematics", "multiply", "multiplies", "divide", "divides",
                "subtract", "subtracts", "sum of", "add numbers", "add the numbers",
            ),
            "calculate",
        ),
        (
            (
                "count text", "count words", "count the words", "count characters",
                "count sentences", "word count", "character count", "text stats", "text tool",
            ),
            "count_text",
        ),
    )
    for phrases, tool in hints:
        if tool not in available_tools:
            continue
        for phrase in phrases:
            if re.search(r"(?<![a-z0-9])" + re.escape(phrase) + r"(?![a-z0-9])", haystack):
                return tool
    return None


class Planner:
    def __init__(self, provider: Provider | None = None) -> None:
        self.provider = provider

    def heuristic_plan(self, text: str, available_tools: set[str]) -> TaskPlan:
        lowered = text.lower()
        goal = " ".join(text.split())[:160]
        steps: list[PlanStep] = []
        if any(word in lowered for word in ("set up", "setup", "configure", "install", "driver", "hardware", "computer")):
            if "get_system_info" in available_tools:
                steps.append(
                    PlanStep(
                        title="Read local system facts",
                        description="Collect non-sensitive CPU, memory, and operating system information.",
                        tool="get_system_info",
                        arguments={},
                    )
                )
            steps.extend(
                [
                    PlanStep(
                        title="Identify the setup needs",
                        description="Match the request to supported hardware, drivers, and settings.",
                    ),
                    PlanStep(
                        title="List safe next actions",
                        description="Separate steps Xyldara AI can do from steps that need another version or explicit approval.",
                    ),
                    PlanStep(
                        title="Verify the outcome",
                        description="Confirm what was completed and state what is still unavailable.",
                    ),
                ]
            )
        else:
            steps.append(PlanStep(title="Clarify the goal", description=f"Confirm the desired result: {goal}"))
            if "get_system_info" in available_tools and any(word in lowered for word in ("system", "computer", "local")):
                steps.append(
                    PlanStep(
                        title="Read local system facts",
                        description="Collect non-sensitive facts with the read-only system tool.",
                        tool="get_system_info",
                        arguments={},
                    )
                )
            steps.extend(
                [
                    PlanStep(
                        title="Gather facts with allowed tools",
                        description="Use only tools that the user allows and that exist in this version.",
                    ),
                    PlanStep(
                        title="Produce the answer",
                        description="Explain the result, limits, and safe next actions.",
                    ),
                    PlanStep(
                        title="Verify the result",
                        description="Check that claims match observed tool results.",
                    ),
                ]
            )
        return TaskPlan(goal=goal, steps=steps[:_MAX_STEPS], source="heuristic")

    def model_plan(self, text: str, available_tools: set[str]) -> TaskPlan:
        if self.provider is None:
            raise StructuredOutputError("no model provider for planning")
        # Small local models plan better when the schema stays compact and tool
        # names are not mixed into the JSON example. The parser maps validated
        # step keywords to registered tools afterwards.
        prompt = (
            "You plan for Xyldara AI 0.2.0 inside XYLDARA OS. The computer runs XYLDARA OS. "
            "Xyldara AI 0.2.0 can only advise and use read-only tools; it cannot install or control the computer. "
            "Do not mention Windows, Linux, or macOS.\n"
            "Create a short execution plan for this user request. Return ONLY valid JSON with this schema:\n"
            '{"goal": "string", "steps": [{"title": "string", "description": "string", "tool": null}]}\n'
            f"Use 2 to {_MAX_STEPS} steps. Do not include markdown. Keep titles short.\n"
            f"User request: {text}"
        )
        reply = self.provider.chat(
            [ChatMessage(role="user", content=prompt)],
            tools=None,
            temperature=0.05,
            max_tokens=320,
            response_format={"type": "json_object"},
        )
        raw = extract_json_object(reply.text)
        raw_steps = raw.get("steps")
        if not isinstance(raw_steps, list):
            raise StructuredOutputError("plan JSON has no steps list")
        steps: list[PlanStep] = []
        for entry in raw_steps[:_MAX_STEPS]:
            if isinstance(entry, str):
                title = entry.strip()
                if title:
                    steps.append(PlanStep(title=title[:160], description=""))
                continue
            if not isinstance(entry, dict):
                continue
            title = str(entry.get("title") or entry.get("name") or "").strip()
            if not title:
                continue
            description = str(entry.get("description") or "").strip()[:400]
            context = f"{title} {description}"
            tool = _match_tool(context, available_tools)
            arguments = entry.get("arguments")
            if not isinstance(arguments, dict):
                arguments = {}
            steps.append(
                PlanStep(
                    title=title[:160],
                    description=description,
                    tool=tool,
                    arguments=arguments,
                )
            )
        if not steps:
            raise StructuredOutputError("plan JSON has no usable steps")
        goal = str(raw.get("goal") or "").strip()[:160] or " ".join(text.split())[:160]
        return TaskPlan(goal=goal, steps=steps, source="model")

    def plan(
        self,
        text: str,
        *,
        available_tools: list[str] | set[str] | tuple[str, ...] = (),
        use_model: bool = True,
    ) -> TaskPlan:
        tools = set(available_tools)
        if use_model and self.provider is not None:
            try:
                return self.model_plan(text, tools)
            except Exception:
                # A small local model can return bad JSON. The heuristic plan is
                # always available, so planning never blocks chat.
                pass
        return self.heuristic_plan(text, tools)


def plan_to_json(plan: TaskPlan) -> str:
    return json.dumps(plan.to_dict(), ensure_ascii=False)
