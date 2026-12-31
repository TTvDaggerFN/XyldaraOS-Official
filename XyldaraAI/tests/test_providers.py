# SPDX-License-Identifier: LicenseRef-XyldaraAI-Proprietary
"""Provider protocol, router, discovery, and managed-server command tests."""
from __future__ import annotations

import json
import os
import tempfile
import threading
import time
import unittest
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

from xyldara_ai.config import load_config
from xyldara_ai.errors import ProviderError, ProviderUnavailable
from xyldara_ai.providers.base import Provider, ToolCallAccumulator
from xyldara_ai.providers.cloud import CloudProvider
from xyldara_ai.providers.discovery import discover_gguf_models, find_local_models
from xyldara_ai.providers.llama_cpp import LlamaCppProvider, LlamaServerManager
from xyldara_ai.providers.ollama import OllamaProvider
from xyldara_ai.providers.router import ModelRouter
from xyldara_ai.types import (
    ChatMessage,
    ModelInfo,
    ProviderHealth,
    StreamChunk,
    ToolCallFragment,
)

from tests.helpers import FakeProvider


class StubLlamaServer:
    """A tiny OpenAI-compatible HTTP stub that records requests."""

    def __init__(self) -> None:
        self.mode = "text"
        self.responses: list[tuple[int, str, bytes]] = []
        self.requests: list[dict] = []
        outer = self

        class Handler(BaseHTTPRequestHandler):
            def log_message(self, fmt, *args):  # noqa: A003
                return

            def _json(self, status: int, payload: dict) -> None:
                raw = json.dumps(payload).encode()
                self.send_response(status)
                self.send_header("Content-Type", "application/json")
                self.send_header("Content-Length", str(len(raw)))
                self.end_headers()
                self.wfile.write(raw)

            def do_GET(self):  # noqa: N802
                if self.path == "/health":
                    self._json(200, {"status": "ok"})
                elif self.path == "/v1/models":
                    self._json(
                        200,
                        {
                            "data": [
                                {
                                    "id": "xyldara-local",
                                    "meta": {"size": 123456, "ftype": "Q4_K - Medium"},
                                }
                            ]
                        },
                    )
                else:
                    self._json(404, {"error": "not found"})

            def do_POST(self):  # noqa: N802
                length = int(self.headers.get("Content-Length", "0"))
                body = json.loads(self.rfile.read(length).decode() or "{}")
                outer.requests.append({"path": self.path, "body": body, "headers": dict(self.headers)})
                if outer.responses:
                    status, content_type, raw = outer.responses.pop(0)
                    self.send_response(status)
                    self.send_header("Content-Type", content_type)
                    self.send_header("Content-Length", str(len(raw)))
                    self.end_headers()
                    self.wfile.write(raw)
                    return
                if outer.mode == "text":
                    raw = b"".join(
                        [
                            b'data: {"choices":[{"delta":{"role":"assistant","content":null}}]}\n\n',
                            b'data: {"choices":[{"delta":{"content":"Hello"}}]}\n\n',
                            b'data: {"choices":[{"delta":{"content":" local"}}]}\n\n',
                            b'data: {"choices":[{"delta":{"content":"!"},"finish_reason":"stop"}],"usage":{"prompt_tokens":5,"completion_tokens":3,"total_tokens":8}}\n\n',
                            b"data: [DONE]\n\n",
                        ]
                    )
                elif outer.mode == "tool_stream":
                    raw = b"".join(
                        [
                            b'data: {"choices":[{"delta":{"tool_calls":[{"index":0,"id":"call_abc","type":"function","function":{"name":"get_current_time","arguments":"{\\"time"}}]}}]}\n\n',
                            b'data: {"choices":[{"delta":{"tool_calls":[{"index":0,"function":{"arguments":"zone\\":\\"UTC\\"}"}}]}}]}\n\n',
                            b'data: {"choices":[{"delta":{},"finish_reason":"tool_calls"}]}\n\n',
                            b"data: [DONE]\n\n",
                        ]
                    )
                else:
                    raw = b"data: [DONE]\n\n"
                self.send_response(200)
                self.send_header("Content-Type", "text/event-stream")
                self.end_headers()
                self.wfile.write(raw)
                try:
                    self.wfile.flush()
                except OSError:
                    pass

        self.server = ThreadingHTTPServer(("127.0.0.1", 0), Handler)
        self.thread = threading.Thread(target=self.server.serve_forever, daemon=True)
        self.thread.start()
        self.host, self.port = self.server.server_address

    def close(self) -> None:
        self.server.shutdown()
        self.server.server_close()
        self.thread.join(timeout=3)


class StubOllamaServer:
    def __init__(self) -> None:
        self.mode = "text"
        outer = self

        class Handler(BaseHTTPRequestHandler):
            def log_message(self, fmt, *args):  # noqa: A003
                return

            def _send(self, status: int, content_type: str, raw: bytes) -> None:
                self.send_response(status)
                self.send_header("Content-Type", content_type)
                self.send_header("Content-Length", str(len(raw)))
                self.end_headers()
                self.wfile.write(raw)

            def do_GET(self):  # noqa: N802
                if self.path == "/api/tags":
                    payload = {"models": [{"name": "qwen2.5:0.5b", "size": 397000000, "details": {"quantization_level": "Q4_K_M"}}]}
                    self._send(200, "application/json", json.dumps(payload).encode())
                else:
                    self._send(404, "application/json", b'{"error":"not found"}')

            def do_POST(self):  # noqa: N802
                length = int(self.headers.get("Content-Length", "0"))
                self.rfile.read(length)
                if outer.mode == "text":
                    lines = [
                        {"message": {"role": "assistant", "content": "Hi "}, "done": False},
                        {"message": {"role": "assistant", "content": "from Ollama."}, "done": False},
                        {"message": {"role": "assistant", "content": ""}, "done": True, "prompt_eval_count": 4, "eval_count": 3},
                    ]
                else:
                    lines = [
                        {
                            "message": {
                                "role": "assistant",
                                "content": "",
                                "tool_calls": [{"function": {"name": "calculate", "arguments": {"expression": "2+2"}}}],
                            },
                            "done": True,
                        }
                    ]
                raw = b"".join((json.dumps(line) + "\n").encode() for line in lines)
                self._send(200, "application/x-ndjson", raw)

        self.server = ThreadingHTTPServer(("127.0.0.1", 0), Handler)
        self.thread = threading.Thread(target=self.server.serve_forever, daemon=True)
        self.thread.start()
        self.host, self.port = self.server.server_address

    def close(self) -> None:
        self.server.shutdown()
        self.server.server_close()
        self.thread.join(timeout=3)


class LlamaCppProviderTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls) -> None:
        cls.stub = StubLlamaServer()

    @classmethod
    def tearDownClass(cls) -> None:
        cls.stub.close()

    def setUp(self) -> None:
        self.stub.mode = "text"
        self.stub.responses.clear()
        self.stub.requests.clear()
        self.provider = LlamaCppProvider(host=self.stub.host, port=self.stub.port, timeout=5.0)
        self.messages = [ChatMessage(role="user", content="hello")]

    def test_health_and_models(self) -> None:
        self.assertTrue(self.provider.health().ok)
        models = self.provider.list_models()
        self.assertEqual(models[0].id, "xyldara-local")
        self.assertEqual(models[0].size_bytes, 123456)
        self.assertEqual(models[0].quantization, "Q4_K - Medium")

    def test_streaming_chat_and_default_collect(self) -> None:
        chunks = list(self.provider.stream_chat(self.messages, max_tokens=16))
        text = "".join(chunk.content for chunk in chunks)
        self.assertEqual(text, "Hello local!")
        self.assertEqual(chunks[-1].finish_reason, "stop")
        self.assertEqual(chunks[-1].usage["total_tokens"], 8)
        self.assertEqual(self.stub.requests[0]["path"], "/v1/chat/completions")
        self.assertEqual(self.stub.requests[0]["body"]["model"], "xyldara-local")
        self.assertTrue(self.stub.requests[0]["body"]["stream"])
        reply = self.provider.chat(self.messages, max_tokens=16)
        self.assertEqual(reply.text, "Hello local!")
        self.assertEqual(reply.usage.total_tokens, 8)

    def test_tool_call_fragments_are_reassembled(self) -> None:
        self.stub.mode = "tool_stream"
        reply = self.provider.chat(self.messages, tools=[{"type": "function", "function": {"name": "get_current_time"}}])
        self.assertEqual(len(reply.tool_calls), 1)
        call = reply.tool_calls[0]
        self.assertEqual(call.id, "call_abc")
        self.assertEqual(call.name, "get_current_time")
        self.assertEqual(call.arguments, {"timezone": "UTC"})
        self.assertTrue(call.arguments_valid)
        self.assertEqual(reply.finish_reason, "tool_calls")

    def test_retry_on_http_500_then_success(self) -> None:
        self.stub.responses.append((500, "application/json", b'{"error":{"message":"warming up"}}'))
        reply = self.provider.chat(self.messages)
        self.assertEqual(reply.text, "Hello local!")
        self.assertEqual(len(self.stub.requests), 2)

    def test_http_400_is_not_retried(self) -> None:
        self.stub.responses.append((400, "application/json", b'{"error":{"message":"bad request"}}'))
        with self.assertRaises(ProviderError) as ctx:
            self.provider.chat(self.messages)
        self.assertIn("HTTP 400", str(ctx.exception))
        self.assertEqual(len(self.stub.requests), 1)

    def test_unreachable_provider(self) -> None:
        provider = LlamaCppProvider(host="127.0.0.1", port=1, timeout=1.0)
        self.assertFalse(provider.health().ok)
        with self.assertRaises(ProviderUnavailable):
            provider.chat(self.messages)

    def test_auth_header_uses_api_key_without_leaking(self) -> None:
        provider = LlamaCppProvider(
            host=self.stub.host, port=self.stub.port, timeout=5.0, api_key="local-test-key"
        )
        provider.chat(self.messages)
        headers = {key.lower(): value for key, value in self.stub.requests[0]["headers"].items()}
        self.assertEqual(headers.get("authorization"), "Bearer local-test-key")


class AccumulatorTests(unittest.TestCase):
    def test_invalid_json_arguments_are_flagged(self) -> None:
        acc = ToolCallAccumulator()
        acc.add([ToolCallFragment(index=0, id="x", name="tool", arguments_fragment='{"a": ')])
        acc.add([ToolCallFragment(index=0, arguments_fragment="oops}")])
        calls = acc.finalize()
        self.assertEqual(len(calls), 1)
        self.assertFalse(calls[0].arguments_valid)
        self.assertEqual(calls[0].raw_arguments, '{"a": oops}')

    def test_empty_arguments_are_valid(self) -> None:
        acc = ToolCallAccumulator()
        acc.add([ToolCallFragment(index=0, id="x", name="tool")])
        calls = acc.finalize()
        self.assertEqual(calls[0].arguments, {})
        self.assertTrue(calls[0].arguments_valid)


class OllamaProviderTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls) -> None:
        cls.stub = StubOllamaServer()

    @classmethod
    def tearDownClass(cls) -> None:
        cls.stub.close()

    def setUp(self) -> None:
        self.stub.mode = "text"
        self.provider = OllamaProvider(base_url=f"http://{self.stub.host}:{self.stub.port}", model="qwen2.5:0.5b", timeout=5.0)

    def test_health_models_and_stream(self) -> None:
        self.assertTrue(self.provider.health().ok)
        self.assertEqual(self.provider.list_models()[0].quantization, "Q4_K_M")
        chunks = list(self.provider.stream_chat([ChatMessage(role="user", content="hi")]))
        self.assertEqual("".join(chunk.content for chunk in chunks), "Hi from Ollama.")
        self.assertEqual(chunks[-1].usage["total_tokens"], 7)

    def test_tool_call_mapping(self) -> None:
        self.stub.mode = "tool"
        reply = self.provider.chat([ChatMessage(role="user", content="calc")])
        self.assertEqual(len(reply.tool_calls), 1)
        self.assertEqual(reply.tool_calls[0].name, "calculate")
        self.assertEqual(reply.tool_calls[0].arguments, {"expression": "2+2"})
        self.assertEqual(reply.finish_reason, "tool_calls")

    def test_missing_model_is_unhealthy(self) -> None:
        provider = OllamaProvider(base_url=f"http://{self.stub.host}:{self.stub.port}", model="missing:latest", timeout=2.0)
        health = provider.health()
        self.assertFalse(health.ok)
        self.assertIn("not found", health.detail)


class CloudProviderTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls) -> None:
        cls.stub = StubLlamaServer()

    @classmethod
    def tearDownClass(cls) -> None:
        cls.stub.close()

    def setUp(self) -> None:
        self.stub.mode = "text"
        self.stub.responses.clear()
        self.stub.requests.clear()
        self.messages = [ChatMessage(role="user", content="hello")]
        self.provider = CloudProvider(
            base_url=f"http://{self.stub.host}:{self.stub.port}/v1",
            model="xyldara-local",
            api_key="cloud-test-key",
            timeout=5.0,
            max_retries=2,
            backoff_base=0.01,
        )

    def test_missing_key_and_unlisted_model_are_unhealthy(self) -> None:
        env_name = "XYLDARA_TEST_MISSING_CLOUD_KEY"
        os.environ.pop(env_name, None)
        no_key = CloudProvider(
            base_url=f"http://{self.stub.host}:{self.stub.port}/v1",
            model="xyldara-local",
            api_key_env=env_name,
            timeout=5.0,
        )
        health = no_key.health()
        self.assertFalse(health.ok)
        self.assertIn("not set", health.detail)
        self.assertIn(env_name, health.detail)
        with self.assertRaises(ProviderUnavailable):
            no_key.chat(self.messages)
        wrong_model = CloudProvider(
            base_url=f"http://{self.stub.host}:{self.stub.port}/v1",
            model="missing-model",
            api_key="cloud-test-key",
            timeout=5.0,
        )
        wrong_health = wrong_model.health()
        self.assertFalse(wrong_health.ok)
        self.assertIn("not listed", wrong_health.detail)

    def test_health_models_stream_usage_and_request_shape(self) -> None:
        self.assertTrue(self.provider.health().ok)
        self.assertEqual(self.provider.list_models()[0].id, "xyldara-local")
        chunks = list(self.provider.stream_chat(self.messages, max_tokens=16))
        self.assertEqual("".join(chunk.content for chunk in chunks), "Hello local!")
        self.assertEqual(chunks[-1].usage["total_tokens"], 8)
        request = self.stub.requests[0]
        self.assertEqual(request["path"], "/v1/chat/completions")
        self.assertEqual(request["body"]["model"], "xyldara-local")
        self.assertTrue(request["body"]["stream"])
        self.assertEqual(request["body"]["stream_options"], {"include_usage": True})
        headers = {key.lower(): value for key, value in request["headers"].items()}
        self.assertEqual(headers.get("authorization"), "Bearer cloud-test-key")
        reply = self.provider.chat(self.messages, max_tokens=16)
        self.assertEqual(reply.text, "Hello local!")
        self.assertEqual(reply.usage.total_tokens, 8)

    def test_tool_call_fragments_are_reassembled(self) -> None:
        self.stub.mode = "tool_stream"
        reply = self.provider.chat(
            self.messages,
            tools=[{"type": "function", "function": {"name": "get_current_time"}}],
        )
        self.assertEqual(len(reply.tool_calls), 1)
        call = reply.tool_calls[0]
        self.assertEqual(call.id, "call_abc")
        self.assertEqual(call.name, "get_current_time")
        self.assertEqual(call.arguments, {"timezone": "UTC"})
        self.assertTrue(call.arguments_valid)
        self.assertEqual(reply.finish_reason, "tool_calls")
        self.assertEqual(self.stub.requests[0]["body"]["tool_choice"], "auto")

    def test_retry_on_429_and_500_then_success(self) -> None:
        self.stub.responses.append((429, "application/json", b'{"error":{"message":"slow down"}}'))
        self.stub.responses.append((500, "application/json", b'{"error":{"message":"warming up"}}'))
        reply = self.provider.chat(self.messages)
        self.assertEqual(reply.text, "Hello local!")
        self.assertEqual(len(self.stub.requests), 3)

    def test_400_not_retried_and_401_redacts_key(self) -> None:
        self.stub.responses.append((400, "application/json", b'{"error":{"message":"bad request"}}'))
        with self.assertRaises(ProviderError) as ctx:
            self.provider.chat(self.messages)
        self.assertIn("HTTP 400", str(ctx.exception))
        self.assertEqual(len(self.stub.requests), 1)
        self.stub.requests.clear()
        self.stub.responses.append(
            (401, "application/json", b'{"error":{"message":"key cloud-test-key denied"}}')
        )
        with self.assertRaises(ProviderError) as ctx:
            self.provider.chat(self.messages)
        message = str(ctx.exception)
        self.assertIn("HTTP 401", message)
        self.assertNotIn("cloud-test-key", message)
        self.assertIn("[REDACTED]", message)
        self.assertEqual(len(self.stub.requests), 1)

    def test_api_key_is_read_from_environment(self) -> None:
        env_name = "XYLDARA_TEST_CLOUD_ENV_KEY"
        os.environ[env_name] = "env-cloud-key-123"
        self.addCleanup(os.environ.pop, env_name, None)
        provider = CloudProvider(
            base_url=f"http://{self.stub.host}:{self.stub.port}/v1",
            model="xyldara-local",
            api_key_env=env_name,
            timeout=5.0,
        )
        self.assertEqual(provider.chat(self.messages).text, "Hello local!")
        headers = {key.lower(): value for key, value in self.stub.requests[0]["headers"].items()}
        self.assertEqual(headers.get("authorization"), "Bearer env-cloud-key-123")
        self.assertNotIn("env-cloud-key-123", repr(provider.health()))


class RouterTests(unittest.TestCase):
    def test_auto_skips_unhealthy_and_requires_local(self) -> None:
        broken = FakeProvider(healthy=False)
        healthy = FakeProvider(healthy=True)
        router = ModelRouter({"llama.cpp": broken, "ollama": healthy}, order=("llama.cpp", "ollama"))
        decision = router.select("auto", "local-only")
        self.assertIs(decision.provider, healthy)
        self.assertEqual(decision.name, "ollama")
        self.assertEqual(decision.tried[0]["provider"], "llama.cpp")
        self.assertIn("local-only", decision.reason)
        self.assertEqual(healthy.ensure_calls, 1)

    def test_local_only_never_probes_cloud(self) -> None:
        cloud = FakeProvider(healthy=True)
        router = ModelRouter(
            {"llama.cpp": FakeProvider(healthy=False), "cloud": cloud},
            order=("llama.cpp", "cloud"),
        )
        with self.assertRaises(ProviderUnavailable):
            router.select("auto", "local-only")
        self.assertEqual(cloud.ensure_calls, 0)
        with self.assertRaises(ProviderUnavailable):
            router.select("cloud", "local-only")
        self.assertEqual(cloud.ensure_calls, 0)

    def test_auto_prefers_local_then_falls_back_to_cloud(self) -> None:
        cloud = FakeProvider(healthy=True)
        local = FakeProvider(healthy=True)
        router = ModelRouter(
            {"llama.cpp": local, "cloud": cloud},
            order=("llama.cpp", "cloud"),
        )
        self.assertEqual(router.select("auto", "auto").name, "llama.cpp")
        self.assertEqual(cloud.ensure_calls, 0)
        self.assertIn("selected local", router.last_decision.reason)

        fallback = FakeProvider(healthy=True)
        router2 = ModelRouter(
            {"llama.cpp": FakeProvider(healthy=False), "cloud": fallback},
            order=("llama.cpp", "cloud"),
        )
        decision = router2.select("auto", "auto")
        self.assertEqual(decision.name, "cloud")
        self.assertIs(decision.provider, fallback)
        self.assertIn("authorization", decision.reason)
        self.assertEqual(decision.tried[0]["provider"], "llama.cpp")

    def test_cloud_preferred_and_local_fallback_and_explicit(self) -> None:
        local = FakeProvider(healthy=True)
        cloud = FakeProvider(healthy=True)
        router = ModelRouter(
            {"llama.cpp": local, "cloud": cloud},
            order=("llama.cpp", "cloud"),
        )
        self.assertEqual(router.select("auto", "cloud-preferred").name, "cloud")
        self.assertEqual(local.ensure_calls, 0)
        self.assertIn("cloud-preferred", router.last_decision.reason)
        self.assertEqual(router.select("llama.cpp", "auto").name, "llama.cpp")
        self.assertIn("explicit provider", router.last_decision.reason)

        local_fallback = FakeProvider(healthy=True)
        router2 = ModelRouter(
            {"llama.cpp": local_fallback, "cloud": FakeProvider(healthy=False)},
            order=("llama.cpp", "cloud"),
        )
        decision = router2.select("auto", "cloud-preferred")
        self.assertEqual(decision.name, "llama.cpp")
        self.assertIn("fell back to local", decision.reason)

        router3 = ModelRouter({"x": FakeProvider(healthy=False)})
        with self.assertRaises(ProviderUnavailable) as ctx:
            router3.select("x", "local-only")
        self.assertIn("setup-local-ai.sh", str(ctx.exception))

    def test_health_all(self) -> None:
        router = ModelRouter(
            {
                "llama.cpp": FakeProvider(healthy=True),
                "ollama": FakeProvider(healthy=False),
                "cloud": FakeProvider(healthy=True),
            }
        )
        results = router.health_all()
        self.assertEqual([r.ok for r in results], [True, False, True])


class DiscoveryAndManagerTests(unittest.TestCase):
    def test_discover_gguf_and_models(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            models = root / "models"
            models.mkdir()
            (models / "tiny-q4_k_m.gguf").write_bytes(b"GGUF" + b"\0" * 100)
            (models / "other.gguf").write_bytes(b"GGUF")
            (models / "notes.txt").write_text("ignore")
            cfg = load_config(env={"XYLDARA_AI_CACHE_DIR": str(root / "cache"), "XYLDARA_AI_MODELS_DIR": str(models)})
            found = discover_gguf_models(models)
            self.assertEqual([m.name for m in found], ["other", "tiny-q4_k_m"])
            self.assertEqual(found[1].quantization, "Q4_K_M")
            combined = find_local_models(cfg, FakeProvider())
            self.assertEqual(len(combined), 3)
            self.assertEqual(combined[0].source, "local-gguf")

    def test_manager_command_and_errors(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            runtime = root / "llama-server"
            runtime.write_text("#!/bin/sh\nexit 0\n")
            runtime.chmod(0o755)
            model = root / "m.gguf"
            model.write_bytes(b"GGUF")
            manager = LlamaServerManager(runtime=runtime, model=model, cache_dir=root, port=18099)
            command = manager.build_command()
            self.assertEqual(command[0], str(runtime))
            self.assertIn("--no-webui", command)
            self.assertIn("127.0.0.1", command)
            self.assertIn("xyldara-local", command)
            self.assertNotIn("--api-key", command)

            bad_host = LlamaServerManager(runtime=runtime, model=model, cache_dir=root, host="0.0.0.0")
            with self.assertRaises(ProviderUnavailable):
                bad_host.build_command()

            missing = LlamaServerManager(runtime=root / "missing", model=model, cache_dir=root)
            with self.assertRaises(ProviderUnavailable) as ctx:
                missing.build_command()
            self.assertIn("setup-local-ai.sh", str(ctx.exception))

            unmanaged = LlamaServerManager(runtime=runtime, model=model, cache_dir=root, port=1, managed=False)
            with self.assertRaises(ProviderUnavailable):
                unmanaged.ensure_running()


if __name__ == "__main__":
    unittest.main()
