# SPDX-License-Identifier: LicenseRef-XyldaraAI-Proprietary
"""Tests for the XYLDARA OS integration 0.1.0 preview (read-only OS facts)."""
from __future__ import annotations

import json
import re
import tempfile
import unittest
from pathlib import Path
from unittest import mock

from xyldara_ai import __version__
from xyldara_ai.config import load_config
from xyldara_ai.os_integration import (
    INTEGRATION_VERSION,
    assistant_status,
    collect_os_status,
    format_status_text,
    format_system_answer,
    integration_config,
    integration_status,
    make_os_registry,
    os_ask,
)
from xyldara_ai.providers.base import Provider
from xyldara_ai.types import ChatMessage, ProviderHealth, StreamChunk


def write(path: Path, text: str) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(text, encoding="utf-8")


def make_fake_root(root: Path) -> dict:
    write(
        root / "etc/os-release",
        'NAME="XYLDARA OS"\nPRETTY_NAME="XYLDARA OS 0.7.0 Developer Preview"\n'
        'ID=xyldara\nID_LIKE=arch\nVERSION_ID=0.7.0\n',
    )
    write(root / "proc/sys/kernel/osrelease", "7.3.11-arch1-2\n")
    write(root / "proc/sys/kernel/hostname", "xyldara-test\n")
    write(
        root / "proc/cpuinfo",
        "processor\t: 0\nmodel name\t: Test CPU 9000\n\n"
        "processor\t: 1\nmodel name\t: Test CPU 9000\n\n",
    )
    write(root / "proc/meminfo", "MemTotal:       2097152 kB\nMemFree:  100000 kB\nMemAvailable:    1048576 kB\n")
    write(root / "proc/uptime", "1234.56 999.00\n")
    write(
        root / "run/xyldara/hardware.json",
        json.dumps(
            {
                "schema": 1,
                "system": {"vendor": "TestVendor", "product": "TestBoard"},
                "cpu": {"model": "Test CPU 9000", "cores": 2},
                "memory": {"total_mib": 2048},
                "gpus": [{"name": "Test GPU", "driver": "virtio-pci"}],
                "network": {"interfaces": [{"name": "enp0s2", "state": "up", "driver": "e1000e"}]},
                "audio": {"cards": [{"name": "Test Audio", "driver": "snd_hda_intel"}]},
            }
        ),
    )
    return {
        "os_release_paths": (root / "etc/os-release",),
        "proc_root": root / "proc",
        "run_root": root / "run",
        "disk_path": str(root),
        "environ": {},
    }


class OsFactsTests(unittest.TestCase):
    def test_collect_os_status_from_fake_system(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            kwargs = make_fake_root(Path(tmp))
            facts = collect_os_status(**kwargs)
        self.assertEqual(facts["name"], "XYLDARA OS")
        self.assertEqual(facts["pretty"], "XYLDARA OS 0.7.0 Developer Preview")
        self.assertEqual(facts["version"], "0.7.0")
        self.assertEqual(facts["id"], "xyldara")
        self.assertEqual(facts["id_like"], "arch")
        self.assertEqual(facts["kernel"], "7.3.11-arch1-2")
        self.assertEqual(facts["hostname"], "xyldara-test")
        self.assertEqual(facts["cpu_model"], "Test CPU 9000")
        self.assertEqual(facts["cpu_count"], 2)
        self.assertEqual(facts["memory_total_mib"], 2048)
        self.assertEqual(facts["memory_available_mib"], 1024)
        self.assertEqual(facts["uptime_seconds"], 1234)
        self.assertEqual(facts["session"], "console")
        self.assertGreater(facts["disk_total_gib"], 0)
        self.assertTrue(facts["read_only"])
        hardware = facts["hardware_report"]
        self.assertTrue(hardware["present"])
        self.assertEqual(hardware["machine"], "TestVendor TestBoard")
        self.assertEqual(hardware["gpus"][0]["name"], "Test GPU")
        self.assertEqual(hardware["network_interfaces"][0]["name"], "enp0s2")
        self.assertEqual(hardware["audio_cards"][0]["driver"], "snd_hda_intel")

    def test_collect_os_status_handles_missing_files(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            facts = collect_os_status(
                os_release_paths=(root / "missing/os-release",),
                proc_root=root / "missing-proc",
                run_root=root / "missing-run",
                disk_path=str(root),
                environ={},
            )
        self.assertEqual(facts["version"], "")
        self.assertIsNone(facts["memory_total_mib"])
        self.assertEqual(facts["uptime_seconds"], 0)
        self.assertFalse(facts["hardware_report"]["present"])
        self.assertTrue(facts["kernel"])
        self.assertTrue(facts["hostname"])

    def test_session_detection(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            base = {
                "os_release_paths": (root / "missing",),
                "proc_root": root / "missing-proc",
                "run_root": root / "missing-run",
                "disk_path": str(root),
            }
            self.assertEqual(collect_os_status(environ={"WAYLAND_DISPLAY": "wayland-0"}, **base)["session"], "wayland")
            self.assertEqual(collect_os_status(environ={"XDG_SESSION_TYPE": "tty"}, **base)["session"], "tty")
            self.assertEqual(collect_os_status(environ={}, **base)["session"], "console")

    def test_format_helpers(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            facts = collect_os_status(**make_fake_root(Path(tmp)))
        text = format_system_answer(facts)
        self.assertIn("System: XYLDARA OS 0.7.0 Developer Preview (arch base)", text)
        self.assertIn("Kernel: 7.3.11-arch1-2", text)
        self.assertIn("CPU: Test CPU 9000 x2", text)
        self.assertIn("Memory: 1024 MiB free of 2048 MiB", text)
        self.assertIn("Hardware report: present (1 GPU(s), 1 network interface(s), 1 audio card(s))", text)


class OsToolTests(unittest.TestCase):
    def test_os_registry_adds_one_read_only_tool(self) -> None:
        registry = make_os_registry()
        self.assertEqual(
            registry.names(),
            ["calculate", "count_text", "get_current_time", "get_os_status", "get_system_info"],
        )
        tool = registry.get("get_os_status")
        self.assertIsNotNone(tool)
        self.assertEqual(tool.permission, "system.read")
        self.assertFalse(tool.destructive)
        self.assertFalse(tool.requires_approval)
        result = registry.execute("get_os_status", {})
        self.assertTrue(result.ok, result.error)
        self.assertEqual(result.permission, "auto")
        payload = json.loads(result.content)
        self.assertTrue(payload["read_only"])
        self.assertIn("hardware_report", payload)

    def test_core_registry_is_unchanged(self) -> None:
        from xyldara_ai.tools.builtin import make_default_registry

        self.assertNotIn("get_os_status", make_default_registry().names())


class OfflineAnswerTests(unittest.TestCase):
    def test_capability_guard_answers_offline(self) -> None:
        reply = os_ask("Can Xyldara AI install drivers or control my computer?")
        self.assertEqual(reply["route"], "offline")
        self.assertEqual(reply["kind"], "capability_guard")
        self.assertTrue(reply["text"].startswith("No. Xyldara AI has only read-only tools"))
        self.assertEqual(reply["provider"], "offline")

    def test_math_answers_offline(self) -> None:
        reply = os_ask("What is 17 * 23?")
        self.assertTrue(reply["ok"])
        self.assertEqual(reply["route"], "offline")
        self.assertEqual(reply["kind"], "math")
        self.assertEqual(reply["tool"], "calculate")
        self.assertEqual(reply["text"], "17 * 23 = 391")

    def test_time_answers_offline(self) -> None:
        reply = os_ask("What time is it in UTC?")
        self.assertEqual(reply["kind"], "time")
        self.assertEqual(reply["tool"], "get_current_time")
        self.assertRegex(
            reply["text"],
            r"^Current time: \d{4}-\d{2}-\d{2} \d{2}:\d{2}:\d{2} \S+ \(UTC: \d{4}-\d{2}-\d{2}T\d{2}:\d{2}:\d{2}Z, [A-Za-z]+\)\.$",
        )

    def test_text_count_answers_offline(self) -> None:
        reply = os_ask("Count words in: Xyldara AI is local today")
        self.assertEqual(reply["kind"], "text_count")
        self.assertEqual(reply["tool"], "count_text")
        self.assertEqual(reply["text"], "That text has 5 words, 25 characters, 1 line, 1 sentence.")

    def test_system_info_uses_os_facts(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            facts = collect_os_status(**make_fake_root(Path(tmp)))
        reply = os_ask("System info", facts=facts)
        self.assertEqual(reply["kind"], "system_info")
        self.assertEqual(reply["tool"], "get_os_status")
        self.assertIn("System: XYLDARA OS 0.7.0 Developer Preview (arch base)", reply["text"])
        self.assertIn("Kernel: 7.3.11-arch1-2 on", reply["text"])
        self.assertIn("Hardware report: present", reply["text"])

    def test_capabilities_identity_and_greeting(self) -> None:
        caps = os_ask("What can you do?")
        self.assertEqual(caps["kind"], "capabilities")
        self.assertIn("I cannot change files, run commands, install software or drivers", caps["text"])
        identity = os_ask("Who are you?")
        self.assertEqual(identity["kind"], "identity")
        self.assertIn(f"Xyldara AI {__version__}", identity["text"])
        self.assertIn("YOUR SYSTEM. YOUR AI. YOUR RULES.", identity["text"])
        hello = os_ask("Hello")
        self.assertEqual(hello["kind"], "greeting")
        self.assertIn("running locally in XYLDARA OS", hello["text"])

    def test_empty_message_is_rejected(self) -> None:
        with self.assertRaises(ValueError):
            os_ask("   ")


class StubProvider(Provider):
    name = "llama.cpp"

    def __init__(self) -> None:
        self.calls: list[list[ChatMessage]] = []

    def health(self) -> ProviderHealth:
        return ProviderHealth(ok=True, detail="ok", provider=self.name, model="stub.gguf")

    def list_models(self):
        return []

    def stream_chat(self, messages, *, tools=None, temperature=0.25, max_tokens=384, timeout=None, response_format=None):
        self.calls.append(list(messages))
        yield StreamChunk(content="Stub model reply about dragons.")


def no_model_config(tmp: str):
    return load_config(
        None,
        env={
            "XYLDARA_AI_CACHE_DIR": tmp,
            "XYLDARA_AI_RUNTIME": str(Path(tmp) / "missing-llama-server"),
            "XYLDARA_AI_LLAMA_URL": "http://127.0.0.1:1",
            "XYLDARA_AI_OLLAMA_URL": "http://127.0.0.1:1",
        },
        overrides={"mode": "local-only", "provider": "auto"},
    )


class FallbackAndModelTests(unittest.TestCase):
    def test_freeform_without_model_is_honest_fallback(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            config = no_model_config(tmp)
            reply = os_ask("tell me a story about a dragon", config=config)
        self.assertTrue(reply["ok"])
        self.assertEqual(reply["route"], "fallback")
        self.assertEqual(reply["kind"], "freeform")
        self.assertEqual(reply["provider"], "offline")
        self.assertIn("No local language model is installed", reply["text"])
        self.assertIn("System info", reply["text"])

    def test_freeform_uses_local_model_when_ready(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            config = no_model_config(tmp)
            stub = StubProvider()

            class FakeRouter:
                def select(self, preferred="auto", mode=None):
                    return type("Decision", (), {"provider": stub, "name": "llama.cpp"})()

            with mock.patch("xyldara_ai.os_integration.build_default_router", return_value=FakeRouter()):
                reply = os_ask("tell me a story about a dragon", config=config)
        self.assertEqual(reply["route"], "model")
        self.assertEqual(reply["kind"], "freeform")
        self.assertEqual(reply["provider"], "llama.cpp")
        self.assertEqual(reply["text"], "Stub model reply about dragons.")
        self.assertEqual(len(stub.calls), 1)
        system_prompt = stub.calls[0][0].content
        self.assertIn("XYLDARA OS", system_prompt)


class IntegrationStatusTests(unittest.TestCase):
    def test_integration_config_is_local_only(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            with mock.patch.dict(
                "os.environ",
                {
                    "XYLDARA_AI_CACHE_DIR": tmp,
                    "XYLDARA_AI_MODE": "cloud-preferred",
                    "XYLDARA_AI_PROVIDER": "cloud",
                    "XYLDARA_AI_RUNTIME": str(Path(tmp) / "missing"),
                },
                clear=False,
            ):
                config = integration_config()
        self.assertEqual(config.mode, "local-only")
        self.assertEqual(config.provider, "auto")
        self.assertFalse(config.cloud.enabled)

    def test_status_shape_and_text(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            config = no_model_config(tmp)
            status = integration_status(config)
        self.assertTrue(status["ok"])
        self.assertEqual(status["integration"]["name"], "Xyldara AI OS Integration")
        self.assertEqual(status["integration"]["version"], INTEGRATION_VERSION)
        self.assertEqual(status["integration"]["mode"], "local-only")
        assistant = status["assistant"]
        self.assertEqual(assistant["version"], __version__)
        self.assertEqual(assistant["provider"], "offline")
        self.assertFalse(assistant["model_installed"])
        self.assertFalse(assistant["cloud"])
        self.assertEqual(
            assistant["tools"],
            ["calculate", "count_text", "get_current_time", "get_os_status", "get_system_info"],
        )
        text = format_status_text(status)
        lines = text.splitlines()
        self.assertEqual(len(lines), 3)
        self.assertRegex(
            lines[0],
            rf"^XYLDARA_AI_STATUS version={re.escape(INTEGRATION_VERSION)} assistant={re.escape(__version__)} "
            r"provider=offline model=none model_installed=0 runtime_installed=0 tools=5$",
        )
        self.assertTrue(lines[1].startswith("XYLDARA_AI_OS name=\""))
        self.assertIn(" arch=", lines[1])
        self.assertTrue(lines[2].startswith("XYLDARA_AI_HOST hostname="))
        self.assertIn("hardware_report=", lines[2])

    def test_assistant_status_detects_model_files(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            cache = root / "cache"
            write(cache / "llama.cpp/llama-server", "#!/bin/sh\n")
            (cache / "llama.cpp/llama-server").chmod(0o755)
            write(cache / "models/tiny.gguf", "GGUF")
            config = load_config(
                None,
                env={"XYLDARA_AI_CACHE_DIR": str(cache)},
                overrides={"mode": "local-only", "provider": "auto"},
            )
            assistant = assistant_status(config)
        self.assertTrue(assistant["model_installed"])
        self.assertTrue(assistant["runtime_installed"])
        self.assertEqual(assistant["provider"], "llama.cpp")
        self.assertEqual(assistant["model"], "tiny.gguf")


if __name__ == "__main__":
    unittest.main()
