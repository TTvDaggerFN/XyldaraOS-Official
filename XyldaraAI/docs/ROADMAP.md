# Xyldara AI Development Roadmap

This roadmap follows the product milestones in the master prompt. Status
statements describe the repository at version **0.2.0** (verified 2026-12-27).
Unbuilt features are listed as future work, not as promises or partial claims.

| Version | Milestone | Status in this repository |
| --- | --- | --- |
| 0.1.0 | Core AI engine and working local chat | **Delivered** (local core, read-only tools, local web UI; historical baseline). |
| **0.2.0** | Cloud AI and intelligent model routing | **Partially implemented and verified with unit/stub tests:** opt-in   OpenAI-compatible cloud provider, `local-only` / `auto` / `cloud-preferred` routing with health checks and local fallback, environment-only key, rate-limit retry, diagnostics, and a graphite/titanium/crimson UI. No live external cloud test, OS keychain, consent dialog, in-UI switching, or complexity/cost scoring yet. |
| 0.3.0 | Persistent memory and personalization | **Not started.** |
| 0.4.0 | Tool calling and task execution (beyond read-only) | **Partial foundations only:** tool registry, permissions, planning, task tracking, cancellation, four read-only tools. No write/file/OS tools, pause/resume loop, or sandboxed execution. |
| 0.5.0 | Xyldara AutoPilot and Driver Scout | **Not started in Xyldara AI.** No hardware diagnosis, driver lookup, signatures, installation, or rollback. XYLDARA OS separately has a read-only PCI/hardware inventory foundation. |
| 0.6.0 | Voice assistant | **Not started.** |
| 0.7.0 | Coding and file intelligence | **Not started.** |
| 0.8.0 | Image generation and plugins | **Not started.** No simulated backend. |
| 0.9.0 | Complete XYLDARA OS integration | **Partial (2026-12-31):** OS integration 0.1.0 preview in XYLDARA OS: `xyai os status` / `xyai os ask` read-only OS facts, a `get_os_status` tool, deterministic offline answers, local-only routing, and the Qt/QML `xyldara-ai` window/CLI. No OS service API, app launching, files, or system control yet. |
| 1.0.0 | Production-ready Xyldara AI | **Not started.** |

## 0.1.0 — Delivered scope (historical)

- Streaming conversation orchestrator with one turn path for CLI, web, and tests.
- Deterministic intent hints, planning decision, bounded conversation context,
  extractive older-turn compression, and session JSON export/import.
- Advisory multi-step planning with JSON-mode model output, validation,
  conservative tool mapping, and heuristic fallback.
- Native function-calling loop with bounded rounds, schema validation, argument
  error feedback, final no-tools answer, and cancellation checks.
- Response cleaning/verification with one empty-reply retry.
- In-memory task tracker, `llama.cpp` provider with managed loopback server,
  stub-tested Ollama adapter, GGUF discovery, and health-aware local router.
- Four read-only/compute tools, permission manager, CLI, and local HTTP/SSE web
  server with security headers and origin checks.
- The 0.1.0 baseline was verified with 77 unit tests, 7 live local tests, 9/9
  doctor checks, and browser review. Those numbers are historical; see
  [TEST_EVIDENCE.md](TEST_EVIDENCE.md) for the current 0.2.0 evidence.

## 0.2.0 — Cloud AI and model routing (current, partial)

**Implemented in 0.2.0**

- **OpenAI-compatible cloud provider** (`xyldara_ai/providers/cloud.py`):
  configurable `/models` and `/chat/completions` endpoints, streaming SSE,
  token usage when the endpoint returns it (`stream_options.include_usage`),
  tool-call delta reassembly, `response_format` pass-through, classified
  errors, bounded retries on HTTP 429/5xx with `Retry-After` support, and no
  retries on HTTP 400/401. Covered by stub-server unit tests.
- **Explicit cloud authorization**: cloud is off by default (`cloud.enabled =
  false`, mode `local-only`). Using it requires enabling cloud, setting a model,
  and supplying a key through the environment variable named by
  `cloud.api_key_env` (default `XYLDARA_AI_CLOUD_API_KEY`). Keys are never written
  to config or status; cloud keys are redacted from errors and streamed output.
- **Mode-aware router**:
  - `local-only` never probes or contacts cloud;
  - `auto` prefers local providers and uses an enabled cloud provider only when
    no local provider is healthy;
  - `cloud-preferred` tries an enabled cloud provider first, then falls back to
    local providers.
  - Explicit provider selection, health checks, per-attempt routing reasons, and
    fallback across `llama.cpp`, Ollama, and cloud.
- **Diagnostics and UI**: `/api/status` reports cloud enabled/configured/active
  state without secrets; `xyai doctor` checks cloud authorization; the web UI
  shows the active route, mode, local/cloud badge, privacy posture, and cloud
  status. The interface uses the XYLDARA OS graphite, titanium, and crimson
  palette with the geometric X emblem (refreshed 2026-12-31).
- **Verification**: 90 unit tests (including the cloud stub, routing, and
  capability-guard tests), 7/7 live local tests on the pinned model (local-only
  default unchanged), `xyai doctor` 10/10, and real-browser review. No live
  external cloud provider was tested because no cloud API key or endpoint was
  available in this environment.

**Not yet in 0.2.0 (named gaps)**

1. Additional native cloud adapters (for example Anthropic) beyond the
   OpenAI-compatible protocol.
2. OS keychain/secret-service storage; keys currently come only from the
   operator's environment.
3. A consent dialog and UI control for routing mode/cloud authorization; the
   mode is set by config/env and shown read-only in the UI.
4. Task-complexity, hardware, per-document privacy classification, internet
   reachability, and cost-budget scoring. Routing uses mode, explicit
   configuration, and provider health today.
5. In-UI model selection and a persistent token/cost ledger.
6. A live cloud integration test with a real endpoint; stub tests prove the
   protocol handling only.
7. The UI uses the original XYLDARA geometric X emblem; the earlier raster logo
   from the 0.1.0 design brief was not available as a workspace file and is not
   embedded.

## 0.3.0 — Persistent memory and personalization

- SQLite structured store for approved preferences, project memory, and
  conversation history; optional local vector index for semantic retrieval.
- Explicit consent and classification before retention; sensitive data is not
  retained automatically.
- Memory browser/editor/search/delete/import/export UI and APIs.
- Session persistence and migrations with tests for retention, deletion, and
  prompt-injection boundaries.

## 0.4.0 — Tool calling and task execution

- Expand the permission model to real capability scopes and per-tool policy.
- Controlled file tools and an isolated code-execution sandbox with explicit
  approval, resource limits, and audit records.
- Durable tasks with pause, resume, review, cancel, retry/recovery, and result
  verification.
- Stronger output verification, including checking claimed tool actions against
  actual tool records (a known gap).
- OS integration only through documented, permission-controlled APIs.

## 0.5.0 — Xyldara AutoPilot and Driver Scout

- Consume XYLDARA OS hardware inventory (the OS already has a read-only legacy PCI
  inventory and `hw` command as a foundation) to explain detected hardware.
- Add trusted Driver Scout catalogs, compatibility checks, signature
  verification, installation through a privileged system service, post-install
  verification, failed-install diagnosis, rollback, and offline/USB recovery.
- Never install arbitrary drivers from untrusted sources; AI recommendations
  cannot bypass compatibility or signature checks.

## 0.6.0 — Voice assistant

- Speech recognition, text-to-speech, push-to-talk, optional wake word, voice
  selection, conversation mode, interruption, adjustable speed, and offline
  operation where a real local engine is available.

## 0.7.0 — Coding and file intelligence

- Code generation/debugging/explanation/tests/architecture/docs with
  language-aware tooling and isolated execution environments.
- Local document ingestion and retrieval for PDF, TXT, DOCX, CSV, JSON, XML,
  Markdown, images, and source code, with private processing by default.
- Summarization, extraction, comparison, Q&A, semantic search, and explicit
  cloud-authorization rules for documents.

## 0.8.0 — Image generation and plugins

- Pluggable local/cloud image backends with prompt handling, aspect ratios,
  resolution selection, history, export, and progress reporting. If no backend
  is available, report that clearly and do not simulate generation.
- A plugin boundary with permissions, manifests, and isolation.

## 0.9.0 — Complete XYLDARA OS integration

**0.1.0 preview delivered in the XYLDARA OS repository (2026-12-31):**
`xyldara_ai/os_integration.py` reads /proc, /proc/sys, os-release, statvfs, and
/run/xyldara/hardware.json (read-only), registers the read-only `get_os_status`
tool in the OS registry (the core registry stays at four tools), and answers
OS facts, time, arithmetic, text counts, capability limits, capabilities,
identity, and greetings offline. Free-form questions use a local model only
when one is installed; otherwise the answer says that no local model is
installed. The OS commands force `local-only` mode and never use cloud. The
XYLDARA OS image installs the backend at `/usr/share/xyldara/ai` with the
`xyldara-ai` Qt 6/QML window and CLI (see `../docs/AI.md`). No OS service/API
clients, app launching, file access, or system control exist yet.

- Native XYLDARA OS service/API clients for system services, app launcher, file
  manager, notifications, software manager, security center, hardware manager,
  Driver Scout, `.xyldara` applications, and compatibility layers.
- Capability detection instead of assuming features exist.
- Authenticated local IPC and OS-enforced permissions.

## 1.0.0 — Production-ready Xyldara AI

- Stable APIs, hardened permissions and secret storage, broad automated and
  real-hardware testing, performance work, accessibility, installer/update
  path, documentation, and release engineering. No production claim is made
  before those pass.
