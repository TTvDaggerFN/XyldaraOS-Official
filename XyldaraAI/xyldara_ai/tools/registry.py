# SPDX-License-Identifier: LicenseRef-XyldaraAI-Proprietary
"""Tool registry, schema checks, and permission enforcement."""
from __future__ import annotations

import json
import time
from collections.abc import Callable, Iterable
from dataclasses import dataclass, field
from typing import Any

from ..errors import PermissionDenied, ToolArgumentsError, ToolError, ToolNotFound
from ..types import ToolExecution


@dataclass(frozen=True)
class Tool:
    name: str
    description: str
    parameters: dict[str, Any]
    permission: str
    handler: Callable[[dict[str, Any]], Any]
    requires_approval: bool = False
    destructive: bool = False

    def spec(self) -> dict[str, Any]:
        return {
            "type": "function",
            "function": {
                "name": self.name,
                "description": self.description,
                "parameters": self.parameters,
            },
        }


class PermissionManager:
    """Allows low-risk scopes automatically and asks for everything else.

    A deny list always wins. Destructive tools always need an explicit callback
    approval, even when their scope is listed as auto-allowed.
    """

    def __init__(
        self,
        auto_allowed: Iterable[str] = ("time.read", "system.read", "compute", "text.read"),
        denied: Iterable[str] = (),
    ) -> None:
        self.auto_allowed = set(auto_allowed)
        self.denied = set(denied)
        self.events: list[dict[str, Any]] = []

    def authorize(
        self,
        tool: Tool,
        arguments: dict[str, Any],
        approval_callback: Callable[[dict[str, Any]], bool] | None = None,
    ) -> str:
        if tool.permission in self.denied or tool.name in self.denied:
            self._record(tool, arguments, "denied", "policy deny list")
            raise PermissionDenied(f"Policy denies permission {tool.permission!r} for tool {tool.name}")
        if (
            tool.permission in self.auto_allowed
            and not tool.requires_approval
            and not tool.destructive
        ):
            self._record(tool, arguments, "auto", "allowed read-only/compute scope")
            return "auto"
        request = {
            "tool": tool.name,
            "description": tool.description,
            "permission": tool.permission,
            "arguments": arguments,
            "destructive": tool.destructive,
        }
        if approval_callback is None:
            self._record(tool, arguments, "denied", "approval required but no prompt is available")
            raise PermissionDenied(
                f"Tool {tool.name} needs approval for permission {tool.permission!r}, "
                "but no approval channel is available."
            )
        try:
            approved = bool(approval_callback(request))
        except Exception as exc:  # an approval prompt failure is a denial
            self._record(tool, arguments, "denied", f"approval callback failed: {type(exc).__name__}")
            raise PermissionDenied(f"Approval failed for tool {tool.name}") from exc
        if not approved:
            self._record(tool, arguments, "denied", "user denied")
            raise PermissionDenied(f"User denied permission {tool.permission!r} for tool {tool.name}")
        self._record(tool, arguments, "approved", "user approved")
        return "approved"

    def _record(self, tool: Tool, arguments: dict[str, Any], decision: str, detail: str) -> None:
        self.events.append(
            {
                "time": time.time(),
                "tool": tool.name,
                "permission": tool.permission,
                "decision": decision,
                "detail": detail,
                "argument_keys": sorted(arguments.keys()),
            }
        )
        if len(self.events) > 200:
            del self.events[:100]


_SIMPLE_TYPES = {
    "string": str,
    "number": (int, float),
    "integer": int,
    "boolean": bool,
    "object": dict,
    "array": list,
}


def validate_arguments(schema: dict[str, Any], arguments: Any) -> dict[str, Any]:
    if not isinstance(arguments, dict):
        raise ToolArgumentsError("tool arguments must be a JSON object")
    properties = schema.get("properties", {})
    if not isinstance(properties, dict):
        properties = {}
    required = schema.get("required", [])
    if isinstance(required, list):
        for key in required:
            if key not in arguments:
                raise ToolArgumentsError(f"missing required argument {key!r}")
    if schema.get("additionalProperties") is False:
        unknown = sorted(set(arguments) - set(properties))
        if unknown:
            raise ToolArgumentsError(f"unexpected argument(s): {', '.join(unknown)}")
    for key, value in arguments.items():
        spec = properties.get(key)
        if not isinstance(spec, dict):
            continue
        expected = spec.get("type")
        if expected in _SIMPLE_TYPES:
            if expected == "integer" and isinstance(value, bool):
                raise ToolArgumentsError(f"argument {key!r} must be an integer")
            if expected == "number" and isinstance(value, bool):
                raise ToolArgumentsError(f"argument {key!r} must be a number")
            if not isinstance(value, _SIMPLE_TYPES[expected]):
                raise ToolArgumentsError(f"argument {key!r} must be a {expected}")
        enum = spec.get("enum")
        if isinstance(enum, list) and value not in enum:
            raise ToolArgumentsError(f"argument {key!r} must be one of {enum}")
        if expected == "string":
            max_length = spec.get("maxLength")
            if isinstance(max_length, int) and len(value) > max_length:
                raise ToolArgumentsError(f"argument {key!r} is too long")
    return arguments


class ToolRegistry:
    def __init__(self, *, max_content_chars: int = 6000) -> None:
        self._tools: dict[str, Tool] = {}
        self.max_content_chars = max_content_chars

    def register(self, tool: Tool) -> None:
        if not tool.name or not callable(tool.handler):
            raise ValueError("tool needs a name and a callable handler")
        self._tools[tool.name] = tool

    def get(self, name: str) -> Tool | None:
        return self._tools.get(name)

    def names(self) -> list[str]:
        return sorted(self._tools)

    def specs(self) -> list[dict[str, Any]]:
        return [self._tools[name].spec() for name in self.names()]

    def execute(
        self,
        name: str,
        arguments: Any,
        permissions: PermissionManager | None = None,
        approval_callback: Callable[[dict[str, Any]], bool] | None = None,
    ) -> ToolExecution:
        started = time.perf_counter()
        permissions = permissions or PermissionManager()
        args_for_event = arguments if isinstance(arguments, dict) else {}
        tool = self._tools.get(name)
        if tool is None:
            error = f"Unknown tool: {name}"
            return ToolExecution(
                tool=name,
                arguments=args_for_event,
                ok=False,
                content=json.dumps({"error": error}),
                error=error,
                permission="none",
                duration_ms=(time.perf_counter() - started) * 1000.0,
            )
        try:
            validated = validate_arguments(tool.parameters, arguments)
        except ToolArgumentsError as exc:
            error = str(exc)
            return ToolExecution(
                tool=name,
                arguments=args_for_event,
                ok=False,
                content=json.dumps({"error": error}),
                error=error,
                permission="not-checked",
                duration_ms=(time.perf_counter() - started) * 1000.0,
            )
        try:
            permission = permissions.authorize(tool, validated, approval_callback)
        except PermissionDenied as exc:
            error = str(exc)
            return ToolExecution(
                tool=name,
                arguments=validated,
                ok=False,
                content=json.dumps({"error": error}),
                error=error,
                permission="denied",
                duration_ms=(time.perf_counter() - started) * 1000.0,
            )
        try:
            result = tool.handler(validated)
            content = result if isinstance(result, str) else json.dumps(result, ensure_ascii=False)
        except ToolError as exc:
            error = str(exc)
            return ToolExecution(
                tool=name,
                arguments=validated,
                ok=False,
                content=json.dumps({"error": error}),
                error=error,
                permission=permission,
                duration_ms=(time.perf_counter() - started) * 1000.0,
            )
        except Exception as exc:  # do not leak stack traces to the model
            error = f"tool failed: {type(exc).__name__}"
            return ToolExecution(
                tool=name,
                arguments=validated,
                ok=False,
                content=json.dumps({"error": error}),
                error=error,
                permission=permission,
                duration_ms=(time.perf_counter() - started) * 1000.0,
            )
        if len(content) > self.max_content_chars:
            content = content[: self.max_content_chars] + "\n[truncated]"
        return ToolExecution(
            tool=name,
            arguments=validated,
            ok=True,
            content=content,
            error=None,
            permission=permission,
            duration_ms=(time.perf_counter() - started) * 1000.0,
        )
