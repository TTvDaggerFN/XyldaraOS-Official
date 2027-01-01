# Xyldara AI OS integration 0.1

Xyldara AI is the local AI assistant project of XYLDARA OS (0.8.0 roadmap
item). Version 0.1.0 of the **OS integration** brings the existing Xyldara AI
0.2.0 backend into the live image:

- the Xyldara AI 0.2.0 backend (Python 3 standard library only) installed at
  `/usr/share/xyldara/ai`,
- a read-only OS bridge (`os_integration.py`): OS release, kernel, hostname,
  CPU, memory, root disk, uptime, session, and a summary of the
  `xyldara-hwd` report,
- a fifth read-only tool, `get_os_status`, in the OS registry (the four core
  Xyldara AI tools stay unchanged),
- deterministic offline answers for OS facts, time, arithmetic, text counts,
  capability limits, capabilities, identity, and greetings,
- local-only routing (never cloud) and an honest no-model fallback for
  free-form questions,
- `xyldara-ai` (Qt 6/QML window and CLI): read-only OS facts, quick prompts,
  an input field, **Ask**, and a green/red status footer.

No language model is bundled in the ISO. Free-form questions use a local
model only when `llama-server` and a GGUF model are installed; otherwise the
assistant says that no local model is installed. The integration does not
write files, run commands, change settings, or use the network. It has no
voice, memory, file analysis, image generation, or OS control.

## Sources

| Path | Purpose |
| --- | --- |
| `XyldaraAI/xyldara_ai/os_integration.py` | OS facts collector, `get_os_status` tool, offline answers, local-model fallback |
| `XyldaraAI/xyldara_ai/cli.py` | `xyai os status` and `xyai os ask` commands |
| `XyldaraAI/tests/test_os_integration.py` | 18 unit tests for the OS integration (108 total with the 0.2.0 tests) |
| `linux/ai/CMakeLists.txt` | Qt 6 Gui/Qml/Quick build, binary `xyldara-ai` |
| `linux/ai/src/main.cpp` | CLI pass-through to the backend, QML backend, marker output |
| `linux/ai/qml/main.qml` | Xyldara AI window (OS facts, assistant, quick prompts, input) |
| `linux/ai/qml/AiButton.qml` | Window button component |
| `linux/ai/qml/XyldaraEmblem.qml` | XYLDARA OS emblem |
| `linux/archiso/profile/airootfs/usr/share/applications/xyldara-ai.desktop` | Desktop entry |

## How it works

### Read-only OS facts

`collect_os_status()` in `os_integration.py` reads:

- `/etc/os-release` (fallback `/usr/lib/os-release`): `NAME`, `PRETTY_NAME`,
  `VERSION_ID`, `ID`, `ID_LIKE`;
- `/proc/sys/kernel/osrelease`, `/proc/sys/kernel/hostname`, `/proc/cpuinfo`,
  `/proc/meminfo`, `/proc/uptime`;
- `os.statvfs("/")` for root disk total and free GiB;
- session: `WAYLAND_DISPLAY` gives `wayland`, else `XDG_SESSION_TYPE` (for
  example `tty` in the live serial console or `wayland` in the desktop
  session), else `DISPLAY` gives `x11`, else `console`;
- `/run/xyldara/hardware.json` (the `xyldara-hwd` report): machine
  vendor/product, GPU names and drivers, network interfaces, audio cards.

It never opens user files, never executes commands, never writes, and never
uses the network. Missing files give safe empty or `null` values, so the
module also runs outside XYLDARA OS.

### Tools and permissions

The core Xyldara AI 0.2.0 registry keeps its four tools. The OS registry
(`make_os_registry()`) adds one read-only tool:

| Tool | Permission | What it does |
| --- | --- | --- |
| `get_os_status` | `system.read` (auto-allowed, not destructive) | Returns the read-only OS facts above |

The OS registry therefore has five tools: `calculate`, `count_text`,
`get_current_time`, `get_os_status`, and `get_system_info`. `xyai os status`
lists them. No tool can write files, run commands, use the network, or change
the system.

### Offline answer path (`xyai os ask`)

The assistant tries these steps in order:

1. **Capability-limit guard** (from Xyldara AI 0.2.0): questions about
   installing drivers or software, controlling the computer, changing or
   deleting files, running commands, or restarting get the fixed honest `No.`
   reply without calling a model.
2. **Text count**: `Count words|characters|lines|sentences in: <text>` uses
   `count_text`.
3. **Deterministic intent classifier** (`reasoning/nlu.py`):
   - time → `get_current_time` →
     `Current time: <local> <zone> (UTC: <utc>, <weekday>).`
   - math → `calculate` → `<expression> = <result>`
   - system info → `get_os_status` → eight lines: `System:`, `Kernel:`,
     `Computer:`, `CPU:`, `Memory:`, `Storage:`, `Session:`,
     `Hardware report:`
   - capabilities → fixed text: offline read-only tools only, no file
     changes, commands, installs, computer control, or cloud
   - identity → Xyldara AI 0.2.0 identity and tagline
   - greeting → short greeting
4. **Free-form questions**: the integration tries local providers only
   (`mode=local-only`, `provider=auto`). If a local model is ready, the normal
   Xyldara AI engine runs with the OS registry and returns the model reply
   (`route=model`). Otherwise it returns an honest fallback (`route=fallback`):
   "No local language model is installed, so free-form answers are off.
   Offline, I can answer questions about this computer (try "System info"),
   the time, arithmetic, and text counts."

Each JSON result has `ok`, `route` (`offline`, `model`, or `fallback`),
`kind` (`capability_guard`, `text_count`, `time`, `math`, `system_info`,
`capabilities`, `identity`, `greeting`, or `freeform`), `tool`, `text`,
`provider`, `model`, and `duration_ms`. The integration loads its config with
`mode=local-only` and `provider=auto`, so cloud is never probed or contacted.

### Local model (optional, not bundled)

To enable free-form answers, install `llama-server` and a GGUF model under
`/var/lib/xyldara/ai/llama.cpp/llama-server` and `/var/lib/xyldara/ai/models/`,
or set `XYLDARA_AI_CACHE_DIR`, `XYLDARA_AI_RUNTIME`, and `XYLDARA_AI_MODEL`.
See `XyldaraAI/README.md` and `XyldaraAI/scripts/setup-local-ai.sh`. The QEMU
test does not install a model; the model path is covered by
`tests/test_os_integration.py` with a stub provider.

## Command line

```
xyldara-ai                                   open the Xyldara AI window
xyldara-ai version
xyldara-ai info [--json]                     read-only OS facts and assistant status
xyldara-ai status [--json]                   same as info
xyldara-ai ask [--json] <question>           offline answer, or local model when installed
```

The binary forwards `info`, `status`, and `ask` to the Python backend
(`/usr/bin/python3 /usr/share/xyldara/ai/xyai os ...`). Backend equivalents:
`xyai os status [--json]` and `xyai os ask [--json] <question>`.

Exit codes: 0 success, 2 usage error, 3 operation failed (backend missing or
backend error).

Environment variables:

| Variable | Default | Purpose |
| --- | --- | --- |
| `XYLDARA_AI_BACKEND` | `/usr/share/xyldara/ai/xyai` | Backend launcher |
| `XYLDARA_AI_PYTHON` | `/usr/bin/python3` | Python interpreter |
| `XYLDARA_AI_QML` | `/usr/share/xyldara/ai` | QML directory |
| `XYLDARA_AI_CACHE_DIR` | `/var/lib/xyldara/ai` (set by the binary when unset) | Model/runtime cache root |

`xyldara-ai info` prints:

```
XYLDARA_AI_STATUS version=0.1.0 assistant=0.2.0 provider=offline model=none model_installed=0 runtime_installed=0 tools=5
XYLDARA_AI_OS name="XYLDARA OS" version=0.7.0 pretty="XYLDARA OS 0.7.0 Developer Preview" id=xyldara kernel=<kernel> arch=x86_64
XYLDARA_AI_HOST hostname=xyldara-live user=root session=tty cpu_model="<CPU>" cpu_count=2 memory_total_mib=<N> memory_available_mib=<N> disk_total_gib=<N> disk_free_gib=<N> uptime_seconds=<N> hardware_report=yes
```

The live ISO serial root console reports `session=tty` (from
`XDG_SESSION_TYPE`); login shells started with `runuser -l` have no session
variables and report `session=console`.

`xyldara-ai ask "<question>"` prints the route marker and the answer text:

```
XYLDARA_AI_ANSWER route=offline kind=math tool=calculate
17 * 23 = 391
```

With `--json`, `ask` prints one JSON object (the same fields as above).
`xyai os status` and `xyai os ask` print the same text or JSON.

## Xyldara AI window

`xyldara-ai` with no arguments opens a Qt Quick window (1000×560) on labwc:

- Header: emblem, "Xyldara AI", pill `0.1.0 OS Integration Preview`, and
  "Local only · no cloud".
- **This computer** panel (left): SYSTEM, KERNEL, COMPUTER, CPU, MEMORY,
  STORAGE, ASSISTANT, and HARDWARE REPORT rows read from the OS facts.
- **Assistant** panel (right): provider pill (`Offline · no local model` or
  `Local model · <file>`), a conversation list (welcome message, user and
  assistant bubbles), four quick prompts (**System info**, **What time is
  it?**, **17 * 23**, **What can you do?**), an input field, and **Ask**.
- Footer: green status text after answers, red on errors; right side shows
  `Local only · 5 read-only tools`.

Window-local coordinates (content origin on the 1280×800 desktop is screen
(140, 108)):

| Element | Window position | Screen |
| --- | --- | --- |
| Quick prompt 1 (System info) | (442.5, 394) | (583, 502) |
| Quick prompt 2 (What time is it?) | (595.5, 394) | (736, 502) |
| Quick prompt 3 (17 * 23) | (748.5, 394) | (889, 502) |
| Quick prompt 4 (What can you do?) | (901.5, 394) | (1042, 502) |
| Input field | 372..872, 422..454 | 512..1012, 530..562 |
| Ask button | 884..972, 422..454 | 1024..1112, 530..562 |

The window prints these marker lines to standard output: `XYLDARA_AI_READY
version=0.1.0 assistant=0.2.0 provider=offline model=none tools=5
os="XYLDARA OS 0.7.0" kernel=<kernel> user=<user> session=<session>`,
`XYLDARA_AI_REPLY <compact JSON>` for each answer, and `XYLDARA_AI_ERROR` on a
backend failure. The QEMU test reads these lines to check each action.

The backend call is synchronous: the window waits for the answer while it
runs. The window keeps the conversation in memory only and has no Stop
button, no history, no model selector, and no cloud controls.

## Build integration

- `linux/scripts/build-iso.sh` builds `linux/ai` with `build_component` and
  installs the binary in `/usr/local/bin`, the QML files in
  `/usr/share/xyldara/ai/`, and the desktop entry
  `xyldara-ai.desktop`; it adds the `yee-ai` compatibility alias, copies the
  XyldaraAI backend (`xyldara_ai/`, `xyai`, `LICENSE`, `THIRD_PARTY.md`,
  `VERSION`) to `/usr/share/xyldara/ai/`, and adds `python` to the live image.
  The build verification list checks the binary, desktop entry, QML files,
  backend launcher, `os_integration.py`, and `/usr/bin/python3`.
- `linux/scripts/build-defender-db.sh` adds four AI files to the signed
  Defender integrity baseline (`xyldara-ai`, `/usr/share/xyldara/ai/xyai`,
  `os_integration.py`, `main.qml`), which now covers 28 files (including
  the performance and security binaries and their `main.qml` files).

## Tests

The Xyldara AI unit tests in `XyldaraAI/tests/` now number 108: the 90 core
tests (`test_core.py`, `test_engine.py`, `test_providers.py`,
`test_tools.py`, `test_web.py`) plus 18 in `test_os_integration.py`; see
`XyldaraAI/docs/TEST_EVIDENCE.md`. `make test` runs all 108.

The QEMU/OVMF test `tests/test-iso-boot.py` has two Xyldara AI checks; both
passed in the 90/90 run (`1332.66 s`, ISO SHA-256
`3f9b7e67ad55968521750ba1448601d5bc7f206c6abea7ed107e72f9fc21d76d`):

1. **AI CLI check** (run from the serial root shell):
   Xyldara AI OS integration CLI: Xyldara AI 0.2.0 backend installed (Python 3
   standard library); status reports XYLDARA OS 0.7.0, kernel, 2 CPUs,
   memory/disk, root console session, xyldara-hwd report present, local-only
   offline provider, 5 read-only tools; offline answers: math '17 * 23 = 391'
   (calculate), system facts (get_os_status), UTC time (get_current_time),
   text count (count_text), capability guard and no-model fallback; xyldara
   user math '6 * 7 = 42' and system info; usage errors exit 2

2. **AI window check** (root labwc desktop, Qt Quick):
   Xyldara AI window (frame (139, 82, 1140, 667), Qt Quick): ready (offline, 5
   tools, XYLDARA OS 0.7.0 facts, green status 1150); System info (screen
   583,502) answered with OS and hardware facts (green 894, diff 12.3%); 17 *
   23 (889,502) answered '17 * 23 = 391' (green 689, diff 10.1%); typed 'tell
   me a joke about cats' + Ask (1068,546) gave the honest no-local-model
   answer (green 641, diff 8.9%); Alt+F4 closed the window and returned to the
   desktop (diff 0.0%)

Screenshots from that run:

- `docs/screenshots/xyldara-ai-0.7.0.png`: initial window (read-only
  **This computer** facts, welcome bubble, four quick prompts, input field,
  **Ask**, green `Ready. Offline OS assistant. No local model installed.`).
- `docs/screenshots/xyldara-ai-system-0.7.0.png`: **System info** reply
  (System, Kernel, Computer, CPU, Memory, Storage, Session, Hardware report
  lines; green `Offline answer · system_info (get_os_status)`).
- `docs/screenshots/xyldara-ai-calc-0.7.0.png`: **17 * 23** reply
  (`17 * 23 = 391`; green `Offline answer · math (calculate)`).
- `docs/screenshots/xyldara-ai-offline-0.7.0.png`: typed `tell me a joke
  about cats` plus **Ask** (honest no-local-model reply; green
  `Offline answer · no local model`).
- `docs/screenshots/xyldara-ai-desktop-back-0.7.0.png`: desktop after
  Alt+F4 closed the window.

The run does not install a language model; the `route=model` path is
covered only by the unit test with a stub provider.

## Limits (0.1)

- No language model is bundled. Free-form answers need a local GGUF model
  and `llama-server` installed; until then, only the deterministic offline
  answers work and free-form input gets the honest no-model reply.
- The offline answers cover OS facts, time, arithmetic, text counts,
  capability questions, capabilities, identity, and greetings only. They do
  not answer general knowledge or open questions.
- OS access is read-only: no user files, no app launching, no commands, no
  settings changes, no notifications, and no Xyldara Store/Defender
  integration. The hardware summary is a small subset of
  `/run/xyldara/hardware.json`.
- The integration always runs `local-only` and never uses the Xyldara AI
  cloud provider options; cloud, voice, memory, file analysis, image
  generation, and a persistent conversation history are not part of 0.1.
- A real local model run inside the live ISO was not tested in QEMU (the
  ISO has no model); local-model wiring is tested with a stub provider in the
  unit tests, and the core's live local inference evidence is in
  `XyldaraAI/docs/TEST_EVIDENCE.md`.
- The window blocks while the backend runs, keeps messages in memory only,
  has no scrollbar styling, and has no Start launcher row or keybind (start
  it from a shell or the desktop entry). Start it from the root session for
  the tested path; it also runs as `xyldara`.
