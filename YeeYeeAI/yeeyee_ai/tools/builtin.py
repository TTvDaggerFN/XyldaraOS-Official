# SPDX-License-Identifier: LicenseRef-YeeYeeAI-Proprietary
"""Bundled safe tools for YeeYee AI 0.1.0.

Only read-only or pure-compute tools are bundled. No tool can modify files,
install software, or change the operating system in this milestone.
"""
from __future__ import annotations

import ast
import json
import math
import os
import platform
import re
import sys
import time
from datetime import datetime, timezone
from typing import Any
from zoneinfo import ZoneInfo, ZoneInfoNotFoundError

from .. import DEVELOPER, PRODUCT_ABBREVIATION, PRODUCT_NAME, TAGLINE, __version__
from ..errors import ToolArgumentsError, ToolError
from .registry import Tool, ToolRegistry


def _json(data: Any) -> str:
    return json.dumps(data, ensure_ascii=False, separators=(",", ":"))


def tool_get_current_time(arguments: dict[str, Any]) -> dict[str, Any]:
    tz_name = arguments.get("timezone")
    now_utc = datetime.now(timezone.utc)
    if tz_name:
        try:
            zone = ZoneInfo(str(tz_name))
        except (ZoneInfoNotFoundError, ValueError) as exc:
            raise ToolArgumentsError(f"unknown IANA timezone: {tz_name!r}") from exc
    else:
        zone = datetime.now().astimezone().tzinfo
    local = now_utc.astimezone(zone)
    label = str(tz_name) if tz_name else str(local.tzname() or "local")
    return {
        "timezone": label,
        "local_time": local.strftime("%Y-%m-%d %H:%M:%S"),
        "utc_time": now_utc.strftime("%Y-%m-%dT%H:%M:%SZ"),
        "weekday": local.strftime("%A"),
        "iso_date": local.strftime("%Y-%m-%d"),
        "unix_timestamp": int(now_utc.timestamp()),
    }


def _memory_total_mb() -> int | None:
    try:
        page_size = os.sysconf("SC_PAGE_SIZE")
        pages = os.sysconf("SC_PHYS_PAGES")
        if page_size > 0 and pages > 0:
            return int((page_size * pages) // (1024 * 1024))
    except (AttributeError, ValueError, OSError):
        pass
    try:
        with open("/proc/meminfo", "r", encoding="utf-8") as handle:
            for line in handle:
                if line.startswith("MemTotal:"):
                    parts = line.split()
                    if len(parts) >= 2:
                        return int(parts[1]) // 1024
    except OSError:
        pass
    return None


def tool_get_system_info(arguments: dict[str, Any]) -> dict[str, Any]:
    info: dict[str, Any] = {
        "assistant": {
            "name": PRODUCT_NAME,
            "abbreviation": PRODUCT_ABBREVIATION,
            "version": __version__,
            "developer": DEVELOPER,
            "tagline": TAGLINE,
            "mode": "local-only",
        },
        "host": {
            "os": platform.system(),
            "os_release": platform.release(),
            "architecture": platform.machine(),
            "cpu_count": os.cpu_count(),
            "memory_total_mb": _memory_total_mb(),
            "python": platform.python_version(),
        },
        "capabilities_0_1_0": {
            "local_chat": True,
            "streaming": True,
            "read_only_tools": True,
            "advisory_planner": True,
            "cloud": False,
            "persistent_memory": False,
            "voice": False,
            "file_analysis": False,
            "image_generation": False,
            "os_control": False,
            "yeeyeeos_bridge": False,
        },
        "note": "Host facts only. This tool does not read files or change the system.",
    }
    return info


_ALLOWED_FUNCS = {
    "sqrt": math.sqrt,
    "abs": abs,
    "round": round,
    "floor": math.floor,
    "ceil": math.ceil,
    "sin": math.sin,
    "cos": math.cos,
    "tan": math.tan,
    "log": math.log,
    "log10": math.log10,
    "exp": math.exp,
}
_ALLOWED_BINOPS = (ast.Add, ast.Sub, ast.Mult, ast.Div, ast.FloorDiv, ast.Mod, ast.Pow)
_ALLOWED_UNARY = (ast.UAdd, ast.USub)


def _eval_node(node: ast.AST, depth: int = 0) -> int | float:
    if depth > 30:
        raise ToolArgumentsError("expression is too deeply nested")
    if isinstance(node, ast.Expression):
        return _eval_node(node.body, depth + 1)
    if isinstance(node, ast.Constant):
        if isinstance(node.value, bool) or not isinstance(node.value, (int, float)):
            raise ToolArgumentsError("only numeric constants are allowed")
        return node.value
    if isinstance(node, ast.UnaryOp):
        if not isinstance(node.op, _ALLOWED_UNARY):
            raise ToolArgumentsError("unsupported unary operator")
        value = _eval_node(node.operand, depth + 1)
        return -value if isinstance(node.op, ast.USub) else +value
    if isinstance(node, ast.BinOp):
        if not isinstance(node.op, _ALLOWED_BINOPS):
            raise ToolArgumentsError("unsupported operator")
        left = _eval_node(node.left, depth + 1)
        right = _eval_node(node.right, depth + 1)
        if isinstance(node.op, ast.Pow):
            if abs(right) > 1000:
                raise ToolArgumentsError("exponent is too large")
            if abs(left) > 1e6 and right > 2:
                raise ToolArgumentsError("power result would be too large")
        try:
            if isinstance(node.op, ast.Add):
                result = left + right
            elif isinstance(node.op, ast.Sub):
                result = left - right
            elif isinstance(node.op, ast.Mult):
                result = left * right
            elif isinstance(node.op, ast.Div):
                result = left / right
            elif isinstance(node.op, ast.FloorDiv):
                result = left // right
            elif isinstance(node.op, ast.Mod):
                result = left % right
            else:
                result = left ** right
        except ZeroDivisionError as exc:
            raise ToolArgumentsError("division by zero") from exc
        except (OverflowError, ValueError) as exc:
            raise ToolArgumentsError("numeric overflow") from exc
        if isinstance(result, complex):
            raise ToolArgumentsError("result is not a real number")
        if isinstance(result, float) and (math.isnan(result) or math.isinf(result)):
            raise ToolArgumentsError("result is not finite")
        if abs(result) > 1e100:
            raise ToolArgumentsError("result is too large")
        return result
    if isinstance(node, ast.Call):
        if not isinstance(node.func, ast.Name) or node.func.id not in _ALLOWED_FUNCS:
            raise ToolArgumentsError("only approved math functions are allowed")
        if node.keywords:
            raise ToolArgumentsError("keyword arguments are not allowed")
        if len(node.args) != 1:
            raise ToolArgumentsError("math functions take one argument")
        value = _eval_node(node.args[0], depth + 1)
        try:
            result = _ALLOWED_FUNCS[node.func.id](value)
        except (ValueError, OverflowError) as exc:
            raise ToolArgumentsError("invalid math operation") from exc
        return result
    raise ToolArgumentsError(f"unsupported expression element: {type(node).__name__}")


def tool_calculate(arguments: dict[str, Any]) -> dict[str, Any]:
    expression = str(arguments["expression"]).strip().replace("^", "**")
    if not expression or len(expression) > 120:
        raise ToolArgumentsError("expression must be 1 to 120 characters")
    if not re.fullmatch(r"[0-9\.\+\-\*/%\(\)\s,a-zA-Z_]+", expression):
        raise ToolArgumentsError("expression contains unsupported characters")
    try:
        tree = ast.parse(expression, mode="eval")
    except SyntaxError as exc:
        raise ToolArgumentsError("expression is not valid math") from exc
    if sum(1 for _ in ast.walk(tree)) > 80:
        raise ToolArgumentsError("expression is too complex")
    result = _eval_node(tree)
    if isinstance(result, float):
        if result.is_integer() and abs(result) < 1e15:
            result = int(result)
        else:
            result = round(result, 12)
    return {"expression": expression, "result": result}


def tool_count_text(arguments: dict[str, Any]) -> dict[str, Any]:
    text = str(arguments["text"])
    if len(text) > 50000:
        raise ToolArgumentsError("text is longer than 50000 characters")
    words = re.findall(r"\b[\w'-]+\b", text, flags=re.UNICODE)
    sentences = [part for part in re.split(r"[.!?]+", text) if part.strip()]
    lines = text.splitlines() if text else []
    return {
        "characters": len(text),
        "characters_no_spaces": len(re.sub(r"\s", "", text)),
        "words": len(words),
        "lines": len(lines),
        "sentences": len(sentences),
        "estimated_reading_seconds": round(len(words) / 3.33),
    }


def make_default_registry() -> ToolRegistry:
    registry = ToolRegistry()
    registry.register(
        Tool(
            name="get_current_time",
            description="Read the current local date and time for an IANA timezone such as UTC or America/New_York.",
            parameters={
                "type": "object",
                "properties": {
                    "timezone": {
                        "type": "string",
                        "description": "IANA timezone name. Omit for the computer's local timezone.",
                        "maxLength": 64,
                    }
                },
                "additionalProperties": False,
            },
            permission="time.read",
            handler=tool_get_current_time,
        )
    )
    registry.register(
        Tool(
            name="get_system_info",
            description="Read non-sensitive YeeYee AI, operating system, CPU, and memory facts from this computer.",
            parameters={"type": "object", "properties": {}, "additionalProperties": False},
            permission="system.read",
            handler=tool_get_system_info,
        )
    )
    registry.register(
        Tool(
            name="calculate",
            description="Evaluate a safe arithmetic expression. Supports + - * / // % **, parentheses, and common math functions like sqrt.",
            parameters={
                "type": "object",
                "properties": {
                    "expression": {
                        "type": "string",
                        "description": "Arithmetic expression, for example (17 * 23) + 2",
                        "maxLength": 120,
                    }
                },
                "required": ["expression"],
                "additionalProperties": False,
            },
            permission="compute",
            handler=tool_calculate,
        )
    )
    registry.register(
        Tool(
            name="count_text",
            description="Count characters, words, lines, and sentences in a short piece of text.",
            parameters={
                "type": "object",
                "properties": {
                    "text": {"type": "string", "description": "Text to measure.", "maxLength": 50000}
                },
                "required": ["text"],
                "additionalProperties": False,
            },
            permission="text.read",
            handler=tool_count_text,
        )
    )
    return registry
