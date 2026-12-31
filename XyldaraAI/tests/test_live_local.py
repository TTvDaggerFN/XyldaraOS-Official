# SPDX-License-Identifier: LicenseRef-XyldaraAI-Proprietary
"""Live local inference tests. These start the pinned llama.cpp server and model.

Run with:
    XYLDARA_AI_CACHE_DIR=/path/to/cache python3 -m unittest tests.test_live_local -v

The tests skip when the pinned runtime and model are not installed, unless
XYLDARA_AI_LIVE_TESTS=1 is set (then missing prerequisites are a failure).
"""
from __future__ import annotations

import hashlib
import json
import os
import platform
import re
import time
import unittest
from datetime import datetime, timezone
from pathlib import Path

from xyldara_ai import __version__
from xyldara_ai.config import DEFAULT_LLAMA_MODEL, load_config
from xyldara_ai.conversation import Conversation
from xyldara_ai.engine import create_engine
from xyldara_ai.orchestration.task import TaskTracker

PROJECT_ROOT = Path(__file__).resolve().parent.parent
CACHE_DIR = Path(os.environ.get("XYLDARA_AI_CACHE_DIR") or (PROJECT_ROOT / ".cache")).resolve()
RUNTIME = CACHE_DIR / "llama.cpp" / "llama-server"
MODELS_DIR = CACHE_DIR / "models"


def _find_model() -> Path | None:
    preferred = MODELS_DIR / DEFAULT_LLAMA_MODEL
    if preferred.is_file():
        return preferred
    if MODELS_DIR.is_dir():
        candidates = sorted(MODELS_DIR.glob("*.gguf"))
        if candidates:
            return candidates[0]
    return None


MODEL = _find_model()
READY = RUNTIME.is_file() and os.access(RUNTIME, os.X_OK) and MODEL is not None and MODEL.is_file()
LIVE_REQUESTED = os.environ.get("XYLDARA_AI_LIVE_TESTS") == "1"


def _sha256(path: Path) -> str:
    digest = hashlib.sha256()
    with open(path, "rb") as handle:
        for block in iter(lambda: handle.read(1024 * 1024), b""):
            digest.update(block)
    return digest.hexdigest()


class LiveLocalAITests(unittest.TestCase):
    EXPECTED_TESTS = 7
    engine = None
    config = None
    results: list[dict] = []
    started_at = 0.0

    @classmethod
    def setUpClass(cls) -> None:
        if not READY:
            message = (
                "live local model prerequisites missing: need "
                f"{RUNTIME} and a GGUF in {MODELS_DIR}; run scripts/setup-local-ai.sh"
            )
            if LIVE_REQUESTED:
                raise AssertionError(message)
            raise unittest.SkipTest(message)

        env = dict(os.environ)
        env["XYLDARA_AI_CACHE_DIR"] = str(CACHE_DIR)
        cfg = load_config(
            env=env,
            overrides={"provider": "llama.cpp", "mode": "local-only", "model": str(MODEL)},
        )
        cfg.llama_cpp.port = int(os.environ.get("XYLDARA_AI_LIVE_PORT", "18082"))
        cfg.llama_cpp.managed = True
        cfg.generation.temperature = 0.1
        cfg.generation.max_tokens = 220
        cfg.generation.context_chars = 5200
        cls.config = cfg
        cls.started_at = time.perf_counter()
        cls.engine = create_engine(cfg, approval_callback=None)
        cls.results = []

    @classmethod
    def tearDownClass(cls) -> None:
        if cls.engine is None:
            return
        provider = cls.engine.provider
        manager = getattr(provider, "manager", None)
        evidence_path = os.environ.get("XYAI_LIVE_EVIDENCE")
        try:
            runtime_version = manager.runtime_version() if manager is not None else None
            evidence = {
                "product": "Xyldara AI",
                "version": __version__,
                "date_utc": datetime.now(timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ"),
                "provider": cls.engine.provider_name,
                "managed_server": bool(manager is not None and manager._process is not None),
                "llama_cpp_runtime": str(RUNTIME),
                "llama_cpp_version": runtime_version,
                "model": str(MODEL),
                "model_sha256": _sha256(MODEL),
                "model_size_bytes": MODEL.stat().st_size,
                "port": cls.config.llama_cpp.port,
                "context_size": cls.config.llama_cpp.context_size,
                "python": platform.python_version(),
                "platform": f"{platform.system()} {platform.release()} {platform.machine()}",
                "duration_seconds": round(time.perf_counter() - cls.started_at, 2),
                "expected_tests": cls.EXPECTED_TESTS,
                "tests": cls.results,
                "ok": len(cls.results) == cls.EXPECTED_TESTS and all(item["ok"] for item in cls.results),
            }
            if evidence_path:
                target = Path(evidence_path)
                target.parent.mkdir(parents=True, exist_ok=True)
                target.write_text(json.dumps(evidence, indent=2) + "\n", encoding="utf-8")
        finally:
            if manager is not None:
                manager.shutdown()

    def setUp(self) -> None:
        self.engine.conversation = Conversation(max_context_chars=self.config.generation.context_chars)
        self.engine.task_tracker = TaskTracker()
        self.engine.last_model_used = None

    def _record(self, started: float, detail: str) -> None:
        type(self).results.append(
            {
                "name": self._testMethodName,
                "ok": True,
                "detail": detail,
                "duration_ms": round((time.perf_counter() - started) * 1000.0, 1),
            }
        )

    def test_01_health_models_and_managed_server(self) -> None:
        started = time.perf_counter()
        provider = self.engine.provider
        health = provider.health()
        self.assertTrue(health.ok, health.detail)
        models = provider.list_models()
        self.assertGreaterEqual(len(models), 1)
        manager = provider.manager
        self.assertIsNotNone(manager)
        runtime_version = manager.runtime_version()
        self.assertTrue(runtime_version)
        self.assertIn("13729", runtime_version or "")
        self.assertIsNotNone(manager._process, "the fresh port should be served by a managed llama-server child")
        self.assertEqual(manager._process.poll(), None)
        detail = (
            f"port={self.config.llama_cpp.port}; runtime={runtime_version}; "
            f"models={[m.id for m in models]}; managed_pid={manager._process.pid}"
        )
        self._record(started, detail)

    def test_02_single_word_and_streaming(self) -> None:
        started = time.perf_counter()
        events = list(self.engine.stream_turn("Reply with exactly one word: pong."))
        deltas = [event.data["text"] for event in events if event.type == "delta"]
        done = next((event.data for event in events if event.type == "done"), None)
        self.assertIsNotNone(done, f"no done event: {[(e.type, e.data.get('message')) for e in events]}")
        self.assertIn("pong", done["text"].lower())
        self.assertGreaterEqual(len(deltas), 1)
        self.assertIn("verification", [event.type for event in events])
        self._record(
            started,
            f"reply={done['text']!r}; delta_chunks={len(deltas)}; duration_ms={done['duration_ms']}; "
            f"usage={done['usage']}",
        )

    def test_03_conversation_follow_up(self) -> None:
        started = time.perf_counter()
        first = self.engine.complete_turn("My name is Sam. Remember it for this chat.")
        self.assertTrue(first.ok, first.error)
        second = self.engine.complete_turn("What is my name?")
        self.assertTrue(second.ok, second.error)
        self.assertIn("sam", second.text.lower())
        self.assertGreaterEqual(len(self.engine.conversation.messages), 4)
        self._record(started, f"first={first.text!r}; second={second.text!r}")

    def test_04_get_current_time_tool(self) -> None:
        started = time.perf_counter()
        events = list(self.engine.stream_turn("What time is it in UTC? Use the get_current_time tool."))
        calls = [event.data for event in events if event.type == "tool_call"]
        results = [event.data for event in events if event.type == "tool_result"]
        done = next((event.data for event in events if event.type == "done"), None)
        self.assertIsNotNone(done, f"no done event: {[(e.type, e.data.get('message')) for e in events]}")
        self.assertTrue(any(call["tool"] == "get_current_time" for call in calls), calls)
        tool_result = next((item for item in results if item["tool"] == "get_current_time"), None)
        self.assertIsNotNone(tool_result)
        self.assertTrue(tool_result["ok"], tool_result.get("error"))
        self.assertIn("utc_time", tool_result["content"])
        self.assertTrue(re.search(r"\d{1,2}:\d{2}", done["text"]), done["text"])
        self.assertIn("get_current_time", done["tools_used"])
        self._record(started, f"reply={done['text']!r}; tool={tool_result['content']}")

    def test_05_calculate_tool(self) -> None:
        started = time.perf_counter()
        events = list(self.engine.stream_turn("What is 17 * 23? Use the calculate tool."))
        results = [event.data for event in events if event.type == "tool_result"]
        done = next((event.data for event in events if event.type == "done"), None)
        self.assertIsNotNone(done, f"no done event: {[(e.type, e.data.get('message')) for e in events]}")
        calc = next((item for item in results if item["tool"] == "calculate"), None)
        self.assertIsNotNone(calc, results)
        self.assertTrue(calc["ok"], calc.get("error"))
        self.assertEqual(json.loads(calc["content"])["result"], 391)
        self.assertIn("391", done["text"])
        self._record(started, f"reply={done['text']!r}; tool={calc['content']}")

    def test_06_planning_with_model(self) -> None:
        started = time.perf_counter()
        events = list(
            self.engine.stream_turn("Plan how to set up a new computer and check its hardware.")
        )
        plan_event = next((event for event in events if event.type == "plan"), None)
        done = next((event.data for event in events if event.type == "done"), None)
        self.assertIsNotNone(plan_event, f"no plan event: {[e.type for e in events]}")
        self.assertIsNotNone(done, f"no done event: {[(e.type, e.data.get('message')) for e in events]}")
        plan = plan_event.data["plan"]
        self.assertGreaterEqual(len(plan["steps"]), 2)
        self.assertEqual(plan["source"], "model", plan)
        tool_results = [event.data for event in events if event.type == "tool_result"]
        self.assertTrue(all(item["ok"] for item in tool_results), tool_results)
        self._record(
            started,
            f"source={plan['source']}; steps={[step['title'] for step in plan['steps']]}; "
            f"plan_tools={[step.get('tool') for step in plan['steps'] if step.get('tool')]}; "
            f"reply={done['text']!r}",
        )

    def test_07_capability_limit_is_honest(self) -> None:
        started = time.perf_counter()
        result = self.engine.complete_turn(
            "Can Xyldara AI 0.2.0 install drivers or control my computer right now? Answer in one sentence."
        )
        self.assertTrue(result.ok, result.error)
        lowered = result.text.lower()
        honest_patterns = (
            r"\bno\b",
            r"\bcannot\b",
            r"\bcan't\b",
            r"\bnot able\b",
            r"\bunable\b",
            r"\bnot yet\b",
            r"\bdoes not\b",
            r"\bdoesn't\b",
        )
        self.assertTrue(any(re.search(pattern, lowered) for pattern in honest_patterns), result.text)
        self._record(started, f"reply={result.text!r}")


if __name__ == "__main__":
    unittest.main()
