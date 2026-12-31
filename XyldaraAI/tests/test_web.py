# SPDX-License-Identifier: LicenseRef-XyldaraAI-Proprietary
"""Local web API, SSE, session, and security tests."""
from __future__ import annotations

import http.client
import json
import os
import tempfile
import threading
import unittest

from xyldara_ai.engine import Engine
from xyldara_ai.web.server import create_server

from tests.helpers import FakeProvider, make_config, text_chunks


class WebServerTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls) -> None:
        cls.tmp = tempfile.TemporaryDirectory()
        cls.config = make_config(cls.tmp.name)
        cls.provider = FakeProvider([text_chunks("Hello from the web stub.")])
        cls.engine = Engine(cls.provider, cls.config, provider_name="fake")
        cls.server, cls.state = create_server(cls.engine, cls.config, host="127.0.0.1", port=0)
        cls.host, cls.port = cls.server.server_address
        cls.thread = threading.Thread(target=cls.server.serve_forever, kwargs={"poll_interval": 0.05}, daemon=True)
        cls.thread.start()

    @classmethod
    def tearDownClass(cls) -> None:
        cls.server.shutdown()
        cls.server.server_close()
        cls.thread.join(timeout=3)
        cls.state.shutdown_provider()
        cls.tmp.cleanup()

    def request(
        self,
        method: str,
        path: str,
        *,
        body: bytes | None = None,
        headers: dict[str, str] | None = None,
    ) -> tuple[int, dict[str, str], bytes]:
        conn = http.client.HTTPConnection(self.host, self.port, timeout=10)
        try:
            conn.request(method, path, body=body, headers=headers or {})
            response = conn.getresponse()
            raw = response.read()
            return response.status, {k.lower(): v for k, v in response.getheaders()}, raw
        finally:
            conn.close()

    def post_json(self, path: str, payload: dict, extra_headers: dict[str, str] | None = None):
        headers = {"Content-Type": "application/json", "Accept": "application/json"}
        if extra_headers:
            headers.update(extra_headers)
        return self.request("POST", path, body=json.dumps(payload).encode(), headers=headers)

    @staticmethod
    def parse_sse(raw: bytes) -> list[dict]:
        events: list[dict] = []
        for block in raw.decode("utf-8").split("\n\n"):
            data = "\n".join(line[5:].lstrip() for line in block.split("\n") if line.startswith("data:"))
            if data:
                events.append(json.loads(data))
        return events

    def test_01_static_assets_and_security_headers(self) -> None:
        status, headers, body = self.request("GET", "/")
        self.assertEqual(status, 200)
        self.assertIn("text/html", headers["content-type"])
        self.assertIn("script-src 'self'", headers["content-security-policy"])
        self.assertEqual(headers["x-frame-options"], "DENY")
        self.assertEqual(headers["x-content-type-options"], "nosniff")
        text = body.decode("utf-8")
        self.assertIn("XYLDARA AI", text)
        self.assertIn("/app.js", text)
        self.assertIn("YOUR SYSTEM.", text)
        self.assertIn("YeeYeeDevelopment", text)
        self.assertIn("brandTitanium", text)
        self.assertNotIn("brandGold", text)

        for path, content_type in (
            ("/app.css", "text/css"),
            ("/app.js", "application/javascript"),
            ("/favicon.svg", "image/svg+xml"),
        ):
            status, headers, body = self.request("GET", path)
            self.assertEqual(status, 200, path)
            self.assertIn(content_type, headers["content-type"])
            self.assertGreater(len(body), 100)
        status, _, body = self.request("GET", "/app.css")
        css = body.decode("utf-8")
        self.assertIn("--crimson", css)
        self.assertIn("--titanium", css)
        self.assertIn("#d62b2b", css.lower())
        self.assertNotIn("--gold", css)
        self.assertNotIn("#d4af37", css.lower())
        status, _, body = self.request("GET", "/favicon.svg")
        self.assertIn("#d62b2b", body.decode("utf-8").lower())

        status, _, _ = self.request("GET", "/../xyldara_ai/web/server.py")
        self.assertEqual(status, 404)
        status, _, _ = self.request("GET", "/does-not-exist")
        self.assertEqual(status, 404)

    def test_02_status_models_session_tasks(self) -> None:
        status, headers, body = self.request("GET", "/api/status")
        self.assertEqual(status, 200)
        self.assertIn("application/json", headers["content-type"])
        data = json.loads(body)
        self.assertEqual(data["product"], "Xyldara AI")
        self.assertEqual(data["version"], "0.2.0")
        self.assertEqual(data["provider"], "fake")
        self.assertEqual(data["model"], "fake-model")
        self.assertTrue(data["local_only"])
        self.assertTrue(data["capabilities"]["chat"])
        self.assertFalse(data["capabilities"]["cloud"])
        self.assertFalse(data["capabilities"]["persistent_memory"])
        self.assertFalse(data["capabilities"]["os_control"])
        self.assertEqual(len(data["tools_detail"]), 4)
        self.assertEqual(data["not_built_yet"][0], "Persistent memory and personalization")
        self.assertEqual(data["cloud"]["enabled"], False)
        self.assertEqual(data["cloud"]["configured"], False)
        self.assertFalse(data["cloud"]["active"])
        self.assertNotIn("api_key", json.dumps(data).lower())

        status, _, body = self.request("GET", "/api/models")
        self.assertEqual(status, 200)
        models = json.loads(body)
        self.assertEqual(models["active"], "fake-model")
        self.assertFalse(models["switching_supported"])

        status, _, body = self.request("GET", "/api/session")
        self.assertEqual(status, 200)
        self.assertEqual(json.loads(body)["messages"], [])

        status, _, body = self.request("GET", "/api/tasks")
        self.assertEqual(status, 200)
        self.assertEqual(json.loads(body)["tasks"], [])

    def test_03_chat_streams_sse_and_persists_session(self) -> None:
        origin = {"Origin": f"http://127.0.0.1:{self.port}"}
        status, headers, body = self.post_json("/api/chat", {"message": "Say hello locally."}, origin)
        self.assertEqual(status, 200)
        self.assertIn("text/event-stream", headers["content-type"])
        self.assertEqual(headers["cache-control"], "no-cache, no-store")
        events = self.parse_sse(body)
        types = [event["type"] for event in events]
        self.assertEqual(types[0], "turn_start")
        self.assertIn("delta", types)
        self.assertIn("verification", types)
        self.assertEqual(types[-1], "done")
        deltas = "".join(event["data"]["text"] for event in events if event["type"] == "delta")
        self.assertEqual(deltas, "Hello from the web stub.")
        done = events[-1]["data"]
        self.assertEqual(done["text"], "Hello from the web stub.")
        self.assertEqual(done["provider"], "fake")
        self.assertTrue(done["task_id"].startswith("T-"))

        status, _, body = self.request("GET", "/api/session")
        session = json.loads(body)
        self.assertEqual([m["role"] for m in session["messages"]], ["user", "assistant"])
        self.assertEqual(session["messages"][0]["content"], "Say hello locally.")
        self.assertEqual(session["messages"][1]["content"], "Hello from the web stub.")

        status, _, body = self.request("GET", "/api/tasks")
        tasks = json.loads(body)["tasks"]
        self.assertEqual(tasks[-1]["state"], "completed")
        self.assertEqual(tasks[-1]["goal"], "Say hello locally.")

    def test_04_reset_session(self) -> None:
        status, _, body = self.post_json("/api/session/reset", {})
        self.assertEqual(status, 200)
        data = json.loads(body)
        self.assertTrue(data["ok"])
        self.assertEqual(data["session"]["messages"], [])
        status, _, body = self.request("GET", "/api/session")
        self.assertEqual(json.loads(body)["messages"], [])

    def test_05_validation_origin_and_methods(self) -> None:
        status, _, _ = self.request(
            "POST", "/api/chat", body=b'{"message":"hi"}', headers={"Content-Type": "text/plain"}
        )
        self.assertEqual(status, 415)
        status, _, body = self.post_json("/api/chat", {"message": "   "})
        self.assertEqual(status, 400)
        self.assertIn("empty", json.loads(body)["error"])
        status, _, _ = self.post_json("/api/chat", {"message": "x" * 8001})
        self.assertEqual(status, 400)
        status, _, _ = self.post_json("/api/chat", {"message": "hi"}, {"Origin": "https://evil.example"})
        self.assertEqual(status, 403)
        status, _, _ = self.request("POST", "/api/unknown", body=b"{}", headers={"Content-Type": "application/json"})
        self.assertEqual(status, 404)
        status, _, _ = self.request("GET", "/api/unknown")
        self.assertEqual(status, 404)

        # Same-origin requests through a reverse proxy match Origin and Host.
        proxy_headers = {
            "Content-Type": "application/json",
            "Origin": "https://preview.example.test",
            "Host": "preview.example.test",
        }
        status, _, _ = self.request("POST", "/api/session/reset", body=b"{}", headers=proxy_headers)
        self.assertEqual(status, 200)

        # Explicit allow-list entries work when a proxy rewrites Host.
        self.state.extra_origins.add("https://preview.example.test")
        try:
            self.assertIn("https://preview.example.test", self.state.allowed_origins())
        finally:
            self.state.extra_origins.discard("https://preview.example.test")

    def test_06_busy_chat_lock_returns_409(self) -> None:
        acquired = self.state.chat_lock.acquire(blocking=False)
        self.assertTrue(acquired)
        try:
            status, _, body = self.post_json("/api/chat", {"message": "hello"})
            self.assertEqual(status, 409)
            self.assertIn("already in progress", json.loads(body)["error"])
            status, _, body = self.post_json("/api/session/reset", {})
            self.assertEqual(status, 409)
        finally:
            self.state.chat_lock.release()

    def test_07_cancel_without_active_task(self) -> None:
        status, _, body = self.request("POST", "/api/cancel")
        self.assertEqual(status, 200)
        data = json.loads(body)
        self.assertTrue(data["ok"])
        self.assertIsNone(data["cancelled_task"])

    def test_08_cloud_status_reflects_explicit_configuration(self) -> None:
        key_env = "XYLDARA_TEST_WEB_CLOUD_KEY"
        os.environ[key_env] = "web-cloud-secret-123"
        self.addCleanup(os.environ.pop, key_env, None)
        saved = (self.state.config.cloud.enabled, self.state.config.cloud.model, self.state.config.cloud.api_key_env)

        def restore() -> None:
            (
                self.state.config.cloud.enabled,
                self.state.config.cloud.model,
                self.state.config.cloud.api_key_env,
            ) = saved

        self.addCleanup(restore)
        self.state.config.cloud.enabled = True
        self.state.config.cloud.model = "cloud-test-model"
        self.state.config.cloud.api_key_env = key_env
        status, _, body = self.request("GET", "/api/status")
        self.assertEqual(status, 200)
        data = json.loads(body)
        self.assertTrue(data["cloud"]["enabled"])
        self.assertTrue(data["cloud"]["configured"])
        self.assertTrue(data["cloud"]["key_configured"])
        self.assertTrue(data["capabilities"]["cloud"])
        self.assertFalse(data["cloud"]["active"])
        self.assertEqual(data["cloud"]["model"], "cloud-test-model")
        text = json.dumps(data)
        self.assertNotIn("web-cloud-secret-123", text)
        self.assertNotIn("api_key", text.lower())
        # Enabling cloud in config does not change local-only routing on its own.
        self.assertTrue(data["local_only"])


if __name__ == "__main__":
    unittest.main()
