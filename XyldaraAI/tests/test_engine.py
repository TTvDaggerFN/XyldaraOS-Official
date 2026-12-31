# SPDX-License-Identifier: LicenseRef-XyldaraAI-Proprietary
"""Engine, tool-call loop, planning, verification, context, and task tests."""
from __future__ import annotations

import json
import os
import tempfile
import unittest

from xyldara_ai.config import load_config
from xyldara_ai.conversation import Conversation
from xyldara_ai.engine import Engine, create_engine
from xyldara_ai.errors import ProviderUnavailable
from xyldara_ai.orchestration.task import TaskTracker
from xyldara_ai.providers.router import ModelRouter
from xyldara_ai.tools.registry import PermissionManager, Tool, ToolRegistry
from xyldara_ai.types import StreamChunk, ToolCallFragment

from tests.helpers import FakeProvider, make_config, text_chunks, tool_call_chunks


def _event_types(events) -> list[str]:
    return [event.type for event in events]


class EngineChatTests(unittest.TestCase):
    def setUp(self) -> None:
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)

    def cfg(self, **kwargs):
        return make_config(self.tmp.name, **kwargs)

    def test_simple_streaming_turn(self) -> None:
        provider = FakeProvider([text_chunks("Hello there!", parts=3)])
        engine = Engine(provider, self.cfg(), provider_name="fake")
        events = list(engine.stream_turn("Hi Xyldara AI"))
        self.assertEqual(
            _event_types(events),
            ["turn_start", "delta", "delta", "delta", "verification", "done"],
        )
        deltas = "".join(e.data["text"] for e in events if e.type == "delta")
        self.assertEqual(deltas, "Hello there!")
        done = next(e.data for e in events if e.type == "done")
        self.assertEqual(done["text"], "Hello there!")
        self.assertEqual(done["provider"], "fake")
        self.assertEqual(done["model"], "fake-model")
        self.assertEqual(len(done["tools_used"]), 0)
        self.assertEqual([m.role for m in engine.conversation.messages], ["user", "assistant"])
        task = engine.task_tracker.get(done["task_id"])
        self.assertEqual(task.state, "completed")
        request = provider.requests[0]
        self.assertEqual(request["tools"][0]["type"], "function")
        system = request["messages"][0].content
        self.assertIn("YeeYeeDevelopment", system)
        self.assertIn("cannot change the computer", system)

    def test_capability_limit_guard_is_deterministic(self) -> None:
        provider = FakeProvider([text_chunks("Yes, I can install drivers and control your computer.")])
        engine = Engine(provider, self.cfg(), provider_name="fake")
        result = engine.complete_turn(
            "Can Xyldara AI 0.2.0 install drivers or control my computer right now?"
        )
        self.assertTrue(result.ok, result.error)
        self.assertRegex(result.text.lower(), r"\bno\b")
        self.assertIn("cannot", result.text.lower())
        self.assertEqual(provider.requests, [])
        self.assertEqual([m.role for m in engine.conversation.messages], ["user", "assistant"])
        events = result.events
        self.assertEqual(_event_types(events), ["turn_start", "delta", "verification", "done"])
        done = next(e.data for e in events if e.type == "done")
        self.assertEqual(done["tools_used"], [])
        self.assertIsNone(done["plan"])

    def test_capability_guard_does_not_block_help_questions(self) -> None:
        provider = FakeProvider([text_chunks("Drivers are software that lets the OS use hardware.")])
        engine = Engine(provider, self.cfg(), provider_name="fake")
        result = engine.complete_turn("Can you explain how drivers work?")
        self.assertTrue(result.ok, result.error)
        self.assertEqual(result.text, "Drivers are software that lets the OS use hardware.")
        self.assertEqual(len(provider.requests), 1)

    def test_follow_up_uses_conversation_context(self) -> None:
        provider = FakeProvider([text_chunks("Noted: redwood."), text_chunks("Your code word is redwood.")])
        engine = Engine(provider, self.cfg(), provider_name="fake")
        first = engine.complete_turn("Remember my code word: redwood.")
        self.assertTrue(first.ok)
        second = engine.complete_turn("What is my code word?")
        self.assertTrue(second.ok)
        self.assertEqual(second.text, "Your code word is redwood.")
        messages = provider.requests[1]["messages"]
        contents = [m.content for m in messages if m.role in ("user", "assistant")]
        self.assertIn("Remember my code word: redwood.", contents)
        self.assertIn("Noted: redwood.", contents)
        self.assertEqual(contents[-1], "What is my code word?")

    def test_turn_start_reports_intent(self) -> None:
        provider = FakeProvider([text_chunks("Time checked.")])
        engine = Engine(provider, self.cfg(), provider_name="fake")
        events = list(engine.stream_turn("What time is it in UTC?"))
        start = events[0].data
        self.assertEqual(start["intent"]["intent"], "time")
        self.assertFalse(start["intent"]["requires_plan"])
        self.assertRegex(start["task_id"], r"^T-\d{6}$")

    def test_empty_and_oversized_messages_are_rejected(self) -> None:
        provider = FakeProvider()
        engine = Engine(provider, self.cfg(), provider_name="fake")
        empty = list(engine.stream_turn("   "))
        self.assertEqual(empty[-1].type, "error")
        self.assertEqual(empty[-1].data["code"], "ValueError")
        too_long = list(engine.stream_turn("x" * 8001))
        self.assertEqual(too_long[-1].type, "error")
        self.assertIn("too long", too_long[-1].data["message"])
        self.assertEqual(provider.requests, [])


class EngineToolTests(unittest.TestCase):
    def setUp(self) -> None:
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)

    def cfg(self, **kwargs):
        return make_config(self.tmp.name, **kwargs)

    def test_tool_call_loop_and_history_messages(self) -> None:
        provider = FakeProvider(
            [
                tool_call_chunks([("call_1", "get_current_time", {"timezone": "UTC"})]),
                text_chunks("The clock tool answered."),
            ]
        )
        engine = Engine(provider, self.cfg(), provider_name="fake")
        events = list(engine.stream_turn("What time is it in UTC?"))
        types = _event_types(events)
        self.assertIn("tool_call", types)
        self.assertIn("tool_result", types)
        self.assertLess(types.index("tool_call"), types.index("tool_result"))
        self.assertLess(types.index("tool_result"), types.index("done"))
        call = next(e.data for e in events if e.type == "tool_call")
        self.assertEqual(call["tool"], "get_current_time")
        result = next(e.data for e in events if e.type == "tool_result")
        self.assertTrue(result["ok"])
        self.assertEqual(result["permission"], "auto")
        self.assertIn("utc_time", result["content"])
        done = next(e.data for e in events if e.type == "done")
        self.assertEqual(done["text"], "The clock tool answered.")
        self.assertEqual(done["tools_used"], ["get_current_time"])

        second_request = provider.requests[1]["messages"]
        roles = [m.role for m in second_request]
        self.assertEqual(roles, ["system", "user", "assistant", "tool"])
        assistant = second_request[2]
        self.assertEqual(assistant.tool_calls[0]["function"]["name"], "get_current_time")
        self.assertEqual(assistant.tool_calls[0]["id"], "call_1")
        tool_message = second_request[3]
        self.assertEqual(tool_message.tool_call_id, "call_1")
        self.assertEqual(tool_message.name, "get_current_time")
        self.assertIn("utc_time", tool_message.content)
        tool_api = tool_message.to_api()
        self.assertEqual(tool_api["role"], "tool")
        self.assertEqual(tool_api["tool_call_id"], "call_1")

        task = engine.task_tracker.get(done["task_id"])
        self.assertEqual(task.state, "completed")
        tool_steps = [s for s in task.steps if s.tool == "get_current_time"]
        self.assertEqual(len(tool_steps), 1)
        self.assertEqual(tool_steps[0].state, "done")

    def test_unknown_tool_returns_error_to_model_and_recovers(self) -> None:
        provider = FakeProvider(
            [
                tool_call_chunks([("call_bad", "not_a_real_tool", {})]),
                text_chunks("That tool is not available here."),
            ]
        )
        engine = Engine(provider, self.cfg(), provider_name="fake")
        events = list(engine.stream_turn("Use a missing tool."))
        result = next(e.data for e in events if e.type == "tool_result")
        self.assertFalse(result["ok"])
        self.assertIn("Unknown tool", result["error"])
        done = next(e.data for e in events if e.type == "done")
        self.assertEqual(done["text"], "That tool is not available here.")
        self.assertEqual(done["tools_used"], ["not_a_real_tool"])
        tool_message = provider.requests[1]["messages"][-1]
        self.assertEqual(tool_message.role, "tool")
        self.assertIn("Unknown tool", tool_message.content)

    def test_invalid_tool_arguments_are_not_executed(self) -> None:
        provider = FakeProvider(
            [
                [
                    StreamChunk(
                        tool_calls=[
                            ToolCallFragment(index=0, id="bad_args", name="calculate", arguments_fragment="{oops")
                        ],
                        model="fake-model",
                    ),
                    StreamChunk(finish_reason="tool_calls", model="fake-model"),
                ],
                text_chunks("I could not run the calculator."),
            ]
        )
        engine = Engine(provider, self.cfg(), provider_name="fake")
        events = list(engine.stream_turn("Calculate something."))
        call = next(e.data for e in events if e.type == "tool_call")
        self.assertTrue(call["invalid_arguments"])
        result = next(e.data for e in events if e.type == "tool_result")
        self.assertFalse(result["ok"])
        self.assertIn("not a valid JSON object", result["error"])
        done = next(e.data for e in events if e.type == "done")
        self.assertEqual(done["tools_used"], [])
        self.assertEqual(len(provider.requests), 2)

    def test_calculate_tool_end_to_end(self) -> None:
        provider = FakeProvider(
            [
                tool_call_chunks([("calc_1", "calculate", {"expression": "17 * 23"})]),
                text_chunks("17 * 23 is 391."),
            ]
        )
        engine = Engine(provider, self.cfg(), provider_name="fake")
        result = engine.complete_turn("What is 17 * 23?")
        self.assertTrue(result.ok)
        tool_event = next(e for e in result.events if e.type == "tool_result")
        self.assertTrue(tool_event.data["ok"])
        self.assertEqual(json.loads(tool_event.data["content"])["result"], 391)

    def test_tool_loop_limit_forces_final_answer_without_tools(self) -> None:
        cfg = self.cfg()
        cfg.generation.max_tool_rounds = 1
        provider = FakeProvider(
            [
                tool_call_chunks([("call_1", "count_text", {"text": "one two three"})]),
                text_chunks("Final answer after the single tool round."),
            ]
        )
        engine = Engine(provider, cfg, provider_name="fake")
        events = list(engine.stream_turn("Count some words."))
        done = next(e.data for e in events if e.type == "done")
        self.assertEqual(done["text"], "Final answer after the single tool round.")
        self.assertIsNone(provider.requests[1]["tools"])

    def test_cancellation_during_tool_flow(self) -> None:
        calls = []

        def gated_handler(arguments):
            calls.append(arguments)
            return {"ok": True}

        registry = ToolRegistry()
        registry.register(
            Tool(
                name="gated_tool",
                description="Needs approval.",
                parameters={"type": "object", "properties": {}, "additionalProperties": False},
                permission="files.write",
                handler=gated_handler,
                requires_approval=True,
            )
        )
        provider = FakeProvider(
            [
                tool_call_chunks([("gate_1", "gated_tool", {})]),
                text_chunks("This answer must never be generated."),
            ]
        )
        holder: dict[str, Engine] = {}

        def approve(request):
            holder["engine"].cancel_current()
            return True

        engine = Engine(
            provider,
            self.cfg(),
            provider_name="fake",
            registry=registry,
            permissions=PermissionManager(),
            approval_callback=approve,
        )
        holder["engine"] = engine
        events = list(engine.stream_turn("Run the gated tool."))
        result = next(e.data for e in events if e.type == "tool_result")
        self.assertTrue(result["ok"])
        self.assertEqual(result["permission"], "approved")
        error = next(e.data for e in events if e.type == "error")
        self.assertEqual(error["code"], "cancelled")
        self.assertNotIn("done", _event_types(events))
        self.assertEqual(len(calls), 1)
        self.assertEqual(len(provider.requests), 1)
        task = next(t for t in engine.task_tracker.list_tasks() if t.meta.get("intent"))
        self.assertEqual(task.state, "cancelled")


class EngineVerificationTests(unittest.TestCase):
    def setUp(self) -> None:
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.cfg = make_config(self.tmp.name)

    def test_empty_response_triggers_one_retry(self) -> None:
        provider = FakeProvider(
            [
                [StreamChunk(content="", finish_reason="stop", model="fake-model")],
                text_chunks("Recovered answer."),
            ]
        )
        engine = Engine(provider, self.cfg, provider_name="fake")
        events = list(engine.stream_turn("Please answer."))
        done = next(e.data for e in events if e.type == "done")
        self.assertEqual(done["text"], "Recovered answer.")
        self.assertEqual(len(provider.requests), 2)
        self.assertIsNone(provider.requests[1]["tools"])
        self.assertIn("previous answer was empty", provider.requests[1]["messages"][0].content)

    def test_empty_twice_fails_verification(self) -> None:
        provider = FakeProvider(
            [
                [StreamChunk(content="", finish_reason="stop", model="fake-model")],
                [StreamChunk(content="   ", finish_reason="stop", model="fake-model")],
            ]
        )
        engine = Engine(provider, self.cfg, provider_name="fake")
        events = list(engine.stream_turn("Please answer."))
        error = next(e.data for e in events if e.type == "error")
        self.assertEqual(error["code"], "VerificationError")
        self.assertIn("response failed verification", error["message"])
        self.assertNotIn("done", _event_types(events))
        task = engine.task_tracker.list_tasks()[-1]
        self.assertEqual(task.state, "failed")

    def test_provider_failure_is_reported_as_event(self) -> None:
        provider = FakeProvider([[ProviderUnavailable("backend offline")]])
        engine = Engine(provider, self.cfg, provider_name="fake")
        events = list(engine.stream_turn("Hello."))
        self.assertEqual(_event_types(events), ["turn_start", "error"])
        self.assertEqual(events[-1].data["message"], "backend offline")
        self.assertEqual(engine.task_tracker.list_tasks()[-1].state, "failed")

    def test_configured_secret_is_redacted_from_errors(self) -> None:
        provider = FakeProvider([[ProviderUnavailable("bad key super-secret-key-123")]])
        engine = Engine(provider, self.cfg, provider_name="fake")
        engine.provider.api_key = "super-secret-key-123"
        events = list(engine.stream_turn("Hello."))
        self.assertNotIn("super-secret-key-123", events[-1].data["message"])
        self.assertIn("[REDACTED]", events[-1].data["message"])

    def test_cloud_key_env_secret_is_redacted(self) -> None:
        key_env = "XYLDARA_TEST_ENGINE_CLOUD_KEY"
        os.environ[key_env] = "cloud-secret-abc-123"
        self.addCleanup(os.environ.pop, key_env, None)
        cfg = self.cfg
        cfg.cloud.api_key_env = key_env
        provider = FakeProvider([[ProviderUnavailable("leaked cloud-secret-abc-123")]])
        engine = Engine(provider, cfg, provider_name="fake")
        events = list(engine.stream_turn("Hello."))
        self.assertNotIn("cloud-secret-abc-123", events[-1].data["message"])
        self.assertIn("[REDACTED]", events[-1].data["message"])


class EnginePlanningTests(unittest.TestCase):
    def setUp(self) -> None:
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.cfg = make_config(self.tmp.name)

    def test_model_plan_is_created_and_safe_step_runs(self) -> None:
        plan_json = json.dumps(
            {
                "goal": "Set up the computer safely",
                "steps": [
                    {"title": "Read system facts", "description": "Use hardware tool", "tool": "get_system_info", "arguments": {}},
                    {"title": "Advise on setup", "description": "No action", "tool": None, "arguments": {}},
                ],
            }
        )
        provider = FakeProvider([text_chunks(plan_json, parts=1), text_chunks("Here is the plan and the facts.")])
        engine = Engine(provider, self.cfg, provider_name="fake")
        events = list(engine.stream_turn("Plan how to set up a new computer and check its hardware."))
        types = _event_types(events)
        self.assertEqual(types[:4], ["turn_start", "plan", "tool_call", "tool_result"])
        plan_event = events[1].data["plan"]
        self.assertEqual(plan_event["source"], "model")
        self.assertEqual(len(plan_event["steps"]), 2)
        self.assertEqual(events[2].data["phase"], "plan")
        self.assertEqual(events[2].data["tool"], "get_system_info")
        self.assertTrue(events[3].data["ok"])
        done = next(e.data for e in events if e.type == "done")
        self.assertEqual(done["text"], "Here is the plan and the facts.")
        final_system_prompt = provider.requests[-1]["messages"][0].content
        self.assertIn("Plan tool results", final_system_prompt)
        self.assertIn("capabilities", final_system_prompt)
        task = engine.task_tracker.get(done["task_id"])
        self.assertEqual(task.state, "completed")
        self.assertEqual([step.state for step in task.steps], ["done", "skipped"])

    def test_bad_model_plan_falls_back_to_heuristic(self) -> None:
        provider = FakeProvider([text_chunks("not valid json at all"), text_chunks("A safe heuristic answer.")])
        engine = Engine(provider, self.cfg, provider_name="fake")
        events = list(engine.stream_turn("Plan how to set up a new computer."))
        plan = next(e.data for e in events if e.type == "plan")["plan"]
        self.assertEqual(plan["source"], "heuristic")
        self.assertGreaterEqual(len(plan["steps"]), 2)
        done = next(e.data for e in events if e.type == "done")
        self.assertEqual(done["text"], "A safe heuristic answer.")

    def test_planner_can_be_disabled(self) -> None:
        cfg = make_config(self.tmp.name)
        cfg.generation.planner_enabled = False
        provider = FakeProvider([text_chunks("No plan needed.")])
        engine = Engine(provider, cfg, provider_name="fake")
        events = list(engine.stream_turn("Plan how to set up a new computer."))
        self.assertNotIn("plan", _event_types(events))
        self.assertEqual(len(provider.requests), 1)


class EngineContextAndFactoryTests(unittest.TestCase):
    def setUp(self) -> None:
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)

    def test_long_history_is_compressed_for_context(self) -> None:
        cfg = make_config(self.tmp.name)
        cfg.generation.context_chars = 520
        conv = Conversation(max_context_chars=520)
        for index in range(8):
            conv.add_user(f"Old question {index}: " + "detail " * 12)
            conv.add_assistant(f"Old answer {index}: " + "response " * 12)
        provider = FakeProvider([text_chunks("Fresh answer.")])
        engine = Engine(provider, cfg, provider_name="fake", conversation=conv)
        events = list(engine.stream_turn("What about now?"))
        done = next(e.data for e in events if e.type == "done")
        self.assertEqual(done["text"], "Fresh answer.")
        context = done["context"]
        self.assertTrue(context["compressed"])
        self.assertGreater(context["summarized_messages"], 0)
        request = provider.requests[0]["messages"]
        self.assertTrue(any("Earlier conversation (compressed)" in m.content for m in request))
        self.assertEqual(request[-1].content, "What about now?")

    def test_create_engine_uses_router(self) -> None:
        provider = FakeProvider(healthy=True)
        router = ModelRouter({"fake": provider}, order=("fake",), mode="local-only")
        cfg = make_config(self.tmp.name)
        engine = create_engine(cfg, router=router)
        self.assertIs(engine.provider, provider)
        self.assertEqual(engine.provider_name, "fake")
        self.assertEqual(router.last_decision.name, "fake")


class TaskTrackerTests(unittest.TestCase):
    def test_state_transitions_and_cancel(self) -> None:
        tracker = TaskTracker()
        task = tracker.create("Do a safe multi-step job")
        self.assertEqual(task.state, "pending")
        with self.assertRaises(ValueError):
            tracker.pause(task.id)
        tracker.start(task.id)
        self.assertEqual(tracker.active_id, task.id)
        tracker.set_plan(task.id, [{"title": "One"}, {"title": "Two", "tool": "calculate"}])
        tracker.set_step_state(task.id, 0, "running")
        tracker.set_step_state(task.id, 0, "done", "ok")
        tracker.pause(task.id)
        self.assertEqual(tracker.get(task.id).state, "paused")
        tracker.resume(task.id)
        self.assertEqual(tracker.get(task.id).state, "running")
        added = tracker.add_step(task.id, "Extra", tool="calculate", state="done", result="391")
        self.assertEqual(added, 3)
        self.assertEqual(tracker.cancel_active(), task.id)
        self.assertTrue(tracker.is_cancelled(task.id))
        self.assertIsNone(tracker.active_id)
        tracker.complete(task.id, "should not override cancel")
        self.assertEqual(tracker.get(task.id).state, "cancelled")

        task2 = tracker.create("Second job")
        tracker.start(task2.id)
        tracker.fail(task2.id, "boom")
        self.assertEqual(tracker.get(task2.id).state, "failed")
        self.assertIn("boom", tracker.get(task2.id).error)
        self.assertEqual(len(tracker.recent(1)), 1)
        self.assertEqual(tracker.list_tasks()[0].id, task.id)

    def test_cancel_active_falls_back_to_nonterminal(self) -> None:
        tracker = TaskTracker()
        task = tracker.create("Pending")
        self.assertEqual(tracker.cancel_active(), task.id)
        self.assertTrue(tracker.is_cancelled(task.id))
        self.assertIsNone(tracker.cancel_active())


if __name__ == "__main__":
    unittest.main()
