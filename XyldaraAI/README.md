# Xyldara AI (XYAI) 0.2.0

**XYLDARA AI**
Developed by YeeYeeDevelopment
Copyright © 2026 YeeYeeDevelopment.
**YOUR SYSTEM. YOUR AI. YOUR RULES.**

Xyldara AI is the native AI assistant project for XYLDARA OS. Version **0.2.0**
builds on the real local core with an **opt-in OpenAI-compatible cloud
provider** and **local-only / auto / cloud-preferred routing**. It keeps the
Python 3.10+ standard-library core, four read-only/compute tools, advisory
planning, CLI, and local web interface, now in the XYLDARA OS palette:
**graphite, titanium, and crimson**.

XYLDARA OS 0.7.0 ships this backend with an **OS integration 0.1.0 preview**
(`xyldara-ai`, see `../docs/AI.md`): `xyai os status` reads read-only OS facts
(OS release, kernel, CPU, memory, disk, uptime, session, and the xyldara-hwd
hardware report summary), and `xyai os ask` answers OS, time, arithmetic, text
count, and capability questions deterministically offline. The OS route adds
one read-only tool, `get_os_status`, to the four core tools. No language model
is bundled in the OS image; free-form answers need a local model installed,
and the OS integration is always local-only (no cloud).

Version 0.2.0 is a partial implementation of the cloud/routing milestone, not
the finished assistant. See the [implementation checklist](docs/IMPLEMENTATION_CHECKLIST.md)
for completed, partial, and unimplemented requirements and the
[roadmap](docs/ROADMAP.md) for the remaining milestones.

## Verified state at a glance

- **108 unit tests pass** (`make test`, `Ran 108 tests ... OK`), including
  OpenAI-compatible cloud provider tests against a local stub server, routing
  mode/fallback tests, two deterministic capability-guard tests, and 18
  XYLDARA OS integration tests (read-only OS facts, offline answers, no-model
  fallback, local-model wiring, local-only config).
- **7/7 live local tests pass** on 2026-12-27 (45.9 s, exit 0) with a freshly
  started managed `llama-server` and the pinned Qwen2.5-0.5B-Instruct Q4_K_M
  GGUF. Evidence:
  [docs/test-evidence/live-local-0.2.0.json](docs/test-evidence/live-local-0.2.0.json).
- **`xyai doctor`: 10 passed, 0 failed**, including the local live inference
  check and a cloud-authorization check.
- Web UI (Chat, Models, Diagnostics) was exercised in a real browser against the
  local backend, including a live `calculate` tool call. See
  [docs/TEST_EVIDENCE.md](docs/TEST_EVIDENCE.md).
- **Not verified:** a real external cloud endpoint or key, Windows, macOS,
  physical XYLDARA OS hardware, a real Ollama daemon, or non-Chromium browsers.
  Cloud protocol behaviour is verified only with a local stub server.

![Xyldara AI local chat in the graphite, titanium, and crimson interface](docs/screenshots/xyai-web-tool-chat.png)

## What works in 0.2.0

**Core engine** (`xyldara_ai/engine.py`, `conversation.py`, `reasoning/`, `orchestration/`)

- Streaming conversations with follow-up context and a bounded character budget.
- Deterministic first-pass natural-language intent classification.
- Extractive context compression for older turns (no second model, no invented
  facts).
- Multi-step planning: compact JSON-mode prompt, validated parsing,
  conservative tool mapping from specific step phrases, and a deterministic
  heuristic fallback. Plans are **advisory**; only registered read-only tools can
  run automatically.
- Native function calling for bundled tools, with schema validation, JSON
  argument checks, bounded tool rounds, and a final no-tools answer round.
- Response verification: cleans control/special tokens, rejects empty or
  oversized replies, blocks configured secrets, retries once when a reply is
  empty, and redacts secrets from errors. It does not detect every false action
  claim from the small model.
- Deterministic capability-limit guard: questions asking whether Xyldara AI can
  install drivers/software, control the computer, change/delete files, run
  commands, or restart the system get a fixed honest reply without calling the
  model. English pattern matching only; other phrasings still rely on the model
  and prompt.
- In-memory task tracking with steps, events, cancellation, and error states.
- New session, stop/cancel, and `/save` / `/load` session JSON.

**Local AI connection** (`xyldara_ai/providers/`)

- `llama.cpp` provider over the local HTTP API with streaming, tool-call
  accumulation, health checks, model listing, bounded retry, and optional local
  bearer token from the environment.
- Managed loopback-only `llama-server` startup on a fresh port when no healthy
  server is present.
- Ollama provider adapter (streaming, models, tool calls), covered by unit tests
  with a stub server. A real Ollama installation was **not** available for live
  testing.
- GGUF discovery in the cache models directory.

**Cloud AI and routing (new, partial)**

- `CloudProvider` (`providers/cloud.py`) speaks the OpenAI-compatible
  `/v1/models` and `/v1/chat/completions` protocol: streaming SSE, tool-call
  delta reassembly, JSON `response_format` pass-through, token usage when the
  endpoint returns it, timeouts, bounded retries on HTTP 429/5xx (with
  `Retry-After` support up to 5 s), and no retry on HTTP 400/401.
- **Off by default.** Cloud is used only when `cloud.enabled = true`, a cloud
  model is configured, and the API key is present in the environment variable
  named by `cloud.api_key_env` (default `XYLDARA_AI_CLOUD_API_KEY`). Keys are not
  written to config files or returned by status APIs; they are redacted from
  errors and blocked from streamed replies.
- **Routing modes** (`providers/router.py`):
  - `local-only` (default) tries only `llama.cpp` and Ollama; cloud is never
    probed or contacted.
  - `auto` prefers local providers and falls back to an enabled, authorized cloud
    provider only if no local provider is ready.
  - `cloud-preferred` tries an enabled cloud provider first, then falls back to
    local providers.
- `xyai doctor` reports cloud authorization and the selected route; the web UI
  shows provider, mode, cloud configured/active state, and privacy posture.

**Tools and permissions** (`xyldara_ai/tools/`)

Exactly four bundled tools exist, all read-only or pure compute:

| Tool | Permission | What it does |
| --- | --- | --- |
| `get_current_time` | `time.read` | Current date/time for an IANA timezone |
| `get_system_info` | `system.read` | Non-sensitive OS, CPU, memory, and version facts |
| `calculate` | `compute` | Safe arithmetic through an AST allow-list |
| `count_text` | `text.read` | Character, word, line, and sentence counts |

The XYLDARA OS integration adds one more read-only tool, `get_os_status`
(permission `system.read`), in a separate OS registry: it reads XYLDARA OS
facts and the xyldara-hwd hardware summary. The core registry stays at four
tools.

`PermissionManager` auto-allows those four low-risk scopes, requires an explicit
approval callback for anything else, applies a deny list before approval, and
always requires approval for a destructive tool. No tool can write files,
execute commands, use the network, or control the operating system. Unknown
tools and invalid arguments are rejected and returned to the model as errors.

**Interfaces**

- CLI: `xyai chat`, `ask [--json]`, `doctor`, `models`, `web`, `os status|ask [--json]`,
  `version`.
- Local web server (`xyai web`) bound to `127.0.0.1:3000` by default, serving an
  original graphite / titanium / crimson interface with the geometric X emblem
  and Chat, Models, and Diagnostics views (refreshed 2026-12-31). It has no
  external JavaScript or CSS dependencies, streaming over
  Server-Sent Events, Stop, New chat, and safe text-only rendering.
- Strict security headers (CSP with no inline scripts, `X-Frame-Options: DENY`,
  `nosniff`, no-referrer, restrictive Permissions-Policy), a 32 KiB request body
  cap, an 8,000-character message cap, and a single in-flight chat lock.

More real captures: [welcome](docs/screenshots/xyai-web-welcome.png),
[Models](docs/screenshots/xyai-web-models.png),
[Diagnostics](docs/screenshots/xyai-web-diagnostics.png),
[planning view](docs/screenshots/xyai-web-planning.png).

## Not built yet

No placeholder buttons or simulated features are included for these:

- Persistent memory, SQLite, vector search, user preferences (0.3.0)
- OS keychain/secret-service storage for cloud keys
- A consent dialog or in-UI switch for routing mode/cloud authorization
- Task-complexity, hardware, internet, privacy-classification, or cost-based
  routing; a persistent token/cost ledger
- In-UI model switching or selection
- Additional native cloud adapters beyond OpenAI-compatible HTTP
- Voice input/output or wake word
- File/document intelligence, local document analysis, PDF/DOCX/CSV support
- Image generation
- Coding assistant workflows, sandboxed code execution, repository editing
- Xyldara AutoPilot, Driver Scout, hardware diagnosis, or driver installation
- XYLDARA OS system control, file access, app launching, or computer control
  (the 0.1.0 OS integration preview reads OS facts read-only only)
- Qt 6/QML desktop shell or Rust core

## Quick start

Requirements for the verified Linux x86-64 path: Python 3.10+ (tested 3.12.3),
Bash, `curl`, `tar`, `sha256sum`, and a CPU capable of running the small Q4 model
comfortably (2 threads were used in verification; timings vary by machine).
No third-party Python packages are required.

```bash
cd XyldaraAI

# 1. Download the pinned llama.cpp Ubuntu x64 runtime and starter GGUF model.
#    Files go to .cache/ by default and both are SHA-256 verified.
./scripts/setup-local-ai.sh

# 2. Check runtime, model, routing, cloud authorization, live inference, assets.
./xyai doctor

# 3. Use it.
./xyai chat
./xyai ask "What time is it in UTC? Use the get_current_time tool."
./xyai ask --json "What is 17 * 23? Use the calculate tool."
./xyai web            # http://127.0.0.1:3000
```

The setup script downloads about 24 MB for the runtime and 469 MiB for
`qwen2.5-0.5b-instruct-q4_k_m.gguf`. Internet access is needed only for that
download; local chat runs offline afterward. If the cache is elsewhere, set
`XYLDARA_AI_CACHE_DIR=/path/to/cache` for every command (the verification used
`/tmp/xyai-cache`). On a non-Ubuntu-x64 host, supply your own `llama-server`
build with `XYLDARA_AI_RUNTIME`, or run a server yourself and use
`--no-managed-server --base-url http://127.0.0.1:18081`.

### Optional: enable an authorized cloud model

Cloud is off by default. Enabling it and providing the environment key is the
explicit authorization to send conversation content to that endpoint. Start with
`auto` (local first, cloud only if local is unavailable) or
`cloud-preferred` (cloud first, local fallback).

```bash
export XYLDARA_AI_CLOUD_ENABLED=1
export XYLDARA_AI_CLOUD_URL="https://api.openai.com/v1"   # any OpenAI-compatible base URL
export XYLDARA_AI_CLOUD_MODEL="<provider model id>"
export XYLDARA_AI_CLOUD_API_KEY="<secret>"                 # read from env; never in JSON config
export XYLDARA_AI_MODE="auto"                              # or cloud-preferred
# Optional: XYLDARA_AI_CLOUD_API_KEY_ENV changes the env variable name
./xyai doctor
```

`cloud-preferred` and `--provider cloud` are rejected when cloud is not enabled;
a model and endpoint are validated. Plain HTTP endpoints are allowed for local
test stubs/compatible proxies, so use HTTPS for any remote provider. A live
external cloud call was **not** tested in this workspace; the provider is
covered by a stub server test.

Pinned downloads (also listed in [THIRD_PARTY.md](THIRD_PARTY.md)):

| Item | Version | SHA-256 |
| --- | --- | --- |
| `llama-b13729-bin-ubuntu-x64.tar.gz` | build `b13729` | `13beb4f4e63e957da0488131eaf19358097f2870ecb690e42eac845575c65d9e` |
| `qwen2.5-0.5b-instruct-q4_k_m.gguf` | Qwen2.5-0.5B-Instruct Q4_K_M | `74a4da8c9fdbcd15bd1f6d01d621410d31c6fc00986f5eb687824e7b93d7a9db` |

Example configuration: [config/xyldara_ai.example.json](config/xyldara_ai.example.json).

## CLI

```text
xyai [--config FILE] [--provider {auto,llama.cpp,ollama,cloud}]
     [--mode {local-only,auto,cloud-preferred}] [--model PATH]
     [--base-url URL] [--no-managed-server] [--max-tokens N]
     [--temperature T]
     {chat,ask,doctor,models,web,os,version}
```

- `chat` is interactive. Slash commands: `/help`, `/new`, `/status`, `/tools`,
  `/tasks`, `/save <file>`, `/load <file>`, `/quit`.
- `ask` runs one prompt and exits; `--json` emits events and the final record.
- `doctor` checks Python, branding, config, cloud authorization, runtime, local
  model, provider selection, model listing, live inference, and web assets.
- `models` lists local GGUF files and the active provider's models.
- `web` serves the local interface; `--host` / `--port` override the config.
- `os status [--json]` prints read-only XYLDARA OS facts and the assistant
  status (offline or local model, tools, local-only mode).
- `os ask [--json] <question>` answers offline first (OS facts, time, arithmetic,
  text counts, capability limits) and uses a local model only for free-form
  questions when one is installed; otherwise it says no local model is
  installed. The `os` commands always run in `local-only` mode.
- `version` prints the developer identity block.

## Configuration and environment

Precedence: built-in defaults → JSON config file → environment variables → CLI
overrides. All values are validated; invalid values fail with a clear message.
Secrets are never stored by Xyldara AI and are not printed by status output.

| Variable | Default | Purpose |
| --- | --- | --- |
| `XYLDARA_AI_CONFIG` | unset | JSON config path |
| `XYLDARA_AI_CACHE_DIR` | `XyldaraAI/.cache` | Runtime, model, and log cache root |
| `XYLDARA_AI_RUNTIME` | `<cache>/llama.cpp/llama-server` | llama.cpp server binary |
| `XYLDARA_AI_MODELS_DIR` | `<cache>/models` | GGUF search directory |
| `XYLDARA_AI_MODEL` | starter filename under models dir | Active GGUF path or filename |
| `XYLDARA_AI_PROVIDER` | `auto` | `auto`, `llama.cpp`, `ollama`, or `cloud` |
| `XYLDARA_AI_MODE` | `local-only` | `local-only`, `auto`, or `cloud-preferred` |
| `XYLDARA_AI_LLAMA_URL` | `http://127.0.0.1:18081` | Existing llama.cpp server URL |
| `XYLDARA_AI_LLAMA_MANAGED` | `1` | Allow starting `llama-server` automatically (`0`/`false` disables) |
| `XYLDARA_AI_OLLAMA_URL` | `http://127.0.0.1:11434` | Ollama endpoint |
| `XYLDARA_AI_OLLAMA_MODEL` | `qwen2.5:0.5b` | Ollama model name |
| `XYLDARA_AI_CLOUD_ENABLED` | `0` | Explicit opt-in to cloud routing |
| `XYLDARA_AI_CLOUD_URL` | `https://api.openai.com/v1` | OpenAI-compatible base URL |
| `XYLDARA_AI_CLOUD_MODEL` | empty | Required cloud model id when cloud is enabled |
| `XYLDARA_AI_CLOUD_API_KEY_ENV` | `XYLDARA_AI_CLOUD_API_KEY` | Name of the env variable that holds the cloud key |
| `XYLDARA_AI_CLOUD_TIMEOUT` | `120` | Cloud request timeout in seconds |
| `XYLDARA_AI_CLOUD_MAX_RETRIES` | `2` | Retries on HTTP 429/5xx and transient failures (0–5) |
| `XYLDARA_AI_MAX_TOKENS` | `384` | Maximum tokens per model reply |
| `XYLDARA_AI_TEMPERATURE` | `0.25` | Sampling temperature (`0.0`–`2.0`) |
| `XYLDARA_AI_STYLE` | `balanced` | Personality style: `balanced`, `concise`, `technical`, `friendly` |
| `XYLDARA_AI_WEB_HOST` / `XYLDARA_AI_WEB_PORT` | `127.0.0.1` / `3000` | Web bind address / port |
| `XYLDARA_AI_ALLOWED_ORIGINS` | unset | Comma-separated extra origins permitted for POSTs behind a trusted reverse proxy |
| `XYLDARA_AI_LOCAL_API_KEY` | unset | Optional bearer token for a llama.cpp server |
| `XYLDARA_AI_CLOUD_API_KEY` | unset | Cloud provider key (default env variable; never stored) |
| `XYLDARA_AI_API_KEY` | unset | Additional secret value redacted from errors |

`XYLDARA_AI_ALLOWED_ORIGINS` relaxes only the browser-origin check for a trusted
proxy. It is not authentication; keep the default loopback bind unless you
control who can reach the port.

## Local web API

| Method | Path | Purpose |
| --- | --- | --- |
| GET | `/api/status` | Version, provider, model, mode, cloud status (no secrets), capabilities, tools |
| GET | `/api/models` | Active model and discovered models; switching is not supported |
| GET | `/api/session` | Session ID, turn count, and visible user/assistant messages |
| GET | `/api/tasks` | Recent in-memory task records |
| POST | `/api/chat` | JSON `{ "message": "..." }`; responds with `text/event-stream` SSE events |
| POST | `/api/cancel` | Cancel the active task |
| POST | `/api/session/reset` | Clear the conversation when no reply is streaming |

SSE event types are `turn_start`, `plan`, `tool_call`, `tool_result`, `delta`,
`verification`, `done`, and `error`. POST requests require
`Content-Type: application/json`; cross-origin POSTs are rejected unless the
origin matches the server host/port or the explicit allow-list. The server is
single-session and has no user accounts.

## Tests

```bash
make test        # 108 unit tests (six non-live modules; Ran 108 tests, OK)
make test-live CACHE_DIR=/path/to/cache   # 7 live local tests against the pinned model
make test-all CACHE_DIR=/path/to/cache
make doctor CACHE_DIR=/path/to/cache
```

Live tests start their own managed `llama-server` on port `18082` (override with
`XYLDARA_AI_LIVE_PORT`) and write
`docs/test-evidence/live-local-0.2.0.json`. They fail instead of skipping when
`XYLDARA_AI_LIVE_TESTS=1`. See [docs/TEST_EVIDENCE.md](docs/TEST_EVIDENCE.md) for
the observed output, timings, and limitations of the test evidence.

## Project layout

```text
XyldaraAI/
  xyai                     Checkout launcher (no install needed)
  pyproject.toml           Package metadata; zero dependencies; console script `xyai`
  Makefile                 test, test-live, doctor, models, web, setup-local
  config/                  Example JSON configuration
  scripts/                 Pinned local runtime/model setup and manual server launcher
  xyldara_ai/
    cli.py                 CLI, interactive chat, doctor, models, web entry
    config.py              JSON/env/CLI configuration and validation
    engine.py              Turn orchestration, streaming, tools, verification, cancel
    conversation.py        Session history, bounded context, JSON import/export
    prompts.py             System prompt and personality
    types.py, errors.py    Shared data types and error hierarchy
    os_integration.py      XYLDARA OS 0.1 preview: read-only OS facts, get_os_status, offline answers
    reasoning/             Deterministic NLU, JSON extraction, verifier, extractive summary
    orchestration/         Planner and task tracker
    providers/             Provider base, llama.cpp client/manager, Ollama, cloud, discovery, router
    tools/                 Tool registry, permissions, bundled read-only tools
    web/                   Local HTTP/SSE server and self-contained graphite/titanium/crimson UI
  tests/                   108 unit tests + 7 live local tests
  docs/                    Architecture, security, roadmap, checklist, test evidence, screenshots
  LICENSE                  Xyldara AI proprietary development license
  THIRD_PARTY.md           Runtime, model, and tool license inventory
```

The master-prompt target tree (`apps/desktop`, `memory`, `permissions`, `cloud`,
`features/voice`, etc.) is not created until those subsystems exist; empty
placeholder directories are intentionally avoided.

## Documentation

- [Architecture](docs/ARCHITECTURE.md)
- [Security model and gaps](docs/SECURITY.md)
- [Roadmap](docs/ROADMAP.md)
- [Implementation checklist](docs/IMPLEMENTATION_CHECKLIST.md)
- [Test evidence](docs/TEST_EVIDENCE.md)
- [Third-party inventory](THIRD_PARTY.md)
- [XYLDARA OS project status](../PROJECT_STATUS.md)

## Known limitations in 0.2.0

- The starter 0.5B model is small. It can be verbose, repeat itself, or claim
  something it did not do. In earlier runs it claimed to have read system
  information or set up a computer when it had not. Response verification checks
  structure and secrets, not factual truth.
- The cloud provider is verified only against a local OpenAI-compatible stub.
  Real providers differ in model listing, streaming options, tool-call formats,
  rate limits, and terms; test with your own endpoint before relying on it.
- Cloud keys live in the process environment. There is no OS keychain, encrypted
  store, key rotation UI, or consent dialog yet. Setting `cloud.enabled` and
  exporting the key is the authorization boundary.
- Routing does not yet score task complexity, hardware, internet availability,
  document privacy, or cost. `auto` prefers local and falls back to cloud only
  when local is unhealthy; `cloud-preferred` prefers cloud.
- The web UI uses the original XYLDARA OS geometric X emblem (titanium with a
  crimson center diamond) in the sidebar and favicon. The earlier raster logo
  image from the 0.1.0 design request was not available as a workspace file and
  is not embedded.
- The web UI hides its live inspector below 1160 px width; it was visually
  reviewed only at a 1024x768 browser viewport. No touch or mobile layout tests
  were done.
- The managed server launcher was verified only on Linux x86-64 with the pinned
  Ubuntu runtime. Windows, macOS, and GPU acceleration are untested.
- Context compression is extractive and local; it is not semantic memory.

## License and ownership

Xyldara AI original source code and documentation are proprietary under
[LICENSE](LICENSE) (`LicenseRef-XyldaraAI-Proprietary`). The inference engine and
model are separate third-party works under their own licenses and are not
YeeYeeDevelopment property; cloud providers are external services under their
own terms. See [THIRD_PARTY.md](THIRD_PARTY.md). XYLDARA OS original code remains
under the repository root [LICENSE](../LICENSE).

**XYLDARA AI — YOUR SYSTEM. YOUR AI. YOUR RULES.**
