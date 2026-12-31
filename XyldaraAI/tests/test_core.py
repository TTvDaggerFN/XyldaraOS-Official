# SPDX-License-Identifier: LicenseRef-XyldaraAI-Proprietary
"""Tests for config, NLU, prompts, structured output, verifier, and conversation."""
from __future__ import annotations

import json
import os
import tempfile
import unittest
from pathlib import Path

from xyldara_ai import __version__, identity_line
from xyldara_ai.config import GenerationConfig, PersonalityConfig, load_config
from xyldara_ai.conversation import Conversation
from xyldara_ai.errors import ConfigError, StructuredOutputError
from xyldara_ai.orchestration.planner import Planner
from xyldara_ai.prompts import build_system_prompt
from xyldara_ai.reasoning.nlu import Intent, classify_intent
from xyldara_ai.reasoning.structured import extract_json_object
from xyldara_ai.reasoning.summarizer import summarize_extractive
from xyldara_ai.reasoning.verifier import clean_response, verify_response
from xyldara_ai.types import ChatMessage, StreamChunk

from tests.helpers import FakeProvider, text_chunks


class ConfigTests(unittest.TestCase):
    def test_defaults_and_identity(self) -> None:
        cfg = load_config(env={})
        self.assertEqual(cfg.provider, "auto")
        self.assertEqual(cfg.mode, "local-only")
        self.assertTrue(cfg.llama_cpp.managed)
        self.assertEqual(cfg.llama_cpp.port, 18081)
        self.assertFalse(cfg.cloud.enabled)
        self.assertEqual(cfg.cloud.model, "")
        self.assertEqual(__version__, "0.2.0")
        self.assertIn("YeeYeeDevelopment", identity_line())

    def test_env_overrides_and_validation(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            env = {
                "XYLDARA_AI_CACHE_DIR": tmp,
                "XYLDARA_AI_PROVIDER": "ollama",
                "XYLDARA_AI_MODE": "auto",
                "XYLDARA_AI_LLAMA_URL": "http://127.0.0.1:19001",
                "XYLDARA_AI_MAX_TOKENS": "64",
                "XYLDARA_AI_TEMPERATURE": "0.1",
                "XYLDARA_AI_WEB_PORT": "3100",
            }
            cfg = load_config(env=env)
            self.assertEqual(cfg.provider, "ollama")
            self.assertEqual(cfg.mode, "auto")
            self.assertEqual(cfg.llama_cpp.port, 19001)
            self.assertEqual(cfg.generation.max_tokens, 64)
            self.assertAlmostEqual(cfg.generation.temperature, 0.1)
            self.assertEqual(cfg.web.port, 3100)
        with self.assertRaises(ConfigError):
            load_config(env={"XYLDARA_AI_MODE": "cloud-preferred"})
        with self.assertRaises(ConfigError):
            load_config(env={"XYLDARA_AI_PROVIDER": "unknown"})
        with self.assertRaises(ConfigError):
            load_config(env={"XYLDARA_AI_MAX_TOKENS": "zero"})
        with self.assertRaises(ConfigError):
            load_config(env={"XYLDARA_AI_TEMPERATURE": "5"})

    def test_json_config_file_and_relative_model(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            (root / "models").mkdir()
            model = root / "models" / "demo.gguf"
            model.write_bytes(b"GGUF")
            config_file = root / "config.json"
            config_file.write_text(
                json.dumps(
                    {
                        "provider": "llama.cpp",
                        "llama_cpp": {"managed": False, "model": "models/demo.gguf", "port": 18123},
                        "generation": {"max_tokens": 48},
                        "personality": {"style": "concise", "humor": False},
                    }
                ),
                encoding="utf-8",
            )
            cfg = load_config(config_file, env={"XYLDARA_AI_CACHE_DIR": str(root / "cache")})
            self.assertEqual(cfg.provider, "llama.cpp")
            self.assertFalse(cfg.llama_cpp.managed)
            self.assertEqual(cfg.model_path(), model.resolve())
            self.assertEqual(cfg.generation.max_tokens, 48)
            self.assertEqual(cfg.personality.style, "concise")
            self.assertFalse(cfg.personality.humor)
            self.assertEqual(cfg.llama_cpp.port, 18123)

    def test_cloud_config_validation_and_public_view(self) -> None:
        key_env = "XYLDARA_TEST_CORE_CLOUD_KEY"
        os.environ[key_env] = "core-cloud-secret-123"
        self.addCleanup(os.environ.pop, key_env, None)
        with tempfile.TemporaryDirectory() as tmp:
            env = {
                "XYLDARA_AI_CACHE_DIR": tmp,
                "XYLDARA_AI_CLOUD_ENABLED": "1",
                "XYLDARA_AI_CLOUD_URL": "https://cloud.example.test/v1",
                "XYLDARA_AI_CLOUD_MODEL": "cloud-test-model",
                "XYLDARA_AI_CLOUD_API_KEY_ENV": key_env,
                "XYLDARA_AI_MODE": "cloud-preferred",
            }
            cfg = load_config(env=env)
            self.assertTrue(cfg.cloud.enabled)
            self.assertEqual(cfg.cloud.base_url, "https://cloud.example.test/v1")
            self.assertEqual(cfg.cloud.model, "cloud-test-model")
            self.assertEqual(cfg.cloud.api_key_env, key_env)
            public = json.dumps(cfg.public_dict())
            self.assertIn('"key_configured": true', public)
            self.assertNotIn("core-cloud-secret-123", public)
        with self.assertRaises(ConfigError):
            load_config(env={"XYLDARA_AI_CLOUD_ENABLED": "1"})
        with self.assertRaises(ConfigError):
            load_config(
                env={
                    "XYLDARA_AI_CLOUD_ENABLED": "1",
                    "XYLDARA_AI_CLOUD_MODEL": "m",
                    "XYLDARA_AI_CLOUD_URL": "https://user:pass@cloud.example.test/v1",
                }
            )
        with self.assertRaises(ConfigError):
            load_config(
                env={
                    "XYLDARA_AI_PROVIDER": "cloud",
                    "XYLDARA_AI_MODE": "local-only",
                    "XYLDARA_AI_CLOUD_ENABLED": "1",
                    "XYLDARA_AI_CLOUD_MODEL": "m",
                }
            )
        with self.assertRaises(ConfigError):
            load_config(env={"XYLDARA_AI_PROVIDER": "cloud", "XYLDARA_AI_MODE": "auto"})

    def test_missing_config_file(self) -> None:
        with self.assertRaises(ConfigError):
            load_config("/definitely/not/here.json", env={})


class NluTests(unittest.TestCase):
    def test_intents(self) -> None:
        self.assertEqual(classify_intent("Hello!").intent, Intent.GREETING.value)
        self.assertEqual(classify_intent("Who are you?").intent, Intent.IDENTITY.value)
        self.assertEqual(classify_intent("What can you do?").intent, Intent.CAPABILITIES.value)
        time_result = classify_intent("What time is it in UTC?")
        self.assertEqual(time_result.intent, Intent.TIME.value)
        self.assertFalse(time_result.requires_plan)
        math_result = classify_intent("What is 17 * 23?")
        self.assertEqual(math_result.intent, Intent.MATH.value)
        self.assertEqual(math_result.entities.get("expression"), "17 * 23")
        self.assertEqual(classify_intent("Check my system specs").intent, Intent.SYSTEM_INFO.value)
        self.assertEqual(classify_intent("Write a Python function to sort a list").intent, Intent.CODING.value)
        self.assertEqual(classify_intent("Generate an image of a mountain").intent, Intent.IMAGE.value)
        self.assertEqual(classify_intent("Remember that I like tea").intent, Intent.MEMORY.value)

    def test_planning_hint(self) -> None:
        result = classify_intent("Plan how to set up a new computer and check its hardware.")
        self.assertEqual(result.intent, Intent.PLANNING.value)
        self.assertTrue(result.requires_plan)
        self.assertIn("plan", result.entities["actions"])
        self.assertFalse(classify_intent("Why is the sky blue?").requires_plan)
        self.assertEqual(classify_intent("").confidence, 0.0)


class StructuredOutputTests(unittest.TestCase):
    def test_extract_from_fenced_and_prose(self) -> None:
        self.assertEqual(extract_json_object('```json\n{"a": 1}\n```'), {"a": 1})
        text = 'Here is the plan:\n{"goal": "x", "note": "brace } inside", "steps": []}\nDone.'
        self.assertEqual(extract_json_object(text)["note"], "brace } inside")
        self.assertEqual(extract_json_object('prefix {"nested": {"a": [1, 2]}} suffix'), {"nested": {"a": [1, 2]}})

    def test_rejects_non_objects_and_bad_json(self) -> None:
        for bad in ("", "no json here", "[1, 2, 3]", '{"broken": ', "```json\n[]\n```"):
            with self.assertRaises(StructuredOutputError):
                extract_json_object(bad)


class VerifierTests(unittest.TestCase):
    def test_clean_and_verify(self) -> None:
        self.assertEqual(clean_response("  Hi<|im_end|>\r\n\r\n"), "Hi")
        self.assertTrue(verify_response("A useful answer.").ok)
        self.assertFalse(verify_response("   ").ok)
        self.assertFalse(verify_response("token=supersecret123", forbidden_secrets=["supersecret123"]).ok)
        raw_tokens = verify_response("Hello<|im_start|>")
        self.assertFalse(raw_tokens.ok)
        self.assertEqual(raw_tokens.text, "Hello")


class ConversationTests(unittest.TestCase):
    def _conv(self, budget: int = 5200) -> Conversation:
        conv = Conversation(max_context_chars=budget)
        for index in range(6):
            conv.add_user(f"User question number {index} with some details about topic {index}.")
            conv.add_assistant(f"Assistant answer number {index} with a helpful response about topic {index}.")
        return conv

    def test_context_keeps_latest_and_compresses_older(self) -> None:
        conv = self._conv(budget=650)
        conv.add_user("What did I ask first?")
        messages, info = conv.build_context("SYSTEM PROMPT")
        self.assertTrue(info["compressed"])
        self.assertGreater(info["summarized_messages"], 0)
        self.assertEqual(messages[0].role, "system")
        self.assertTrue(any("Earlier conversation (compressed)" in m.content for m in messages[1:3]))
        self.assertEqual(messages[-1].content, "What did I ask first?")
        self.assertLessEqual(info["context_chars"], 650)

    def test_extractive_summary_is_bounded_and_faithful(self) -> None:
        messages = [
            ChatMessage(role="user", content="My project is called Bluebird."),
            ChatMessage(role="assistant", content="Noted. Bluebird is the project."),
        ]
        summary = summarize_extractive(messages, max_chars=300)
        self.assertIn("User: My project is called Bluebird.", summary)
        self.assertLessEqual(len(summary), 300)
        self.assertLessEqual(len(summarize_extractive(messages, max_chars=160)), 160)

    def test_export_import_roundtrip(self) -> None:
        conv = self._conv(budget=900)
        raw = conv.export_dict()
        restored = Conversation.from_dict(raw)
        self.assertEqual(restored.export_dict()["messages"], raw["messages"])
        with tempfile.TemporaryDirectory() as tmp:
            path = conv.save_json(Path(tmp) / "session.json")
            loaded = Conversation.load_json(path)
            self.assertEqual(len(loaded.messages), len(conv.messages))
        with self.assertRaises(ValueError):
            Conversation.from_dict({"format": "wrong"})


class PromptTests(unittest.TestCase):
    def test_identity_style_and_limits(self) -> None:
        prompt = build_system_prompt(PersonalityConfig(style="concise", humor=False), current_time="2026-12-27 06:00 UTC")
        self.assertIn("Xyldara AI", prompt)
        self.assertIn("YeeYeeDevelopment", prompt)
        self.assertIn("0.2.0", prompt)
        self.assertIn("Very concise", prompt)
        self.assertIn("Do not use jokes", prompt)
        self.assertIn("cannot change the computer", prompt)
        self.assertIn("2026-12-27 06:00 UTC", prompt)
        self.assertNotIn("Very concise", build_system_prompt(PersonalityConfig(style="friendly"), current_time="x"))
        with_plan = build_system_prompt(plan_context="Plan tool results:\n- time")
        self.assertIn("Plan tool results", with_plan)


class PlannerTests(unittest.TestCase):
    def test_heuristic_plan(self) -> None:
        planner = Planner(None)
        plan = planner.heuristic_plan(
            "Plan how to set up a new computer and check its hardware.",
            {"get_system_info", "get_current_time"},
        )
        self.assertEqual(plan.source, "heuristic")
        self.assertGreaterEqual(len(plan.steps), 3)
        self.assertEqual(plan.steps[0].tool, "get_system_info")

    def test_model_plan_parses_fenced_json_and_maps_tools(self) -> None:
        provider = FakeProvider(
            [
                text_chunks(
                    '```json\n{"goal":"Check the machine","steps":['
                    '{"title":"Read hardware facts","description":"Use the hardware tool","tool":"Hardware diagnostic tool","arguments":{}},'
                    '{"title":"Explain the result","description":"No action","tool":null},'
                    '{"title":"Read the clock","tool":"clock","arguments":{}}]}\n```'
                )
            ]
        )
        planner = Planner(provider)
        plan = planner.plan(
            "Plan how to check hardware and tell the time.",
            available_tools=["get_system_info", "get_current_time", "calculate"],
        )
        self.assertEqual(plan.source, "model")
        self.assertEqual(plan.goal, "Check the machine")
        self.assertEqual([step.tool for step in plan.steps], ["get_system_info", None, "get_current_time"])
        self.assertEqual(provider.requests[0]["response_format"], {"type": "json_object"})
        self.assertIsNone(provider.requests[0]["tools"])
        self.assertIn("XYLDARA OS", provider.requests[0]["messages"][0].content)

    def test_model_plan_maps_step_text_and_ignores_unknown_tools(self) -> None:
        provider = FakeProvider(
            [
                text_chunks(
                    json.dumps(
                        {
                            "goal": "Check and advise",
                            "steps": [
                                {"title": "Check hardware", "description": "Read local system facts", "tool": "hardware check tool"},
                                {"title": "Open browser", "description": "Download software online", "tool": "internet connection"},
                                {"title": "Install XYLDARA OS", "description": "Install the system on the computer", "tool": "calculate"},
                                {"title": "Tell the time", "description": "Use clock helper", "tool": ["clock"]},
                            ],
                        }
                    )
                )
            ]
        )
        plan = Planner(provider).plan("Check hardware and advise.", available_tools=["get_system_info", "get_current_time"])
        self.assertEqual(plan.source, "model")
        self.assertEqual([step.tool for step in plan.steps], ["get_system_info", None, None, "get_current_time"])

    def test_plan_falls_back_when_model_returns_garbage(self) -> None:
        provider = FakeProvider([text_chunks("I cannot make JSON today.")])
        planner = Planner(provider)
        plan = planner.plan("Plan how to set up a new computer.", available_tools=["get_system_info"])
        self.assertEqual(plan.source, "heuristic")
        self.assertGreaterEqual(len(plan.steps), 2)

    def test_model_plan_rejects_empty_steps(self) -> None:
        provider = FakeProvider([text_chunks('{"goal":"x","steps":[]}')])
        planner = Planner(provider)
        plan = planner.plan("Plan how to set up a new computer.", available_tools=["get_system_info"])
        self.assertEqual(plan.source, "heuristic")


if __name__ == "__main__":
    unittest.main()
