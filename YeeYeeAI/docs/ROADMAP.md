# YeeYee AI Development Roadmap

This roadmap follows the product milestones in the master prompt. Status
statements describe the repository at version **0.1.0** (verified 2026-12-27).
Unbuilt features are listed as future work, not as promises or partial claims.

| Version | Milestone | Status in this repository |
| --- | --- | --- |
| **0.1.0** | Core AI engine and working local chat | **Implemented and verified for the local scope described below** (77 unit tests, 7/7 live tests). |
| 0.2.0 | Cloud AI and intelligent model routing | **Not started.** Local routing adapter boundary exists only. |
| 0.3.0 | Persistent memory and personalization | **Not started.** |
| 0.4.0 | Tool calling and task execution (beyond read-only) | **Partial foundations only** in 0.1.0: tool registry, permissions, planning, task tracking, cancellation, four read-only tools. No write/file/OS tools, pause/resume loop, or sandboxed execution. |
| 0.5.0 | YeeYee AutoPilot and Driver Scout | **Not started in YeeYee AI.** No hardware diagnosis, driver lookup, signatures, installation, or rollback. YeeYeeOS separately has a read-only PCI/hardware inventory foundation. |
| 0.6.0 | Voice assistant | **Not started.** |
| 0.7.0 | Coding and file intelligence | **Not started.** |
| 0.8.0 | Image generation and plugins | **Not started.** No simulated backend. |
| 0.9.0 | Complete YeeYeeOS integration | **Not started.** No YeeYeeOS service/API boundary exists yet. |
| 1.0.0 | Production-ready YeeYee AI | **Not started.** |

## 0.1.0 — Delivered scope

**Core engine**

- Streaming conversation orchestrator with one turn path for CLI, web, and tests.
- Deterministic intent hints, planning decision, and follow-up conversation
  context with a bounded character budget.
- Extractive compression for older turns; no second summarization model.
- Advisory multi-step planning with compact JSON-mode model output, validation,
  conservative tool mapping, and deterministic heuristic fallback.
- Native function-calling loop with bounded rounds, schema validation, argument
  error feedback, final no-tools answer, and cancellation checks.
- Response cleaning and verification with a single empty-reply retry.
- In-memory task tracker with step/event records, cancellation, and error states.
- Session JSON export/import and CLI slash commands.

**Working local AI**

- `llama.cpp` provider against the local HTTP API with streaming, tool-call
  delta reassembly, health checks, model listing, optional bearer token, and one
  transient-failure retry.
- Managed loopback-only `llama-server` startup and shutdown.
- Ollama provider adapter with stub-server unit tests (not live-tested here).
- GGUF discovery and health-aware local router (`llama.cpp` → `ollama`).
- Pinned setup script for llama.cpp build `b13729` and
  `qwen2.5-0.5b-instruct-q4_k_m.gguf`, both SHA-256 verified.

**Tools, permissions, interfaces**

- Four read-only/compute tools: `get_current_time`, `get_system_info`,
  `calculate`, `count_text`.
- PermissionManager with auto-allowed read/compute scopes, approval callback,
  deny-list precedence, destructive override, and bounded in-memory events.
- CLI (`chat`, `ask`, `doctor`, `models`, `web`, `version`) and local HTTP/SSE
  web server with self-contained Chat/Models/Diagnostics UI.
- Security headers, origin checks, request/message limits, single chat lock,
  safe DOM rendering, secret redaction, and brand identity.

**Verification**

- 77 unit tests, 7 live local tests against the pinned model, 9/9 doctor checks,
  and real-browser review of the three web views and a live tool turn. Details
  and limitations are in [TEST_EVIDENCE.md](TEST_EVIDENCE.md).

**Deliberately not in 0.1.0**

Cloud AI, real hybrid routing, persistent memory, voice, file/document
understanding, image generation, coding assistant, sandboxed code execution,
AutoPilot/Driver Scout, OS control, in-UI model switching, Qt 6/QML desktop
shell, and Rust core. See [IMPLEMENTATION_CHECKLIST.md](IMPLEMENTATION_CHECKLIST.md).

## 0.2.0 — Cloud AI and intelligent model routing (next)

Planned work, in dependency order:

1. **Cloud provider adapters** (for example OpenAI-compatible and Anthropic
   APIs) behind the existing `Provider` interface, with streaming, tool calls,
   timeouts, rate-limit handling, and classified errors.
2. **Secret storage**: OS keychain/keyring integration first, redacted views,
   no keys in project config or logs. No hand-rolled cryptography.
3. **Routing policy**: consider task complexity, hardware capability, model
   availability, privacy classification, internet reachability, user
   preference, and cost/usage budgets. Keep `local-only`, `auto`, and
   `cloud-preferred` semantics explicit.
4. **Consent boundary**: show what data would leave the machine and require
   authorization before any cloud transmission; default private/local.
5. **Usage and connection monitoring**: token/cost accounting, rate-limit
   backoff, provider health/fallback, and a visible connection state.
6. **UI/model selection**: per-provider model selection in Models/Settings and
   a real status view for the active route. Do not add placeholder cloud
   switches before a provider exists.

The current Python core and web UI can grow into this milestone, or a Rust core
and Qt 6/QML shell can be introduced first if the native desktop requirement is
prioritised. That stack decision is not yet made in code or docs; until then,
0.1.0 remains the tested implementation.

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
  actual tool records (a known 0.1.0 gap).
- OS integration only through documented, permission-controlled APIs.

## 0.5.0 — YeeYee AutoPilot and Driver Scout

- Consume YeeYeeOS hardware inventory (the OS already has a read-only legacy PCI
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

## 0.9.0 — Complete YeeYeeOS integration

- Native YeeYeeOS service/API clients for system services, app launcher, file
  manager, notifications, software manager, security center, hardware manager,
  Driver Scout, `.yee` applications, and compatibility layers.
- Capability detection instead of assuming features exist.
- Authenticated local IPC and OS-enforced permissions.

## 1.0.0 — Production-ready YeeYee AI

- Stable APIs, hardened permissions and secret storage, broad automated and
  real-hardware testing, performance work, accessibility, installer/update
  path, documentation, and release engineering. No production claim is made
  before those pass.
