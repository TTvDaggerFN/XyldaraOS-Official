# SPDX-License-Identifier: LicenseRef-YeeYeeAI-Proprietary
"""Tests for bundled tools, validation, and permission enforcement."""
from __future__ import annotations

import json
import unittest
from datetime import datetime, timezone

from yeeyee_ai import __version__
from yeeyee_ai.errors import ToolError
from yeeyee_ai.tools.builtin import make_default_registry
from yeeyee_ai.tools.registry import PermissionManager, Tool, ToolRegistry


class BuiltinToolTests(unittest.TestCase):
    def setUp(self) -> None:
        self.registry = make_default_registry()
        self.permissions = PermissionManager()

    def run_tool(self, name: str, arguments: dict, callback=None):
        return self.registry.execute(name, arguments, self.permissions, callback)

    def test_default_tools_and_specs(self) -> None:
        self.assertEqual(
            self.registry.names(),
            ["calculate", "count_text", "get_current_time", "get_system_info"],
        )
        specs = self.registry.specs()
        self.assertEqual(len(specs), 4)
        for spec in specs:
            self.assertEqual(spec["type"], "function")
            self.assertIn("name", spec["function"])
            self.assertEqual(spec["function"]["parameters"]["type"], "object")
        for name in self.registry.names():
            self.assertFalse(self.registry.get(name).destructive)
            self.assertFalse(self.registry.get(name).requires_approval)

    def test_time_utc(self) -> None:
        result = self.run_tool("get_current_time", {"timezone": "UTC"})
        self.assertTrue(result.ok, result.error)
        payload = json.loads(result.content)
        self.assertEqual(payload["timezone"], "UTC")
        self.assertEqual(payload["utc_time"][-1], "Z")
        year = datetime.now(timezone.utc).year
        self.assertIn(str(year), payload["utc_time"])
        self.assertEqual(result.permission, "auto")

    def test_time_invalid_timezone(self) -> None:
        result = self.run_tool("get_current_time", {"timezone": "Mars/Olympus"})
        self.assertFalse(result.ok)
        self.assertIn("unknown IANA timezone", result.error)

    def test_calculate(self) -> None:
        result = self.run_tool("calculate", {"expression": "(17 * 23) + 2"})
        self.assertTrue(result.ok)
        self.assertEqual(json.loads(result.content)["result"], 393)
        result = self.run_tool("calculate", {"expression": "sqrt(81) + 2^3"})
        self.assertEqual(json.loads(result.content)["result"], 17)
        result = self.run_tool("calculate", {"expression": "10 / 4"})
        self.assertEqual(json.loads(result.content)["result"], 2.5)

    def test_calculate_rejects_unsafe_input(self) -> None:
        bad_expressions = [
            "__import__('os').system('id')",
            "open('/etc/passwd')",
            "(1).__class__",
            "2**100000",
            "10**100 * 10**100",
            "1 / 0",
            "sqrt(-1)",
            "abs",
            "x + 2",
            "",
        ]
        for expression in bad_expressions:
            result = self.run_tool("calculate", {"expression": expression})
            self.assertFalse(result.ok, f"expression should be rejected: {expression!r}")
        self.assertFalse(self.run_tool("calculate", {"expression": "1+1", "extra": True}).ok)
        self.assertFalse(self.run_tool("calculate", {"expression": 5}).ok)
        self.assertFalse(self.run_tool("calculate", {}).ok)

    def test_count_text(self) -> None:
        result = self.run_tool("count_text", {"text": "Hello world.\nYeeYee AI is local!"})
        self.assertTrue(result.ok)
        payload = json.loads(result.content)
        self.assertEqual(payload["words"], 6)
        self.assertEqual(payload["lines"], 2)
        self.assertEqual(payload["sentences"], 2)

    def test_system_info_is_read_only_and_honest(self) -> None:
        result = self.run_tool("get_system_info", {})
        self.assertTrue(result.ok)
        payload = json.loads(result.content)
        self.assertEqual(payload["assistant"]["name"], "YeeYee AI")
        self.assertEqual(payload["assistant"]["version"], __version__)
        self.assertFalse(payload["capabilities_0_1_0"]["cloud"])
        self.assertFalse(payload["capabilities_0_1_0"]["os_control"])
        self.assertTrue(payload["capabilities_0_1_0"]["local_chat"])
        self.assertNotIn("hostname", payload["host"])
        self.assertNotIn("username", json.dumps(payload).lower())

    def test_unknown_tool_and_argument_errors(self) -> None:
        result = self.registry.execute("not_a_tool", {}, self.permissions)
        self.assertFalse(result.ok)
        self.assertEqual(result.permission, "none")
        self.assertIn("Unknown tool", result.error)
        bad = self.run_tool("get_system_info", {"unexpected": 1})
        self.assertFalse(bad.ok)
        self.assertIn("unexpected argument", bad.error)
        non_object = self.registry.execute("calculate", "1+1", self.permissions)
        self.assertFalse(non_object.ok)
        self.assertIn("JSON object", non_object.error)


class PermissionTests(unittest.TestCase):
    def setUp(self) -> None:
        self.calls: list[dict] = []

        def handler(arguments: dict) -> dict:
            self.calls.append(arguments)
            return {"written": arguments["path"]}

        self.tool = Tool(
            name="write_demo",
            description="Write a demo file.",
            parameters={
                "type": "object",
                "properties": {"path": {"type": "string"}},
                "required": ["path"],
                "additionalProperties": False,
            },
            permission="files.write",
            handler=handler,
            requires_approval=True,
        )
        self.destructive = Tool(
            name="erase_demo",
            description="Erase a demo file.",
            parameters={"type": "object", "properties": {}, "additionalProperties": False},
            permission="system.read",
            handler=lambda args: {"erased": True},
            destructive=True,
        )
        self.registry = ToolRegistry()
        self.registry.register(self.tool)
        self.registry.register(self.destructive)

    def test_approval_required_without_callback(self) -> None:
        result = self.registry.execute("write_demo", {"path": "a.txt"}, PermissionManager(), None)
        self.assertFalse(result.ok)
        self.assertEqual(result.permission, "denied")
        self.assertIn("needs approval", result.error)
        self.assertEqual(self.calls, [])

    def test_approval_callback_accept_and_deny(self) -> None:
        seen: list[dict] = []

        def deny(request: dict) -> bool:
            seen.append(request)
            return False

        manager = PermissionManager()
        denied = self.registry.execute("write_demo", {"path": "a.txt"}, manager, deny)
        self.assertFalse(denied.ok)
        self.assertIn("User denied", denied.error)
        self.assertEqual(seen[0]["tool"], "write_demo")
        self.assertEqual(seen[0]["permission"], "files.write")
        self.assertEqual(seen[0]["arguments"], {"path": "a.txt"})
        self.assertTrue(manager.events[-1]["decision"] == "denied")

        approved = self.registry.execute("write_demo", {"path": "b.txt"}, manager, lambda request: True)
        self.assertTrue(approved.ok, approved.error)
        self.assertEqual(approved.permission, "approved")
        self.assertEqual(json.loads(approved.content), {"written": "b.txt"})
        self.assertEqual(len(self.calls), 1)

    def test_deny_list_overrides_approval(self) -> None:
        manager = PermissionManager(denied=["files.write"])
        result = self.registry.execute("write_demo", {"path": "a.txt"}, manager, lambda request: True)
        self.assertFalse(result.ok)
        self.assertEqual(result.permission, "denied")
        self.assertIn("Policy denies", result.error)

    def test_destructive_always_needs_explicit_approval(self) -> None:
        manager = PermissionManager()
        no_callback = self.registry.execute("erase_demo", {}, manager, None)
        self.assertFalse(no_callback.ok)
        self.assertIn("needs approval", no_callback.error)
        approved = self.registry.execute("erase_demo", {}, manager, lambda request: True)
        self.assertTrue(approved.ok)
        self.assertEqual(approved.permission, "approved")
        self.assertTrue(manager.events[-1]["argument_keys"] == [])

    def test_auto_allowed_scope_needs_no_callback(self) -> None:
        auto = Tool(
            name="read_demo",
            description="Read a demo value.",
            parameters={"type": "object", "properties": {}, "additionalProperties": False},
            permission="time.read",
            handler=lambda args: "ok",
        )
        registry = ToolRegistry()
        registry.register(auto)
        result = registry.execute("read_demo", {}, PermissionManager(), None)
        self.assertTrue(result.ok)
        self.assertEqual(result.permission, "auto")
        self.assertEqual(result.content, "ok")

    def test_handler_tool_error_is_reported_without_traceback(self) -> None:
        def bad_handler(arguments: dict):
            raise ToolError("expected failure")

        registry = ToolRegistry()
        registry.register(
            Tool(
                name="bad_demo",
                description="Fails cleanly.",
                parameters={"type": "object", "properties": {}},
                permission="compute",
                handler=bad_handler,
            )
        )
        result = registry.execute("bad_demo", {}, PermissionManager())
        self.assertFalse(result.ok)
        self.assertEqual(result.error, "expected failure")
        self.assertEqual(json.loads(result.content), {"error": "expected failure"})


if __name__ == "__main__":
    unittest.main()
