# Xyldara AI 0.2.0 Architecture

This document describes the code that exists in `XyldaraAI/` at version 0.2.0.
It is written from the source and from the verification recorded in
[TEST_EVIDENCE.md](TEST_EVIDENCE.md). Planned subsystems are in
[ROADMAP.md](ROADMAP.md), not here.

Version 0.2.0 keeps the 0.1.0 local core and adds an opt-in OpenAI-compatible
cloud provider with mode-aware routing (`local-only`, `auto`,
`cloud-preferred`). Cloud protocol handling is unit-tested against a local
stub; no live external cloud endpoint was available for verification.

## Goals for 0.1.0 (preserved in 0.2.0)

1. Establish an original, provider-neutral core engine rather than a thin chat
   wrapper.
2. Prove a real local AI connection on the target development machine with a
   pinned inference runtime and model.
3. Keep every action behind validated, permission-controlled tools; ship only
   read-only or pure-compute tools for now.
4. Keep the interface honest: what is not built is reported as not built, with
   no placeholder controls.

The implementation uses Python 3.10+ and the standard library only. That was a
deliberate first-milestone choice so the core, provider boundary, permissions,
and tests exist before the Rust/Qt 6 stack and XYLDARA OS service boundary.

## Component map

```text
CLI (cli.py)                    Local web UI (web/static) + HTTP/SSE server (web/server.py)
        \                                      /
         +---------------> Engine (engine.py) <---------------+
                          |  |  |  |  |
     Conversation --------+  |  |  |  +-------- TaskTracker (orchestration/task.py)
     (conversation.py)       |  |  +----------- Planner (orchestration/planner.py)
                             |  +-------------- Reasoning (nlu, structured, verifier, summarizer)
                             +----------------- Provider router (providers/router.py)
                                                |               |               |
                                         llama.cpp        Ollama         cloud provider
                                         (managed or      (external      (OpenAI-compatible,
                                         remote)          server)        opt-in, env key)
                                                |
                                         ToolRegistry + PermissionManager (tools/)
```

`create_engine()` builds the router and adds the cloud provider only when
`cloud.enabled` is true. Provider selection follows the configured mode:
`local-only` considers only local providers, `auto` tries local providers first
and falls back to cloud when no local provider is healthy, and
`cloud-preferred` tries cloud first and falls back to local providers. `Engine.stream_turn()` is the single turn path used by the
CLI, web server, tests, and `complete_turn()` convenience wrapper.

## Turn lifecycle

1. **Input validation** — strip whitespace, reject empty text and text over
   8,000 characters.
2. **Intent pass** — `reasoning/nlu.py` matches deterministic patterns to an
   intent label (`greeting`, `identity`, `capabilities`, `time`, `math`,
   `system_info`, `planning`, `coding`, `files`, `voice`, `image`, `memory`,
   `question`, `small_talk`), extracts math expressions, and decides whether a
   plan is useful (`requires_plan`). It is an explainable hint layer; the model
   handles nuance.
3. **Task start** — a `Task` record is created (IDs `T-000001`, …), started, and
   announced with a `turn_start` event. The user message is added to the
   conversation.
4. **Optional planning** — when `requires_plan` and planning is enabled, the
   planner asks the provider for JSON with `response_format: json_object`, a
   compact XYLDARA OS-aware prompt, `temperature=0.05`, and `max_tokens=320`.
   `_MAX_STEPS` is 5. A step runs only when its title/description matches a
   whitelisted phrase for a registered tool; raw model `tool` fields are
   ignored so small-model mismatches (for example `calculate` on an install
   step) cannot trigger unrelated tools. Parsed steps are recorded on the task.
   If the model output is missing, invalid, empty, or lacks steps, a deterministic
   heuristic plan is used and `plan.source` is `heuristic`. Safe read-only
   steps execute through the tool registry with the normal permission checks;
   other steps are marked `skipped` as advisory.
5. **Streaming tool loop** — at most `max_tool_rounds` (default 4) tool-enabled
   rounds plus a final no-tools round. For each round, context is rebuilt within
   the character budget and the provider is streamed. Text chunks become
   `delta` events. Tool-call fragments are reassembled by
   `ToolCallAccumulator`; invalid JSON arguments are not executed and are
   reported back to the model. Valid calls go through `ToolRegistry.execute()`
   (schema validation → permission check → handler), produce `tool_call` and
   `tool_result` events, are appended as assistant/tool messages in the
   in-flight list, and the loop continues. Tool output is truncated for the
   model and UI (tool result content hard-capped at 6,000 characters).
6. **Answer verification** — `verify_response()` normalizes line endings,
   removes raw chat-template special tokens, strips disallowed control
   characters, enforces non-empty and maximum-length bounds, and rejects any
   reply containing a configured secret. An empty reply gets exactly one
   no-tools retry. Other verification failures end the turn with an `error`
   event.
7. **Completion** — the final answer is stored in conversation history, the task
   is marked completed with a truncated result, and `verification` and `done`
   events are emitted. Errors and cancellation are converted into `error`
   events with codes (`cancelled`, `VerificationError`, etc.) without exposing
   stack traces.

Collaborators:

- `cancel_current()` sets the active task to cancelled; the engine checks this
  between chunks, tool calls, and plan steps, so cancellation interrupts
  streaming and loop execution.
- `complete_turn()` collects events into a `TurnResult` for non-UI callers.

## Conversation and context

`Conversation` keeps the full in-memory message list for the session and builds
the model context separately. Default budget is 5,200 characters
(`generation.context_chars`, minimum 500).

- The system prompt and current in-flight tool messages are reserved first.
- Newest user/assistant messages are kept verbatim while they fit.
- Older turns are represented by `summarize_extractive()`: a bounded list of
  one-line `User:` / `Assistant:` entries (each truncated to 180 characters).
  It does not call a model and cannot add facts.
- The conversation reserves summary overhead and moves kept turns into the
  compressed group when fewer than 160 characters remain for the summary, so the
  budget includes the summary rather than silently overflowing.
- The returned context info (`history_messages`, `kept_messages`,
  `summarized_messages`, `context_chars`, `context_budget`, `compressed`) is
  emitted in the `done` event and shown in the UI footer/inspector.

Sessions are in memory. `save_json` / `load_json` export and import a versioned
`xyldara-ai-session` document containing only user/assistant messages; the CLI
exposes this as `/save` and `/load`. There is no database or persistent memory
in 0.2.0.

## Orchestration and tasks

`Planner` produces a `TaskPlan` with `source`, `goal`, and `steps` (`title`,
`description`, `tool`, `arguments`, `actionable`). `heuristic_plan()` gives a
short, honest checklist when model planning fails or the planner is disabled.
`TaskTracker` stores tasks, steps, and events in memory under an `RLock`:
states are `pending`, `running`, `paused`, `completed`, `failed`, `cancelled`.
Step states are `pending`, `running`, `done`, `skipped`, `failed`. Pause/resume
methods exist in the tracker but are not wired to UI controls or a resumable
execution loop in 0.2.0. Task records are shown in Diagnostics and `/tasks`.

## Providers and routing

`Provider` in `providers/base.py` defines streaming chat, health, model listing,
and availability. `chat()` collects a stream into a `ProviderReply` using a
`ToolCallAccumulator`.

**llama.cpp** (`providers/llama_cpp.py`)

- OpenAI-compatible `/v1/chat/completions` streaming, `/health`, and
  `/v1/models`; `stream: true`; SSE-style `data:` lines; tool call deltas
  reassembled by index.
- Optional `Authorization: Bearer <key>` read from the configured
  `api_key_env` (`XYLDARA_AI_LOCAL_API_KEY` by default); the key is not written
  to config files or status output.
- One retry for transient failures (unreachable/timeouts, HTTP 429, HTTP 5xx);
  HTTP 4xx (other than 429) is not retried.
- `LlamaServerManager` starts the pinned binary only when health fails, only on
  a loopback host, with
  `-m <model> --host <host> --port <port> -c <context> -t <threads> -np 1 --no-webui -a xyldara-local`,
  setting `LD_LIBRARY_PATH` to the runtime directory. Startup waits for health
  with a timeout and records the log at `<cache>/llama-server.log`. The managed
  process is stopped on shutdown/atexit. `--no-managed-server` disables this.
- No GPU-specific flags are set by the manager.

**Ollama** (`providers/ollama.py`)

- `/api/tags` health/model discovery and `/api/chat` NDJSON streaming with
  tool-call mapping and one retry on HTTP 429/5xx. `response_format` maps to
  Ollama `format: "json"` for planner calls. Unit-tested against a local stub;
  not exercised against a real Ollama daemon in this environment.

**Cloud** (`providers/cloud.py`)

- OpenAI-compatible `/models` and `/chat/completions` endpoints using Python
  `urllib`; streaming SSE deltas, tool-call delta reassembly by index,
  `response_format` pass-through, and `stream_options.include_usage` when the
  endpoint reports usage.
- The API key is read only from the environment variable named by
  `cloud.api_key_env` (default `XYLDARA_AI_CLOUD_API_KEY`). No key means the
  provider is unhealthy/unavailable with a clear reason; keys are never written
  to config or status and are redacted from errors.
- HTTP 429/5xx and transient transport errors are retried up to
  `cloud.max_retries` (default 2, bounded 0–5) with `Retry-After` support capped
  at 5 s; HTTP 400/401/403 are not retried. Errors are sanitized before they
  reach the engine or UI.
- `cloud.enabled` defaults to false. The base URL may not contain embedded
  credentials. Unit-tested against a local stub `ThreadingHTTPServer`; not
  live-tested against an external cloud provider.

**Discovery and router**

- `discovery.py` scans `models_dir` for `*.gguf`, derives quantizations such as
  `Q4_K_M`, and merges provider-reported models without duplicates.
- `ModelRouter` keeps local providers (`llama.cpp`, `ollama`) and cloud in
  separate lists (`LOCAL_PROVIDERS`, `CLOUD_PROVIDERS`). `local-only` never
  probes cloud. `auto` tries healthy local providers in order and falls back to
  an enabled, authorized cloud provider only when none is healthy.
  `cloud-preferred` tries cloud first, then local providers. Explicit provider
  selection is validated against the mode; for example `--provider cloud` in
  `local-only` is rejected. Every decision records a reason.
- No task-complexity, hardware, document-privacy, internet-reachability, or
  cost-budget scoring exists yet; routing uses mode, configuration, and health
  only. There is no automatic transmission to cloud in `local-only`.

## Tools and permissions

`Tool` holds a name, description, JSON-schema-like parameter definition,
permission scope, handler, and `requires_approval` / `destructive` flags.
`ToolRegistry` registers tools, emits function schemas for the model, validates
arguments (`required`, simple types, `enum`, `maxLength`,
`additionalProperties: false`), and returns structured `ToolExecution` results.
Handler exceptions become generic errors without stack traces.

`PermissionManager` records decisions in an in-memory bounded event list
(maximum 200 entries; keys only, not argument values). Rules:

1. A permission scope or tool name on the deny list is denied first.
2. Auto-allowed scopes (`time.read`, `system.read`, `compute`, `text.read`)
   run without approval when the tool is neither `requires_approval` nor
   `destructive`.
3. Everything else needs an approval callback. With no callback, it is denied.
   An exception from the callback counts as denial. The CLI provides an
   interactive prompt; the web server passes no approval callback, so only
   auto-allowed read-only tools work there.
4. Destructive tools always require an explicit approval callback even if their
   scope would otherwise be auto-allowed.

Bundled handlers live in `tools/builtin.py`:

- `get_current_time` uses `zoneinfo` (stdlib) and validates IANA zone names.
- `get_system_info` reads only platform, Python version, CPU count, and memory
  size; it reports the honest 0.2.0 capability map (`cloud` is reported as
    an opt-in, operator-enabled capability, not as always available).
- `calculate` parses a restricted expression with `ast` (numeric constants,
  `+ - * / // % **`, unary signs, and a fixed math function allow-list),
  limits length (120 chars), AST size (80 nodes), nesting depth (30), exponent
  size, and result magnitude, and rejects division by zero, NaN, infinity, and
  complex results.
- `count_text` bounds input to 50,000 characters and returns counts from regex
  and line splitting.

## Web interface and server

`web/server.py` is a stdlib `ThreadingHTTPServer` bridge. It serves an
allow-listed set of four static assets (`index.html`, `app.css`, `app.js`,
`favicon.svg`; `/` maps to `index.html`) with security headers. It rejects
non-JSON or oversized bodies, enforces the message limit, and holds a
non-blocking lock so only one reply streams at a time (a second chat request
gets HTTP 409). `/api/chat` maps engine events to SSE frames and calls
`cancel_current()` on client disconnect. `/api/status` exposes configuration,
capabilities, tool metadata, runtime paths, and cloud status (`enabled`,
`configured`, `key_configured`, `active`, `base_url`, `model`) without secret
values. The 0.2.0 static UI uses the XYLDARA OS palette (graphite, titanium,
and crimson) with the geometric X emblem in the sidebar and favicon.

`web/static/app.js` is a dependency-free client. It creates all DOM nodes with
`document.createElement` and `textContent` (no `innerHTML`, `eval`, or inline
handlers). Its small Markdown renderer handles paragraphs, lists, headings,
inline code, bold text, and fenced code as text nodes. The three views are
Chat, Models, and Diagnostics; there are no links to unimplemented features.
The live inspector (activity feed, active model, scope card) hides at widths
below 1160 px via CSS.

Origin handling: POST requests with an `Origin` header are accepted when the
origin is in the computed local allow-list (configured host, `127.0.0.1`,
`localhost`, plus `XYLDARA_AI_ALLOWED_ORIGINS`) or when `Origin`'s host equals the
request `Host` header (same-origin through a reverse proxy). This is CSRF-style
origin checking, not authentication.

## Configuration

`config.py` loads defaults, an optional JSON file (`--config` /
`XYLDARA_AI_CONFIG`), environment variables, then CLI overrides. It validates
providers, mode, ports, timeouts, context size, temperature, max tokens, tool
rounds, context budget, personality style, and cloud settings (enabled flag,
base URL without credentials, model, key env-var name, timeout, retry count).
`cloud-preferred` and `--provider cloud` fail validation when cloud is disabled.
Relative model paths resolve from the config file directory; a bare filename
resolves under `models_dir`. `AppConfig.public_dict()` exposes only non-secret
settings.

## Diagnostics and evidence

`xyai doctor` checks Python version, branding, config, cloud authorization,
runtime, local model, provider selection, model listing, live inference
(single-word prompt), and web static assets. Live tests start a managed local
server on a fresh port, assert it is a child process, run
streaming/follow-up/tool/planning/honesty checks, and write a JSON evidence file
with runtime version, model hash, per-test details, and timings.

## Constraints and known design limits

- Python global interpreter lock and one turn lock limit concurrency to one
  active conversation per process; there is no multi-user support.
- Task records, permission events, and sessions are in memory only.
- `web/server.py` caches static files in memory on first read, so asset updates
  require a server restart.
- Cloud keys are environment-only; there is no OS keychain, consent dialog, or
  in-UI switching of mode/provider/model. The UI displays route and mode but
  does not change them.
- The cloud provider is verified only with a local stub server; different real
  endpoints may vary in model listing, streaming usage, tool-call formats, and
  rate-limit behavior.
- No XYLDARA OS service/API boundary exists yet; the current product runs as a
  normal Linux user-space process.
- The small starter model is part of the verified configuration, not a general
  quality claim; see [TEST_EVIDENCE.md](TEST_EVIDENCE.md).
