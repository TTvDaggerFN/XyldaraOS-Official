# YeeYee AI (YYAI) 0.1.0

**YEEYEE AI**
Developed by YeeYeeDevelopment
Copyright © 2026 YeeYeeDevelopment.
**YOUR SYSTEM. YOUR AI. YOUR RULES.**

YeeYee AI is the native AI assistant project for YeeYeeOS. Version **0.1.0**
establishes the real core engine and a working **local** AI connection: a
provider-neutral orchestration engine, streaming chat, a planner, verified
responses, four read-only/compute tools with a permission layer, task tracking,
a CLI, and an original local web interface.

This is the first milestone, not the finished assistant. It runs as a modular
Python 3.10+ package using only the Python standard library. The preferred
long-term stack (Rust core, Qt 6/QML desktop shell, SQLite memory, cloud routing,
and YeeYeeOS service integration) is listed in the [roadmap](docs/ROADMAP.md)
and is **not** claimed here. See [IMPLEMENTATION_CHECKLIST.md](docs/IMPLEMENTATION_CHECKLIST.md)
for the exact completed, partial, and unimplemented requirements.

## Verified state at a glance

- **77 unit tests pass** (`make test` runs the five unit modules explicitly:
  `Ran 77 tests ... OK`). Running `unittest discover` over all test modules also
  prints `Ran 77 tests ... OK (skipped=1)` when the live class is skipped.
- **7/7 live local tests pass** on 2026-12-27 with a freshly started managed
  `llama-server` and the pinned Qwen2.5-0.5B-Instruct Q4_K_M GGUF. Evidence:
  [docs/test-evidence/live-local-0.1.0.json](docs/test-evidence/live-local-0.1.0.json).
- **`yyai doctor`: 9 passed, 0 failed**, including a live local inference reply.
- Web UI (Chat, Models, Diagnostics) was exercised in a real browser against the
  local backend, including a live `calculate` tool call. See
  [docs/TEST_EVIDENCE.md](docs/TEST_EVIDENCE.md).
- Not verified: Windows, macOS, physical YeeYeeOS hardware, a real Ollama
  daemon, cloud providers, or non-Chromium browsers.

![YeeYee AI local chat with a calculate tool call](docs/screenshots/yyai-web-tool-chat.png)

## What works in 0.1.0

**Core engine** (`yeeyee_ai/engine.py`, `conversation.py`, `reasoning/`, `orchestration/`)

- Streaming conversations with follow-up context and a bounded character budget.
- Deterministic first-pass natural-language intent classification.
- Extractive context compression for older turns (no second model, no invented
  facts).
- Multi-step planning: compact JSON-mode prompt to the local model, validated
  parsing, tool mapping only from specific step phrases, and a deterministic
  heuristic fallback. Plans are **advisory**; only registered read-only tools can
  run automatically.
- Native function calling for bundled tools, with schema validation, JSON
  argument checks, bounded tool rounds, and a final no-tools answer round.
- Response verification: cleans control/special tokens, rejects empty or
  oversized replies, blocks configured secrets, and retries once when a reply
  is empty.
- Task tracking with steps, events, cancellation, and error states (in memory).
- Continue, stop/cancel, new session, and `/save` / `/load` session JSON.

**Local AI connection** (`yeeyee_ai/providers/`)

- `llama.cpp` provider over the local HTTP API with streaming, tool-call
  accumulation, health checks, model listing, bounded retry on transient
  failure, and an optional local API key read from the environment.
- Managed `llama-server` startup on a fresh port when no healthy server is
  present. Managed startup is loopback-only and can be disabled with
  `--no-managed-server` / `YEEYEE_AI_LLAMA_MANAGED=0`.
- Ollama provider adapter (streaming, models, tool calls) covered by unit tests
  with a stub server. A real Ollama installation was **not** available for live
  testing.
- GGUF discovery in the cache models directory and health-aware local routing
  (`llama.cpp` then `ollama`). There are no cloud providers in 0.1.0; `auto`
  and `local-only` both stay local, and `cloud-preferred` is rejected clearly.

**Tools and permissions** (`yeeyee_ai/tools/`)

Exactly four bundled tools exist, all read-only or pure compute:

| Tool | Permission | What it does |
| --- | --- | --- |
| `get_current_time` | `time.read` | Current date/time for an IANA timezone |
| `get_system_info` | `system.read` | Non-sensitive OS, CPU, memory, and version facts |
| `calculate` | `compute` | Safe arithmetic through an AST allow-list |
| `count_text` | `text.read` | Character, word, line, and sentence counts |

`PermissionManager` auto-allows those four low-risk scopes, requires an explicit
approval callback for anything else, applies a deny list before approval, and
always requires approval for a destructive tool. No tool can write files,
execute commands, use the network, or control the operating system. Unknown
tools and invalid arguments are rejected and returned to the model as errors.

**Interfaces**

- CLI: `yyai chat`, `ask [--json]`, `doctor`, `models`, `web`, `version`.
- Local web server (`yyai web`) bound to `127.0.0.1:3000` by default, serving an
  original matte-black / charcoal / metallic-red / gold interface with Chat,
  Models, and Diagnostics views. It has no external JavaScript or CSS
  dependencies, streaming over Server-Sent Events, Stop, New chat, and safe
  text-only rendering.
- Strict security headers (CSP with no inline scripts, `X-Frame-Options: DENY`,
  `nosniff`, no-referrer, restrictive Permissions-Policy), a 32 KiB request body
  cap, an 8,000-character message cap, and a single in-flight chat lock.

![YeeYee AI welcome screen](docs/screenshots/yyai-web-welcome.png)

More real captures: [Models](docs/screenshots/yyai-web-models.png),
[Diagnostics](docs/screenshots/yyai-web-diagnostics.png),
[planning view](docs/screenshots/yyai-web-planning.png).

## Not built yet

No placeholder buttons or simulated features are included for these:

- Cloud AI providers, real hybrid routing, API-key storage, cost/usage tracking
- Persistent memory, SQLite, vector search, user preferences
- Voice input/output or wake word
- File/document intelligence, local document analysis, PDF/DOCX/CSV support
- Image generation
- Coding assistant workflows, sandboxed code execution, repository editing
- YeeYee AutoPilot, Driver Scout, hardware diagnosis, or driver installation
- Any YeeYeeOS system API, file access, app launching, or computer control
- In-UI model switching (the Models view currently reports the one active model)
- Qt 6/QML desktop shell or Rust core

## Quick start

Requirements for the verified Linux x86-64 path: Python 3.10+ (tested 3.12.3),
Bash, `curl`, `tar`, `sha256sum`, and a CPU capable of running the small Q4 model
comfortably (2 threads were used in verification; timings vary by machine).
No third-party Python packages are required.

```bash
cd YeeYeeAI

# 1. Download the pinned llama.cpp Ubuntu x64 runtime and starter GGUF model.
#    Files go to .cache/ by default and both are SHA-256 verified.
./scripts/setup-local-ai.sh

# 2. Check runtime, model, routing, live inference, and web assets.
./yyai doctor

# 3. Use it.
./yyai chat
./yyai ask "What time is it in UTC? Use the get_current_time tool."
./yyai ask --json "What is 17 * 23? Use the calculate tool."
./yyai web            # http://127.0.0.1:3000
```

The setup script downloads about 24 MB for the runtime and 469 MiB for
`qwen2.5-0.5b-instruct-q4_k_m.gguf`. Internet access is needed only for that
download; chat runs offline afterward. If the cache is elsewhere, set
`YEEYEE_AI_CACHE_DIR=/path/to/cache` for every command (the verification used
`/tmp/yyai-cache`). On a non-Ubuntu-x64 host, supply your own `llama-server`
build with `YEEYEE_AI_RUNTIME`, or run a server yourself and use
`--no-managed-server --base-url http://127.0.0.1:18081`.

Pinned downloads (also listed in [THIRD_PARTY.md](THIRD_PARTY.md)):

| Item | Version | SHA-256 |
| --- | --- | --- |
| `llama-b13729-bin-ubuntu-x64.tar.gz` | build `b13729` | `13beb4f4e63e957da0488131eaf19358097f2870ecb690e42eac845575c65d9e` |
| `qwen2.5-0.5b-instruct-q4_k_m.gguf` | Qwen2.5-0.5B-Instruct Q4_K_M | `74a4da8c9fdbcd15bd1f6d01d621410d31c6fc00986f5eb687824e7b93d7a9db` |

Example configuration: [config/yeeyee_ai.example.json](config/yeeyee_ai.example.json).

## CLI

```text
yyai [--config FILE] [--provider {auto,llama.cpp,ollama}]
     [--mode {local-only,auto}] [--model PATH] [--base-url URL]
     [--no-managed-server] [--max-tokens N] [--temperature T]
     {chat,ask,doctor,models,web,version}
```

- `chat` is interactive. Slash commands: `/help`, `/new`, `/status`, `/tools`,
  `/tasks`, `/save <file>`, `/load <file>`, `/quit`.
- `ask` runs one prompt and exits; `--json` emits events and the final record.
- `doctor` checks Python, branding, config, runtime, model, routing, model
  listing, live inference, and web assets.
- `models` lists local GGUF files and provider-reported models.
- `web` serves the local interface; `--host` / `--port` override the config.
- `version` prints the developer identity block.

## Configuration and environment

Precedence: built-in defaults → JSON config file → environment variables → CLI
overrides. All values are validated; invalid values fail with a clear message.
Secrets are never stored by YeeYee AI and are not printed by status output.

| Variable | Default | Purpose |
| --- | --- | --- |
| `YEEYEE_AI_CONFIG` | unset | JSON config path |
| `YEEYEE_AI_CACHE_DIR` | `YeeYeeAI/.cache` | Runtime, model, and log cache root |
| `YEEYEE_AI_RUNTIME` | `<cache>/llama.cpp/llama-server` | llama.cpp server binary |
| `YEEYEE_AI_MODELS_DIR` | `<cache>/models` | GGUF search directory |
| `YEEYEE_AI_MODEL` | starter filename under models dir | Active GGUF path or filename |
| `YEEYEE_AI_PROVIDER` | `auto` | `auto`, `llama.cpp`, or `ollama` |
| `YEEYEE_AI_MODE` | `local-only` | `local-only` or `auto` (both stay local in 0.1.0) |
| `YEEYEE_AI_LLAMA_URL` | `http://127.0.0.1:18081` | Existing llama.cpp server URL |
| `YEEYEE_AI_LLAMA_MANAGED` | `1` | Allow starting `llama-server` automatically (`0`/`false` disables) |
| `YEEYEE_AI_OLLAMA_URL` | `http://127.0.0.1:11434` | Ollama endpoint |
| `YEEYEE_AI_OLLAMA_MODEL` | `qwen2.5:0.5b` | Ollama model name |
| `YEEYEE_AI_MAX_TOKENS` | `384` | Maximum tokens per model reply |
| `YEEYEE_AI_TEMPERATURE` | `0.25` | Sampling temperature (`0.0`–`2.0`) |
| `YEEYEE_AI_STYLE` | `balanced` | Personality style: `balanced`, `concise`, `technical`, `friendly` |
| `YEEYEE_AI_WEB_HOST` / `YEEYEE_AI_WEB_PORT` | `127.0.0.1` / `3000` | Web bind address / port |
| `YEEYEE_AI_ALLOWED_ORIGINS` | unset | Comma-separated extra origins permitted for POSTs behind a trusted reverse proxy |
| `YEEYEE_AI_LOCAL_API_KEY` | unset | Optional bearer token for a llama.cpp server |
| `YEEYEE_AI_API_KEY` | unset | Additional secret value redacted from errors (no cloud provider uses it yet) |

`YEEYEE_AI_ALLOWED_ORIGINS` relaxes only the browser-origin check for a trusted
proxy. It is not authentication; keep the default loopback bind unless you
control who can reach the port.

## Local web API

| Method | Path | Purpose |
| --- | --- | --- |
| GET | `/api/status` | Version, provider, model, capabilities, tool metadata, configuration summary |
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
make test        # 77 unit tests (five non-live modules; Ran 77 tests, OK)
make test-live CACHE_DIR=/path/to/cache   # 7 live tests against the pinned model
make test-all CACHE_DIR=/path/to/cache
make doctor CACHE_DIR=/path/to/cache
```

Live tests start their own managed `llama-server` on port `18082` (override with
`YEEYEE_AI_LIVE_PORT`) and write
`docs/test-evidence/live-local-0.1.0.json`. They fail instead of skipping when
`YEEYEE_AI_LIVE_TESTS=1`. See [docs/TEST_EVIDENCE.md](docs/TEST_EVIDENCE.md) for
the observed output, timings, and limitations of the test evidence.

## Project layout

```text
YeeYeeAI/
  yyai                     Checkout launcher (no install needed)
  pyproject.toml           Package metadata; zero dependencies; console script `yyai`
  Makefile                 test, test-live, doctor, models, web, setup-local
  config/                  Example JSON configuration
  scripts/                 Pinned local runtime/model setup and manual server launcher
  yeeyee_ai/
    cli.py                 CLI, interactive chat, doctor, models, web entry
    config.py              JSON/env/CLI configuration and validation
    engine.py              Turn orchestration, streaming, tools, verification, cancel
    conversation.py        Session history, bounded context, JSON import/export
    prompts.py             System prompt and personality
    types.py, errors.py    Shared data types and error hierarchy
    reasoning/             Deterministic NLU, JSON extraction, verifier, extractive summary
    orchestration/         Planner and task tracker
    providers/             Provider base, llama.cpp client/manager, Ollama, discovery, router
    tools/                 Tool registry, permissions, bundled read-only tools
    web/                   Local HTTP/SSE server and self-contained static UI
  tests/                   77 unit tests + 7 live local tests
  docs/                    Architecture, security, roadmap, checklist, test evidence, screenshots
  LICENSE                  YeeYee AI proprietary development license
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
- [YeeYeeOS project status](../PROJECT_STATUS.md)

## Known limitations in 0.1.0

- The starter 0.5B model is small. It can be verbose, repeat itself, or state
  something it did not do. In one live planning run it claimed to have read
  system information even though no plan tool ran. Response verification checks
  structure and secrets, not factual truth.
- Planning is advisory: steps without a validated read-only tool are never
  executed, and the assistant cannot act on the computer.
- Tool mapping is conservative phrase matching after JSON planning; a valid
  plan can end up with no actionable steps.
- The web UI hides its live inspector below 1160 px width; it was visually
  reviewed only at a 1024x768 browser viewport. No touch or mobile layout tests
  were done.
- The managed server launcher was verified only on Linux x86-64 with the pinned
  Ubuntu runtime. Windows, macOS, and GPU acceleration are untested.
- Context compression is extractive and local; it is not semantic memory.

## License and ownership

YeeYee AI original source code and documentation are proprietary under
[LICENSE](LICENSE) (`LicenseRef-YeeYeeAI-Proprietary`). The inference engine and
model are separate third-party works under their own licenses and are not
YeeYeeDevelopment property; see [THIRD_PARTY.md](THIRD_PARTY.md). YeeYeeOS
original code remains under the repository root [LICENSE](../LICENSE).

**YEEYEE AI — YOUR SYSTEM. YOUR AI. YOUR RULES.**
