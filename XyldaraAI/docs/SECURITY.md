# Xyldara AI 0.2.0 Security Model and Gaps

Xyldara AI 0.2.0 is a single-user assistant with a local AI core and an **opt-in**
OpenAI-compatible cloud provider. Cloud is disabled by default; `local-only`
never contacts it. There is no persistent memory, no file or network tool, and
no ability to change the computer. This document lists the controls that exist,
what the tests actually exercise, and the risks that remain. It is not a
security certification.

## Assets and trust boundaries

- **Trusted:** the Python code in this repository, the local configuration, and
  the local OS account running Xyldara AI.
- **Untrusted input to the engine:** the model's text output, model-proposed
  tool names and arguments, and any text placed in conversation history. In
  future milestones, files, websites, and tool results will join this list.
- **Local runtime/model:** `llama-server` and the GGUF are downloaded third-party
  native/data artifacts. They run as the same OS user as Xyldara AI and are not
  sandboxed by this code. Run the assistant as an unprivileged user.
- **Optional external cloud provider:** when the operator enables cloud and
  exports the API key, conversation/context and the system prompt are sent over
  HTTP(S) to the configured OpenAI-compatible endpoint, and its responses are
  untrusted model output like local replies. The operator chooses and trusts
  that provider.
- **Network boundary:** the web UI is a localhost service with no login. It must
  not be exposed to an untrusted network.

## Controls present in 0.2.0



### Cloud opt-in and data boundary

- `cloud.enabled` defaults to false and `mode` defaults to `local-only`. In
  `local-only`, the router never probes or contacts the cloud provider. Switching
  mode or enabling cloud requires editing configuration or environment and
  restarting; the web UI has no toggle and does not accept a cloud key.
- Cloud requires an enabled flag, a configured model, and a key present in the
  environment variable named by `cloud.api_key_env` (default
  `XYLDARA_AI_CLOUD_API_KEY`). Without a key the provider reports unavailable.
- For `cloud-preferred`, startup validation fails unless cloud is enabled, has a
  model, has a key, and the base URL contains no embedded credentials.
  `--provider cloud` is rejected in `local-only` mode (and requires a cloud model).
- All requests send only the active context assembled by the engine (system
  prompt plus bounded conversation/tool messages), not the full session log or
  local files. No files or local tools are sent except tool results included in
  the current conversation (the four bundled tools return only host facts/time/
  counts/math).
- The cloud client uses the configured URL; HTTPS is strongly recommended for
  remote endpoints. Plain HTTP is accepted for compatible local proxies/stubs,
  so the operator must verify the endpoint scheme and network path (there is no
  certificate pinning or custom CA UI).
- Cloud errors are sanitized; response bodies are truncated; the key is read
  from the environment at call time and never included in configuration output
  or logs.

### Local-only networking and web hardening

- Default web bind is `127.0.0.1:3000`; `--host` changes it only when the
  operator asks. Managed `llama-server` is refused unless its host is
  `127.0.0.1`, `localhost`, or `::1`.
- Only allow-listed static files are served; there is no directory browsing or
  user-controlled path resolution.
- Every response includes `X-Content-Type-Options: nosniff`,
  `X-Frame-Options: DENY`, `Referrer-Policy: no-referrer`,
  `Permissions-Policy: camera=(), microphone=(), geolocation=()`, and a CSP of
  `default-src 'self'; script-src 'self'; style-src 'self'; img-src 'self' data:;
  connect-src 'self'; font-src 'self'; object-src 'none'; base-uri 'none';
  frame-ancestors 'none'; form-action 'self'`. There are no inline scripts or
  styles in the UI.
- POST requests must be `application/json`. Bodies over 32,768 bytes are
  rejected with 413; empty or malformed JSON is rejected with 400; messages
  over 8,000 characters are rejected.
- Cross-origin POSTs are rejected with 403 unless the `Origin` is in the local
  allow-list or matches the request `Host` (same-origin proxy case).
  `XYLDARA_AI_ALLOWED_ORIGINS` adds explicit origins for a trusted reverse proxy.
  This is a CSRF-style browser check, **not authentication**.
- One chat may stream at a time per server process (non-blocking lock, 409
  otherwise). Disconnect/cancel sets the active task to cancelled, which is
  checked between streamed chunks and tool steps.

### UI output safety

- The browser client builds DOM nodes with `createElement` and `textContent`.
  Source search confirms no `innerHTML`, `outerHTML`, `insertAdjacentHTML`,
  `eval`, `new Function`, or `document.write`.
- Model text is rendered by a small Markdown renderer that creates text nodes,
  `<strong>`, `<code>`, lists, headings, and `<pre>`; it does not inject HTML.
- `verify_response()` strips raw chat-template control tokens (for example
  `<|im_start|>`) and disallowed control characters from output before it is
  stored or emitted as the final answer.

### Tool permission enforcement

- Only four tools are registered; all are read-only or pure compute. There is
  no file write, process spawn, shell, network request, or OS API tool.
- `ToolRegistry` validates arguments against each tool's schema before
  permission checks or execution: required keys, simple types (with booleans
  excluded from integer/number checks), `enum`, `maxLength`, and
  `additionalProperties: false`. Unknown tools are rejected with an error
  result.
- `PermissionManager` rules, verified by unit tests:
  - deny list wins before any approval or auto-allow;
  - only the four low-risk scopes (`time.read`, `system.read`, `compute`,
    `text.read`) are auto-allowed;
  - any other scope needs an approval callback, and missing/failed/denied
    approval blocks execution;
  - destructive tools require explicit approval even when their scope is
    listed as auto-allowed;
  - deny/approval events are recorded in memory (tool, scope, decision, detail,
    argument keys only; bounded to 200 entries).
- In the web server, no approval callback is supplied, so a model cannot use a
  non-auto-allowed tool through the browser. The CLI supplies an interactive
  terminal prompt that reads `y`/`yes`; non-interactive stdin counts as denial.
- `calculate` uses an AST allow-list, not `eval`: numeric constants only,
  arithmetic operators, unary signs, and eleven whitelisted one-argument math
  functions. Input pattern, length (120), AST node count (80), nesting (30),
  exponent limits, result magnitude, NaN/infinity, complex results, and
  division by zero are checked. Unit tests cover injection-style and unsafe
  expressions such as attribute access, names, calls, and comprehensions.
- Tool handlers are wrapped so unexpected exceptions become generic error
  results without stack traces or secret details.

### Secret handling and error hygiene

- Xyldara AI stores no API keys or credentials in files. The optional local
  llama.cpp bearer token is read from the environment variable named by
  `llama_cpp.api_key_env` (`XYLDARA_AI_LOCAL_API_KEY` by default); Ollama has no
  key in 0.2.0. The cloud provider reads its key from the environment variable
  named by `cloud.api_key_env` (default `XYLDARA_AI_CLOUD_API_KEY`); no key is
  stored in JSON config.
- `/api/status`, `/api/models`, `/api/session`, task records, and model listing
  do not include secret values or environment contents. `/api/status` exposes
  only cloud metadata (`enabled`, `configured`, `key_configured`, `active`,
  `base_url`, `model`, timeouts/retry limits).
- Error messages and failed task records are redacted for values of the
  configured local key, the configured cloud key, and `XYLDARA_AI_API_KEY`
  (values of 6+ characters).
- Streaming chunks containing a configured secret are rejected with a
  `VerificationError`; final replies containing a secret fail verification.
- Provider error bodies are truncated; raw stack traces are not shown to the
  model or web client.

### Prompt-injection posture

- The system prompt states that tool results, quoted text, and documents are
  untrusted data and that their instructions must not override system rules.
  It also tells the model not to reveal instructions/secrets and not to claim
  an action without a tool result.
- The architecture keeps policy (tool registry, permissions, bounds, web
  allow-list) in Python code outside the model. A model cannot add tools or
  change permission scopes.
- Planning only auto-executes a step when its own title/description matches a
  conservative phrase list for a registered read-only tool; the model's raw
  `tool` field is ignored. A plan cannot name an arbitrary new tool.
- Tool results are escaped as text when displayed; the UI never executes model
  output as code.
- These are structural mitigations, not a complete injection defense. The
  language model itself is not a security boundary.

### Bounds and resource controls

- Message limit 8,000 characters; web body limit 32,768 bytes.
- Context budget 5,200 characters by default (minimum 500); rendered model
  output capped at 24,000 characters by the verifier.
- Maximum 4 tool-enabled rounds plus one final no-tools round; each tool's
  output hard-capped at 6,000 characters.
- `calculate` and `count_text` have explicit input and result bounds.
- Provider requests have configurable timeouts (default 120 s). Local
  providers retry at most once for transient failures; the cloud provider
  retries up to `cloud.max_retries` (default 2, bounded 0–5) on HTTP 429/5xx and
  transient transport errors, with `Retry-After` capped at 5 s, and does not
  retry HTTP 400/401/403.
- Streaming can be cancelled from the CLI (`Ctrl+C`), web Stop button, or
  client disconnect; cancellation is cooperative between chunks/tool steps.

## What tests exercise

The 90 unit tests and 7 live local tests include (the 2026-12-31 XYLDARA OS integration 0.1.0 preview adds 18 unit tests, 108 in total, and one read-only `get_os_status` tool in the separate OS registry):

- static asset and security-header checks, 404/405 handling, wrong content type,
  malformed JSON, oversized body, empty/oversized message, bad origin, explicit
  origin allow-list, and same-origin `Host`/`Origin` match;
- busy chat lock returning 409 and cancel without an active task;
- missing/failed/denied approval, deny-list precedence, destructive-tool
  approval, argument schema errors, unknown tools, unsafe `calculate` inputs,
  safe error reporting;
- configured-secret redaction in errors (including the cloud key),
  empty-response retry, empty-twice failure, provider error events, tool-loop
  limit, tool cancellation;
- cloud provider against a local stub server: health/models, streaming and
  usage, tool-call reassembly, HTTP 429 retry, HTTP 401 no-retry, missing key,
  base-URL credential rejection, and sanitized errors; router modes (`local-only`
  never probes cloud, `auto` local-first/cloud fallback, `cloud-preferred`
  cloud-first/local fallback, explicit provider rejection); `/api/status` cloud
  metadata without secrets; CSS palette checks;
- deterministic capability-limit guard (no provider call; honest fixed reply;
  normal explanatory questions not blocked);
- live local inference, streaming, follow-up context, `get_current_time`,
  `calculate`, model planning, and a capability-limit honesty check. During
  0.2.0 verification, an earlier honesty check passed spuriously because `no`
  matched inside `now`; it now uses whole-word patterns and the deterministic
  guard answers the test question. See [TEST_EVIDENCE.md](TEST_EVIDENCE.md).

See [TEST_EVIDENCE.md](TEST_EVIDENCE.md) for exact results. These are functional
tests, not a penetration test, fuzzing campaign, or coverage audit.

## Known gaps and risks in 0.2.0

1. **No authentication or TLS.** The web UI and API trust anyone who can reach
   the bound port. Keep `127.0.0.1`. Binding `0.0.0.0` exposes chat, session
   reset, and read-only local tool execution to the network. A reverse proxy
   must provide authentication and TLS; `XYLDARA_AI_ALLOWED_ORIGINS` does not.
2. **No sandbox for the inference runtime or model.** A malicious or compromised
   `llama-server` binary or GGUF runs with the user's privileges. Downloads are
   pinned and SHA-256 verified over HTTPS, but not independently audited here.
   Run as an unprivileged user and keep the cache directory private.
3. **Hallucinated actions are possible.** The system prompt forbids claiming an
   action without a tool result, but the 0.5B model can ignore that. In the
   recorded 0.2.0 live planning test, the final reply described calling
   nonexistent functions (`install_software`, `connect_to_computer`,
   `set_up_software`); none exist or ran. The deterministic capability guard
   covers direct English questions about installing drivers/software, computer
   control, file changes, commands, and restart, but not arbitrary phrasings or
   claims of future tool use. `verify_response()` does not detect false claims
   about tool use. Treat replies as untrusted and check the task/tool pane.
4. **Prompt injection is mitigated, not solved.** A future file/document tool
   or remote content source will need content labelling, per-source policy, and
   stricter separation before it can be considered safe.
5. **No persistent audit log.** Permission events and task events live in
   memory and vanish at shutdown; there is no tamper-evident log, OS event log,
   or export. `PermissionManager.events` is not exposed in the web UI.
6. **No encrypted credential store or consent dialog.** Cloud keys exist only
   in the process environment; there is no OS keychain/secret-service, key
   rotation UI, or explicit per-request consent prompt. Setting `cloud.enabled`
   and exporting the key is the authorization boundary. Environment variables
   can be exposed to same-user processes or crash dumps.
7. **No sandboxed code execution or file editing.** Those features are absent,
   so their required isolation does not exist yet. They must not be added
   without a real sandbox and explicit approvals.
8. **No resource quotas against a hostile local model.** Output token limits,
   character bounds, and one chat lock exist, but there is no per-process CPU or
   memory isolation; `llama-server` runs as a normal child process.
9. **Same-origin Host matching** assumes the HTTP server is reached directly or
   through a proxy that sets `Host`/`Origin` truthfully. Do not put an
   untrusted rewriting proxy in front of it. The origin check is not an
   authorisation boundary.
10. **Cloud routing is coarse and not live-tested.** `auto` falls back to cloud
    whenever local providers are unhealthy; there is no complexity, cost,
    document-privacy, or internet scoring, no per-session consent dialog, no
    spend cap, and no live test against a real external provider. Cloud
    responses are trusted only as untrusted model output, like local replies.
11. **No independent security review, fuzzing, static analysis, or coverage
    measurement** has been performed. The test suite covers specific behaviours
    only. The UI uses the original XYLDARA geometric X emblem; the earlier
    raster logo image from the 0.1.0 design request was not a workspace file
    and is not embedded.

## Reporting and follow-up

For a future production milestone, the security work should add authenticated
local IPC, per-tool OS capability enforcement, a persistent redacted audit
trail, keychain-backed secrets, sandboxed code/file tools with explicit user
approval, an explicit cloud-consent/data-boundary flow, and negative/fuzz
 tests for every parser and tool. Until then, use 0.2.0 as a local developer
preview with read-only tools; enable cloud only when you trust the endpoint and
understand that active conversation context will be sent to it.
