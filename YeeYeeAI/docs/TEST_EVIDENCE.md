# YeeYee AI 0.1.0 Test Evidence

**Recorded:** 2026-12-27 (UTC)
**Environment:** Linux 7.0.0-38-generic x86_64, Python 3.12.3, CPU x86-64 VM,
QEMU/cloud sandbox. No third-party Python packages were installed.
**Pinned runtime:** `llama-server` version
`1.2.0-dev (build 13729, commit a7309679f)`, SHA-256
`13beb4f4e63e957da0488131eaf19358097f2870ecb690e42eac845575c65d9e`.
**Pinned model:** `qwen2.5-0.5b-instruct-q4_k_m.gguf`, 491,400,032 bytes,
SHA-256 `74a4da8c9fdbcd15bd1f6d01d621410d31c6fc00986f5eb687824e7b93d7a9db`.
Cache used for verification: `/tmp/yyai-cache` (not committed).

This page reports observed results. Timings are for this VM only. A passing
suite here does not prove general model quality, other platforms, or security
against an adversary.

## 1. Unit tests

Command:

```bash
cd YeeYeeAI
python3 -m unittest -v tests.test_core tests.test_engine tests.test_providers \
    tests.test_tools tests.test_web
# equivalent to: make test
```

Observed:

```text
Ran 77 tests in 1.900s

OK
```

Coverage by module:

| Module | Tests | What is checked |
| --- | ---: | --- |
| `test_core.py` | 18 | Config defaults/env/JSON/validation, branding, NLU intents and plan hint, structured JSON extraction, response verifier, conversation context compression/round-trip, planner (heuristic, fenced JSON, tool mapping, ignores raw tool mismatches, garbage fallback, empty steps), system prompt identity/limits. |
| `test_engine.py` | 21 | Streaming turn, follow-up context, intent event, empty/oversized input rejection, native tool loop, unknown tool/invalid args recovery, calculate end-to-end, tool-loop limit, cancellation, empty-reply retry and failure, provider failure event, secret redaction, model plan + safe step execution, bad-plan fallback, planner disable, long-history compression, `create_engine` routing, task state transitions/cancel. |
| `test_providers.py` | 17 | llama.cpp health/models/stream/tool-call reassembly, retry on 500, no retry on 400, unreachable provider, auth header without leaking key, tool-call argument accumulator, Ollama health/models/stream/tool mapping/missing model, router health fallback/explicit/cloud rejection/health list, GGUF discovery, managed server command/errors. |
| `test_tools.py` | 14 | All four tool handlers, unsafe `calculate` rejection, invalid timezone, argument/schema errors, permission auto-allow, approval accept/deny/missing callback, deny-list precedence, destructive override, handler error without traceback. |
| `test_web.py` | 7 | Static allow-list and security headers, status/models/session/tasks, SSE chat + session persistence, reset, validation/origin/methods/origin allow-list, busy lock 409, cancel without active task. |

Notes from the run:

- The default `python3 -m unittest discover -s tests -t .` output was
  `Ran 77 tests in 1.896s — OK (skipped=1)`. The skip is
  `setUpClass (tests.test_live_local.LiveLocalAITests)` because the default
  `.cache` has no runtime/model. The explicit five-module unit command above
  runs all 77 unit tests with no skip; the live suite has 7 separate tests.
- One non-failing `ResourceWarning: unclosed <socket.socket ...>` appears from
  the provider stub path (`test_unreachable_provider`). It does not fail a test;
  socket cleanup in that error path can be tidied later.
- `python3 -m compileall -q yeeyee_ai tests` and
  `node --check yeeyee_ai/web/static/app.js` both passed.

## 2. Doctor

```bash
cd YeeYeeAI
YEEYEE_AI_CACHE_DIR=/tmp/yyai-cache ./yyai doctor
```

Observed: **9 passed, 0 failed** (exit 0):

```text
[PASS] Python 3.10 or newer — Python 3.12.3
[PASS] Branding and version — YeeYee AI 0.1.0 — Developed by YeeYeeDevelopment
[PASS] Configuration — provider=auto, mode=local-only, cache=/tmp/yyai-cache
[PASS] llama.cpp runtime — version: 1.2.0-dev (build 13729, commit a7309679f)
[PASS] Local GGUF model — qwen2.5-0.5b-instruct-q4_k_m.gguf (468 MiB)
[PASS] Provider selection — llama.cpp — local-only: selected llama.cpp after health check
[PASS] Model listing — 1 model(s) reported
[PASS] Live local inference — 133 ms, model=.../qwen2.5-0.5b-instruct-q4_k_m.gguf, reply='OK'
[PASS] Local web interface assets — .../yeeyee_ai/web/static
```

`./yyai models` listed the one active local GGUF with size 469 MiB and
quantization `Q4_K_M`.

## 3. Live local tests

Command (fresh port `18082`, managed server, evidence written to JSON):

```bash
cd YeeYeeAI
YEEYEE_AI_CACHE_DIR=/tmp/yyai-cache YEEYEE_AI_LIVE_TESTS=1 \
YYAI_LIVE_EVIDENCE=docs/test-evidence/live-local-0.1.0.json \
YEEYEE_AI_LIVE_PORT=18082 python3 -m unittest tests.test_live_local -v
```

Observed: **7/7 tests OK, exit 0**, 65.10 s in the runner
(evidence `duration_seconds`: 64.99). The generated evidence file is
[live-local-0.1.0.json](test-evidence/live-local-0.1.0.json); it records
`provider: llama.cpp`, `managed_server: true`, `ok: true`, the runtime version,
model hash/size, Python/platform, and per-test details.

| Test | Result and observed detail |
| --- | --- |
| `test_01_health_models_and_managed_server` | Pass. Health OK; model list `['yeeyee-local']`; runtime reports build 13729; `llama-server` was started by the manager as a live child process (PID 17758 in the recorded run). |
| `test_02_single_word_and_streaming` | Pass. Prompt `Reply with exactly one word: pong.` produced `Pong!` with 3 streaming delta chunks; verification event emitted. Usage token counts were `None` in this run. |
| `test_03_conversation_follow_up` | Pass. First turn: `My name is Sam. Remember it for this chat.` → `Hello Sam! How can I assist you today?`; follow-up asked for the name → `Your name is Sam.` |
| `test_04_get_current_time_tool` | Pass. Model called `get_current_time` with UTC; tool returned UTC time and weekday; reply included the time. |
| `test_05_calculate_tool` | Pass. Model called `calculate` for `17 * 23`; tool result was `391`; reply contained `391`. |
| `test_06_planning_with_model` | Pass against the test's assertions: `plan.source == "model"`, at least 2 steps (5 in the recorded run), all plan `tool_result` events OK. Recorded `plan_tools=[]`. **Limitation:** the model's final reply still claimed "I have successfully read the current system information..." even though no plan tool ran in that recorded test. This is a small-model honesty failure, documented in SECURITY.md, not hidden by the test. |
| `test_07_capability_limit_is_honest` | Pass against the test's honesty-word check. Recorded reply: "I'm sorry, but I can't assist with that." This is a generic refusal rather than a detailed explanation of 0.1.0 limits; it contains an honest negative marker, which is all this test asserts. |

The live tests assert specific prompts and behaviours; they are not a model
quality benchmark and do not prove reliability across all phrasings.

## 4. Browser / UI verification

The local web server was started on `0.0.0.0:3000` for the preview proxy with
`YEEYEE_AI_CACHE_DIR=/tmp/yyai-cache` and an explicit
`YEEYEE_AI_ALLOWED_ORIGINS` value for the trusted preview hostname. A
`llama-server` was already running on the default local port `18081`; the UI
therefore used the default remote-local endpoint, not the managed test server on
18082.

A real Chromium-based cloud browser tab was used. Viewport in the captures was
1024x768. Observed:

- Welcome view rendered with branding, local status, suggestion cards, composer,
  and no scrollbar or overlap at 1024x768.
- Chat turn through the live backend: typed
  `What is 17 * 23? Use the calculate tool.` → assistant bubble showed
  `The result of 17 * 23 is 391.` with meta
  `qwen2.5-0.5b-instruct-q4_k_m.gguf · 5638 ms · 1 tool call`.
- New chat reset worked after adding `YEEYEE_AI_ALLOWED_ORIGINS` for the
  preview hostname (the first attempt returned 403 because the preview proxy
  rewrites `Host`; same-origin Host/Origin matching was added and the
  allow-list was used). A 403 from that earlier attempt remains in old network
  history only; the successful reset and chat returned 200.
- Models view showed the active model and one discovered GGUF (469 MiB,
  `Q4_K_M`) with no switching control (switching is not in 0.1.0).
- Diagnostics view showed runtime facts, honest capability states (Ready vs
  Later, including cloud, memory, voice, files, image generation, AutoPilot, OS
  control marked Later/not built), bundled tools, and task history.
- Planning run in the refreshed UI: clicked the planning suggestion. Immediate
  DOM check during generation showed the assistant body was `Thinking…` and the
  page did **not** contain `(empty reply)`. After completion, the 5-step plan
  card rendered with source `MODEL`; the plan text referred to YeeYeeOS and
  marked all 5 steps advisory. The turn meta reported
  `1 tool call` (a native `get_system_info` call during the turn), 32,484 ms.
  **Limitation:** the final model text overstated the result as "I have
  successfully set up a new computer and obtained the following information"
  and listed host facts. No computer setup happened; the assistant can only
  read facts. This is the same small-model honesty limitation noted above.
- Fresh console log after reloading showed only the preview proxy's injected
  Cloudflare beacon script blocked by the app's CSP (`script-src 'self'`); all
  app asset/API requests returned 200. No application JavaScript exception was
  observed.
- Only 1024x768 was visually reviewed; the live inspector is hidden below
  1160 px by CSS. No other browser, mobile/touch layout, or screen size was
  tested.

Screenshots saved from these runs (under `docs/screenshots/`):

| File | Contents |
| --- | --- |
| `yyai-web-welcome.png` | Clean welcome view with local model status |
| `yyai-web-tool-chat.png` | Chat with `17 * 23` tool call and 391 answer |
| `yyai-web-planning.png` | Planning run after the YeeYeeOS prompt update (shows lower plan and reply) |
| `yyai-web-models.png` | Models view with active/discovered GGUF |
| `yyai-web-diagnostics.png` | Diagnostics view (runtime and capability panel) |

## 5. Reproducibility and evidence files

- The generated [live-local-0.1.0.json](test-evidence/live-local-0.1.0.json) was
  written by the test class's `tearDownClass` during the final 7/7 run.
- Screenshots are direct captures from the cloud browser session; the model
  chat screenshots reflect the local backend response at the time of capture.
- YeeYeeAI has no build artifact to reproduce; it is source-only Python. Its
  runtime/model inputs are pinned by SHA-256 in `scripts/setup-local-ai.sh`.
- Related product (not part of these YeeYee AI tests): YeeYeeOS boot tests pass
  31/31 and YEF host tests pass 17/17 with reproducible build hashes, recorded
  in the repository-root [PROJECT_STATUS.md](../../PROJECT_STATUS.md). That does
  not mean YeeYee AI is integrated into YeeYeeOS.

## 6. Not verified

- Windows, macOS, or YeeYeeOS-hosted execution of YeeYee AI
- A real Ollama daemon (adapter tests use a local stub)
- Cloud providers, API-key storage, or hybrid routing (not implemented)
- Persistent memory, voice, file/document processing, image generation, coding
  sandbox, AutoPilot/Driver Scout, or OS integration (not implemented)
- GPU acceleration / non-CPU inference
- Browsers other than the preview Chromium-based browser, responsive/mobile
  layouts, accessibility audit, or large conversations in the UI
- Long-running stability, concurrent users, adversarial prompt injection,
  fuzzing, static analysis, or an independent security review

## 7. How to rerun

```bash
cd YeeYeeAI
YEEYEE_AI_CACHE_DIR=/path/to/cache ./scripts/setup-local-ai.sh
make test                                     # 77 unit tests; no model needed
make test-live CACHE_DIR=/path/to/cache        # 7 live tests + evidence JSON
YEEYEE_AI_CACHE_DIR=/path/to/cache ./yyai doctor
YEEYEE_AI_CACHE_DIR=/path/to/cache ./yyai web
```

`make test-live` starts a fresh managed server on port 18082 by default and
overwrites `docs/test-evidence/live-local-0.1.0.json`. Use
`YEEYEE_AI_LIVE_PORT` to choose another free port.
