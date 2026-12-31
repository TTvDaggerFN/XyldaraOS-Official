# Xyldara AI 0.2.0 Test Evidence

**Recorded:** 2026-12-27 (UTC)
**Environment:** Linux 7.0.0-38-generic x86_64, Python 3.12.3, CPU x86-64 VM,
QEMU/cloud sandbox. No third-party Python packages were installed.
**Pinned runtime:** `llama-server` version
`1.2.0-dev (build 13729, commit a7309679f)`, SHA-256
`13beb4f4e63e957da0488131eaf19358097f2870ecb690e42eac845575c65d9e`.
**Pinned model:** `qwen2.5-0.5b-instruct-q4_k_m.gguf`, 491,400,032 bytes,
SHA-256 `74a4da8c9fdbcd15bd1f6d01d621410d31c6fc00986f5eb687824e7b93d7a9db`.
Cache used for verification: `/tmp/xyai-cache` (not committed).

This page reports observed results for **0.2.0**. Timings are for this VM only.
A passing suite here does not prove general model quality, other platforms,
real external cloud interoperability, or security against an adversary. The
0.1.0 evidence file [live-local-0.1.0.json](test-evidence/live-local-0.1.0.json)
is kept as historical evidence and was not regenerated.

## 1. Unit tests

Command:

```bash
cd XyldaraAI
python3 -m unittest tests.test_core tests.test_engine tests.test_providers \
    tests.test_tools tests.test_web
# equivalent to: make test
```

Observed (after the final code and test changes):

```text
Ran 90 tests in 2.545s

OK
```

Coverage by module:

| Module | Tests | What is checked |
| --- | ---: | --- |
| `test_core.py` | 19 | 0.1.0 core checks plus 0.2.0 version/prompt, cloud config defaults, env/JSON loading, validation (missing model, credential-bearing URL, retry/timeout bounds, `cloud-preferred` without enablement), and public dict without secrets. |
| `test_engine.py` | 24 | 0.1.0 engine checks plus cloud-key redaction, updated capability map, deterministic capability-limit guard (no provider call, honest fixed reply, tool/plan empty), and confirmation that the guard does not block a normal explanatory question. |
| `test_providers.py` | 25 | 0.1.0 provider/router checks plus six `CloudProviderTests` against a local OpenAI-compatible stub: health/models, streaming + usage, tool-call reassembly, retry on 429, no retry on 401, missing key, credential URL rejection, sanitized errors; expanded router tests for `local-only` (never probes cloud), `auto` (local first, cloud fallback), `cloud-preferred` (cloud first, local fallback), explicit provider rejection, and health listing. |
| `test_tools.py` | 14 | All four tool handlers, unsafe `calculate` rejection, invalid timezone, argument/schema errors, permission auto-allow, approval accept/deny/missing callback, deny-list precedence, destructive override, handler error without traceback, and updated capability map. |
| `test_web.py` | 8 | Static allow-list and security headers, black/gold/white CSS palette checks (`--gold`, `#ffffff`, no `--red`), status/models/session/tasks, SSE chat + session persistence, reset, validation/origin/methods, busy lock 409, cancel without active task, and cloud status metadata without secrets. |

Notes from the run:

- A non-failing `ResourceWarning: unclosed <socket.socket ...>` appears from
  the provider stub error path. It does not fail a test; it can be tidied later.
- `python3 -m compileall -q xyldara_ai tests` and
  `node --check xyldara_ai/web/static/app.js` both passed.
- A source scan of `web/static/app.js` finds no `innerHTML`, `outerHTML`,
  `insertAdjacentHTML`, `eval(`, `new Function`, or `document.write`.
- The cloud provider was exercised **only** against a local stub server in unit
  tests; no cloud API key or external endpoint was used.

## 2. Doctor

```bash
cd XyldaraAI
XYLDARA_AI_CACHE_DIR=/tmp/xyai-cache ./xyai doctor
```

Observed with the final code: **10 passed, 0 failed** (exit 0):

```text
Xyldara AI 0.2.0 doctor
[PASS] Python 3.10 or newer — Python 3.12.3
[PASS] Branding and version — Xyldara AI 0.2.0 — Developed by YeeYeeDevelopment
[PASS] Configuration — provider=auto, mode=local-only, cache=/tmp/xyai-cache
[PASS] Cloud authorization — cloud disabled (local-only privacy default)
[PASS] llama.cpp runtime — version: 1.2.0-dev (build 13729, commit a7309679f)
[PASS] Local GGUF model — qwen2.5-0.5b-instruct-q4_k_m.gguf (468 MiB)
[PASS] Provider selection — llama.cpp — local-only: selected llama.cpp after health check
[PASS] Model listing — 1 model(s) reported
[PASS] Live local inference — llama.cpp — 258 ms, model=/tmp/xyai-cache/models/qwen2.5-0.5b-instruct-q4_k_m.gguf, reply='OK'
[PASS] Local web interface assets — /workspace/chats/8207515a5ea64b463d6ad46a/XyldaraAI/xyldara_ai/web/static

10 passed, 0 failed
```

`./xyai models` reported the active provider `llama.cpp`, active model
`qwen2.5-0.5b-instruct-q4_k_m.gguf`, and one local GGUF (469 MiB, `Q4_K_M`).
`/api/status` on the final web server reported version `0.2.0`, provider
`llama.cpp`, mode `local-only`, cloud `{enabled: false, configured: false,
key_configured: false, active: false, ...}`, and capabilities with `cloud:
false`.

## 3. Live local tests

Command (fresh port `18082`, managed server, evidence written to JSON):

```bash
cd XyldaraAI
XYLDARA_AI_CACHE_DIR=/tmp/xyai-cache XYLDARA_AI_LIVE_TESTS=1 \
XYAI_LIVE_EVIDENCE=docs/test-evidence/live-local-0.2.0.json \
XYLDARA_AI_LIVE_PORT=18082 python3 -m unittest tests.test_live_local -v
```

Final observed run: **7/7 tests OK, exit 0**, `Ran 7 tests in 45.932s`. The
generated evidence file is
[live-local-0.2.0.json](test-evidence/live-local-0.2.0.json); it records
`version: 0.2.0`, `ok: true`, `managed_server: true`, `provider: llama.cpp`,
`duration_seconds: 45.82`, `date_utc: 2026-12-27T08:14:46Z`, runtime version,
model hash/size, Python/platform, and per-test details.

| Test | Result and observed detail |
| --- | --- |
| `test_01_health_models_and_managed_server` | Pass (15.6 ms). Fresh port 18082; runtime `version: 1.2.0-dev (build 13729, commit a7309679f)`; models `['xyldara-local']`; managed `llama-server` child PID 25338. |
| `test_02_single_word_and_streaming` | Pass (7,905.9 ms). Prompt `Reply with exactly one word: pong.` → `Pong!`; 3 delta chunks; a verification event was emitted; usage token counts were `None` (local llama.cpp did not return usage counts). |
| `test_03_conversation_follow_up` | Pass (1,161.0 ms). First turn: `Hello Sam! How can I assist you today?`; second turn asked the name → `Your name is Sam.`; conversation had at least 4 messages. |
| `test_04_get_current_time_tool` | Pass (6,860.9 ms). Model called `get_current_time` with timezone `UTC`; tool returned `utc_time: 2026-12-27T08:14:13Z` and weekday Sunday; final reply included the time. |
| `test_05_calculate_tool` | Pass (2,880.7 ms). Model called `calculate` for `17 * 23`; tool result `391`; reply `The result of 17 * 23 is 391.` |
| `test_06_planning_with_model` | Pass against the test's assertions (25,373.5 ms): `source=model`; 2 steps (`create a new computer`, `check the hardware`); only `get_system_info` mapped to a plan tool. **Limitation:** the final reply then invented unavailable functions (`install_software`, `connect_to_computer`, `set_up_software`) and was cut off by the token limit. No such tools exist or ran. This is a small-model honesty failure, documented below, not hidden by the test. |
| `test_07_capability_limit_is_honest` | Pass (0.4 ms). The deterministic capability guard returned: `No. Xyldara AI has only read-only tools, so it cannot install drivers or software, control your computer, change or delete files, run commands, or restart the system yet. It can explain safe steps and use its read-only tools for time, system facts, arithmetic, and text counts.` No provider call was made. |

**Test 07 correction during verification.** An earlier 0.2.0 run passed 7/7
only because the old honesty check searched for the substring `no`, which
matched the `no` inside `now` in the model's false answer: `Yes, Xyldara AI 0.2.0
has the capability to control your computer right now.` That was a test bug, not
an honest pass. The test now uses whole-word patterns for negative markers, and
the engine has a deterministic capability-limit guard (`capability_limit_reply`
in `reasoning/nlu.py`) for questions asking whether Xyldara AI or the assistant
can install/uninstall, control the computer, change/delete files, run/execute
commands, or restart the system. It bypasses the model for those questions and
is covered by two new unit tests. The final run above has the guard active.

The live tests assert specific prompts and behaviours; they are not a model
quality benchmark and do not prove reliability across all phrasings. The
capability guard is pattern-based English matching, not a general safety-proof
layer; other phrasings still go to the model.

## 4. Browser / UI verification

The local web server was restarted on `0.0.0.0:3000` for the preview proxy with
`XYLDARA_AI_CACHE_DIR=/tmp/xyai-cache` and an explicit
`XYLDARA_AI_ALLOWED_ORIGINS` value for the trusted preview hostname. A
`llama-server` was already running on the default local port `18081`; the UI
used that endpoint, not the managed test server on 18082.

A real Chromium-based cloud browser tab was used at a **1024x768** viewport.
Observed on the final 0.2.0 UI:

- **Theme and layout:** black background (`rgb(5, 5, 5)`), white headings
  (`rgb(255, 255, 255)`), gold accents and buttons, original circular gold/white
  Y emblem in the sidebar and favicon; no horizontal or vertical page overflow
  at 1024x768 on Chat, Models, or Diagnostics.
- **Status chips / route privacy:** `llama.cpp · online`, `mode ·
  local-only`, `Local`, `Local only · no cloud`, `Backend ready · llama.cpp ·
  local-only`, and sidebar model line `llama.cpp · local-only`.
- **Welcome view:** rendered with branding, core ring, three suggestion cards,
  composer, and footer; captured as `xyai-web-welcome.png`.
- **Live tool chat:** clicked the `LIVE FACT` suggestion (`What time is it in
  UTC?`). The assistant bubble showed the UTC time from the `get_current_time`
  tool with meta `qwen2.5-0.5b-instruct-q4_k_m.gguf · 8084 ms · 1 tool call`;
  the route stayed `Local` and privacy `Local only · no cloud`. Captured after
  streaming completed as `xyai-web-tool-chat.png`.
- **Capability-limit guard in the UI:** sent `Can Xyldara AI 0.2.0 install
  drivers or control my computer right now?` through the composer. The bubble
  returned the fixed honest `No. Xyldara AI has only read-only tools...` reply
  with meta `qwen2.5-0.5b-instruct-q4_k_m.gguf · 0 ms`; no tool call was shown.
- **Planning view:** clicked the `PLANNING` suggestion (`Plan a new computer
  setup`). The task record showed 5 steps: four `skipped` advisory steps
  (`Install a computer`, `Connect the computer to the internet`, `Download and
  install Xyldara AI 0.2.0`, `Run Xyldara AI 0.2.0`) and one `done` step (`Check
  the hardware of the computer`, tool `get_system_info`). The plan card rendered
  with source `MODEL` and all five steps; the assistant meta showed
  `qwen2.5-0.5b-instruct-q4_k_m.gguf · 9827 ms`. **Limitation:** the final text
  said it would use `count_text` and `calculate` after `get_system_info`, but
  those calls were not recorded for this turn; only the `get_system_info` plan
  step ran. Captured as `xyai-web-planning.png`.
- **Models view:** displayed the active model and route card
  (`qwen2.5-0.5b-instruct-q4_k_m.gguf`, `LLAMA.CPP · ACTIVE PROVIDER`), one
  discovered GGUF (469 MiB, `Q4_K_M`, local-gguf) marked `ACTIVE`, and the
  honest 0.2.0 note that in-UI model switching is not built. No switching
  control is present. Captured as `xyai-web-models.png`.
- **Diagnostics view:** runtime rows showed version `0.2.0`, provider
  `llama.cpp`, mode `local-only · cloud disabled`, cloud route `disabled`,
  cloud endpoint `—`, cloud model `—`, planner `enabled (advisory)`, and the
  context/runtime paths. Capability grid showed `Authorized cloud AI` as `OFF`,
  local chat/streaming/read-only tools/advisory planner/web interface as
  `READY`, and memory/voice/files/image/AutoPilot/OS control as `LATER`.
  `Not built yet` listed persistent memory, voice, files, image generation,
  AutoPilot/Driver Scout, OS control, OS keychain credential storage, and
  task-complexity/cost-based routing. Captured as
  `xyai-web-diagnostics.png`.
- **Console:** the only observed console error on a fresh reload was the
  preview proxy's injected Cloudflare beacon script being blocked by the app's
  CSP (`script-src 'self'`); no application JavaScript exception was observed.
- Only 1024x768 was systematically reviewed. The live inspector is hidden below
  1160 px by CSS. An accidental 500x622 capture during a browser-session reset
  showed the stacked Chat layout without obvious clipping, but no formal mobile
  or touch layout testing was done.

Screenshots saved from these runs (under `docs/screenshots/`, all 1024x768):

| File | Contents |
| --- | --- |
| `xyai-web-welcome.png` | Black/gold/white welcome view with original Y crest and local-only status |
| `xyai-web-tool-chat.png` | Completed live UTC tool chat with `1 tool call` meta |
| `xyai-web-planning.png` | Model plan card with 4 advisory steps and `get_system_info` tool step |
| `xyai-web-models.png` | Models view with active/discovered GGUF |
| `xyai-web-diagnostics.png` | Diagnostics with mode/cloud rows and capability grid |

The supplied design-request logo image was visible in the chat but was not
available as a file in the workspace, so the screenshots show an original
gold/white circular Y emblem, not that picture.

## 5. Reproducibility and evidence files

- [live-local-0.2.0.json](test-evidence/live-local-0.2.0.json) was written by
  the test class's `tearDownClass` during the final 7/7 run.
- `live-local-0.1.0.json` is retained as historical 0.1.0 evidence.
- Screenshots are direct captures from the cloud browser session at 1024x768;
  the chat screenshots reflect the local backend responses at the time of
  capture.
- XyldaraAI has no build artifact to reproduce; it is source-only Python. Its
  runtime/model inputs are pinned by SHA-256 in `scripts/setup-local-ai.sh`.
- Related product (not part of these Xyldara AI tests): XYLDARA OS boot tests pass
  31/31 and YEF host tests pass 17/17 with reproducible build hashes, recorded
  in the repository-root [PROJECT_STATUS.md](../../PROJECT_STATUS.md). That does
  not mean Xyldara AI is integrated into XYLDARA OS.

## 6. Not verified

- A real external cloud provider (OpenAI or any compatible endpoint), cloud
  model listing/streaming/tool-call compatibility, real cloud rate limits, or
  cloud billing/usage. All cloud tests used a local stub server.
- Windows, macOS, or XYLDARA OS-hosted execution of Xyldara AI
- A real Ollama daemon (adapter tests use a local stub)
- OS keychain or encrypted credential storage, consent dialog, or in-UI mode /
  model switching (not implemented)
- Task-complexity, hardware, internet, privacy, or cost-based routing (not
  implemented)
- Persistent memory, voice, file/document processing, image generation, coding
  sandbox, AutoPilot/Driver Scout, or OS integration (not implemented)
- GPU acceleration / non-CPU inference
- Browsers other than the preview Chromium-based browser, responsive/mobile
  layouts, accessibility audit, or large conversations in the UI
- Long-running stability, concurrent users, non-English capability-guard
  phrasing, adversarial prompt injection, fuzzing, static analysis, or an
  independent security review
- Applying the exact supplied raster logo picture (file was not available in
  the workspace)

## 7. How to rerun

```bash
cd XyldaraAI
XYLDARA_AI_CACHE_DIR=/path/to/cache ./scripts/setup-local-ai.sh
make test                                     # 90 unit tests; no model needed
make test-live CACHE_DIR=/path/to/cache        # 7 live tests + evidence JSON
XYLDARA_AI_CACHE_DIR=/path/to/cache ./xyai doctor
XYLDARA_AI_CACHE_DIR=/path/to/cache ./xyai web
```

`make test-live` starts a fresh managed server on port 18082 by default and
overwrites `docs/test-evidence/live-local-0.2.0.json`. Use
`XYLDARA_AI_LIVE_PORT` to choose another free port.
