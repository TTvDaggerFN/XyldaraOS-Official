# XYLDARA OS release notes

## 1.0.3

Release date: 2027-01-02
Developer: YeeYeeDevelopment
Base: Arch Linux, systemd, UEFI systemd-boot
Tagline: **Beyond the Expected.**

- Version labels changed from 1.0.2 to 1.0.3: `VERSION` is `1.0.3`,
  `/etc/os-release` has `VERSION_ID=1.0.3`,
  `VERSION="1.0.3 (Stable Release)"`, and `PRETTY_NAME="XYLDARA OS 1.0.3"`.
- ISO name: `xyldaraos-1.0.3-x86_64.iso`.
- Xyldara Installer 0.1: the install runs in a worker thread, so the window
  does not freeze during wipe, format, copy, or initramfs work. Step status
  updates live, and a failed step is marked FAIL.
- Xyldara Updater 0.1: check and install run in a worker thread with live step
  status. The window does not close while an update runs. When the window runs
  as a normal user, it asks for the administrator password and runs the
  privileged update through `sudo` (the user is in `wheel`).
- Published through the signed update repository (`updates` branch):
  installed 1.0.2 systems can update to 1.0.3 with Xyldara Updater.
- No QEMU or real-hardware test run for this build yet.

## 1.0.2

Release date: 2027-01-02
Developer: YeeYeeDevelopment
Base: Arch Linux, systemd, UEFI systemd-boot
Tagline: **Beyond the Expected.**

- Version labels changed from 1.0.0 to 1.0.2: `VERSION` is `1.0.2`,
  `/etc/os-release` has `VERSION_ID=1.0.2`, `VERSION="1.0.2 (Stable Release)"`,
  and `PRETTY_NAME="XYLDARA OS 1.0.2"`.
- ISO name: `xyldaraos-1.0.2-x86_64.iso`.
- Boot entries `XYLDARA OS 1.0.2 (UEFI)` and `XYLDARA OS 1.0.2 (installed)`,
  boot splash, `/etc/issue`, `/etc/motd`, welcome banner, desktop watermark,
  top bar `Stable Release 1.0.2`, Settings, login, Store, Browser, Files,
  Installer, and hardware report show 1.0.2.
- Start launcher: new **Quick apps** strip with **Installer**, **Browser**,
  **Terminal**, and **Updater** tiles. The Settings and Files rows and the
  search box keep their positions.
- Terminal: `foot` 1.29 is installed in the live image; Super+T opens it
  (Super+I Installer, Super+B Browser, Super+U Updater).
- Xyldara Updater 0.1 preview: signed whole-OS updates from the GitHub
  `updates` branch (`index.json` + Ed25519 `index.json.sig`).
- No QEMU or real-hardware test run for this build yet.

## 1.0.0 Stable Release — Initial Public Release

Release date: 2027-01-01 (ISO built 2027-01-01; QEMU tests finished 2027-01-02)
Developer: YeeYeeDevelopment
Base: Arch Linux (Linux 7.3, systemd, UEFI systemd-boot)
Tagline: **Beyond the Expected.**

This is the first stable XYLDARA OS release. It keeps all functionality from
the 0.7.0 developer preview line: labwc window management, the layer-shell
QML desktop shell, Start launcher, Xyldara Control, Xyldara Files, Xyldara
Runtime (XYR), Xyldara Store, Xyldara Browser, Xyldara Defender, Xyldara AI
OS integration, Xyldara Performance, Xyldara Security, Xyldara Recovery,
Xyldara Installer, and the QEMU hardware profile matrix.

### Stable release changes

- Version 1.0.0: `VERSION` is `1.0.0`; `/etc/os-release` has `VERSION_ID=1.0.0`,
  `VERSION="1.0.0 (Stable Release)"`, `VERSION_CODENAME=Stable`, and
  `PRETTY_NAME="XYLDARA OS 1.0.0"`.
- ISO name: `xyldaraos-1.0.0-x86_64.iso` (no `-dev` suffix).
- Removed Developer Preview labels from the OS: systemd-boot entry
  `XYLDARA OS 1.0.0 (UEFI)`, console splash `Stable Release 1.0.0`,
  welcome banner `XYLDARA OS 1.0.0 - Stable Release`, `/etc/issue`
  `XYLDARA OS 1.0.0`, desktop watermark `XYLDARA OS DESKTOP · 1.0.0 STABLE
  RELEASE`, top bar `Stable Release 1.0.0`, shell footer `XYLDARA OS
  applications · 1.0.0`, Settings pill `1.0.0 Stable Release`, login footer
  `XYLDARA OS 1.0.0 · PAM sign-in · ext-session-lock`, and login live hint
  `Stable live image · root: xyldara · xyldara: xyldarauser`.
- Live and installed markers use `version=1.0.0`: `XYLDARA_LINUX_BOOT_OK`,
  `XYLDARA_LOGIN_READY`, `XYLDARA_SESSION_START`, `XYLDARA_SHELL_READY`, and
  `XYLDARA_LOCK_ACTIVE`.
- OS desktop component versions are 1.0.0 (`xyldara-shell`, `xyldara-control`,
  `xyldara-files`, `xyldara-hwd`, `xyldara-lockscreen`). Preview applications
  keep their own versions (XYR/Store/Browser/Defender/AI/Recovery/Installer
  0.1, Performance/Security 0.2); the Store, Browser, and Defender window
  pills read `0.1.0 Preview`.
- Installer writes boot entry `XYLDARA OS 1.0.0 (installed)` and installed
  motd `XYLDARA OS 1.0.0 (installed system)`. The real user account (chosen
  name, uid 1000, wheel admin group, locked root, preview account removed)
  and the installed-system security audit from 0.7.0 are unchanged.
- Tests and screenshots moved to 1.0.0 names; the 0.7.0 evidence and
  screenshots stay as historical records.

### Tests

- `tests/test-iso-boot.py`: **97/97 checks passed in 1546.29 s** with QEMU,
  KVM, and OVMF on the 1.0.0 stable ISO. Evidence:
  `docs/test-evidence/linux-iso-boot-1.0.0.json` and
  `docs/test-evidence/linux-iso-boot-1.0.0-serial.log`.
- `tests/test-hw-matrix.py`: **8/8 QEMU hardware profiles passed in 480.98 s**
  (QEMU 8.2.2, KVM, OVMF 2024.02). Evidence:
  `docs/test-evidence/hardware-qemu-matrix-1.0.0.json`.
- Per-app evidence: `perf-1.0.0.json`, `perf-history-1.0.0.json`,
  `security-1.0.0.json`, `security-history-1.0.0.json`,
  `security-installed-1.0.0.json`, `recovery-1.0.0.json`,
  `installer-1.0.0.json`, and `hardware/qemu-1.0.0-sample-report.md` in
  `docs/test-evidence/`.
- Screenshots: `docs/screenshots/xyldara-*-1.0.0.png` (177 screenshots from
  the boot test and 8 from the hardware matrix).
- Key results: Xyldara Performance boot 16.1 s (kernel 2.8 s, userspace
  13.3 s) and 8/8 benchmarks in 179.2 ms; Xyldara Security 14/14 checks in
  13.3 ms and 14/14 on the installed system; Xyldara Recovery 10/10 checks
  in 35 ms; installer 13/13 steps in 79.5 s with user `alice`; installed
  disk boots with root UUID `2f6de155-35f4-4d12-a49b-a2e64aff950a` and ESP
  UUID `E332-92D3`; tty1 recovery console 10891 bright pixels; installed
  login screen 12010 bright pixels.
- Limits: real hardware (Lenovo B50) is not tested; the preview applications
  keep their documented limits; the ISO is unsigned for Secure Boot.

### Files

- ISO: `xyldaraos-1.0.0-x86_64.iso`, 1,358,579,712 bytes (1.27 GiB), SHA-256
  `831ee50c8d5ce84f53205c967728da5440246640ec360ad531129d476a6e78b5`.
- Build and detailed test record: [BUILD.md](BUILD.md).
- Installation guide and installed-system audit: [INSTALLER.md](INSTALLER.md).

## 0.7.0 Developer Preview — System Integration (XYLDARA OS rebrand)

Release date: 2026-12-31
Developer: YeeYeeDevelopment
Base: Arch Linux (Linux 7.3, systemd, UEFI systemd-boot)
Tagline: **Beyond the Expected.**

This release renames the YeeYeeOS project to **XYLDARA OS** and keeps all
0.7.0 functionality: labwc window management, the layer-shell QML desktop
shell, Start launcher, Xyldara Control, Xyldara Files, `xyldara-hwd`,
NetworkManager with network controls, PipeWire audio, the login manager with
the multi-user session picker, and per-user settings.

### Brand and visual identity

- New name and identity: **XYLDARA OS**, short name **Xyldara**, developer
  **YeeYeeDevelopment**, tagline **Beyond the Expected.**
- Original SVG logo system in `branding/`: standalone X emblem, monochrome
  emblem, horizontal primary logo (dark and light), monochrome horizontal
  logos, app icon, boot splash, and wallpaper artwork. Installed in the live
  image under `/usr/share/xyldara/branding/` and
  `/usr/share/icons/hicolor/scalable/apps/`.
- New Qt Quick `XyldaraEmblem` component used by the shell, Xyldara Control,
  and Xyldara Files.
- Console boot splash `xyldara-splash` with enabled
  `xyldara-splash.service`; systemd-boot entry and loader title show
  `XYLDARA OS 0.7.0 Developer Preview`.
- Login and lock screen: emblem tile, brand row `XYLDARA OS` /
  `BEYOND THE EXPECTED.`, tagline divider; avatar initial `X` for the
  `xyldara` account.
- Desktop shell: emblem tile in the top bar, watermark emblem and kicker on
  the desktop, tagline row, `X` glyph on the dock Start button, and the
  `Xyldara Launcher` header.
- Xyldara Control and Xyldara Files: emblem tile in the header; Xyldara
  Control shows a `Brand` fact line.
- Desktop entries `xyldara-control.desktop` and `xyldara-files.desktop`;
  window theme `Xyldara`.

### Renamed identifiers

- OS identity: `/etc/os-release` has `NAME="XYLDARA OS"`, `ID=xyldara`,
  `LOGO=xyldara`, `PRETTY_NAME="XYLDARA OS 0.7.0 Developer Preview"`; hostname
  `xyldara-live`; ISO `xyldaraos-0.7.0-dev-x86_64.iso`; install dir
  `xyldara`.
- Live accounts: `root` (password `xyldara`) and `xyldara`
  (`/home/xyldara`, password `xyldarauser`).
- Binaries: `xyldara-shell`, `xyldara-control`, `xyldara-files`,
  `xyldara-hwd`, `xyldara-lockscreen`, `xyldara-login`, `xyldara-session`,
  `xyldara-welcome`, `xyldara-release`, `xyldara-splash`, `xyldara-wifi-sim`,
  `xyldara-hw-report`.
- Paths: `/etc/xyldara`, `/run/xyldara`, `/usr/share/xyldara`,
  `~/.config/xyldara`, `/usr/share/themes/Xyldara`.
- Services: `xyldara-hwd.service`, `xyldara-release.service`,
  `xyldara-splash.service`, PAM service `xyldara-login`.
- QML/C++: `XyldaraButton`, `XyldaraChip`, `Xyldara*` classes; environment
  variables `XYLDARA_*`; `XYR` (Xyldara Runtime), `XYAI` / `xyai`
  (Xyldara AI), package `xyldara_ai`; AI project directory `XyldaraAI/`.
- License identifier: `LicenseRef-XyldaraOS-Proprietary`.
- Documentation screenshots: `docs/screenshots/xyldara-*.png`.

### Compatibility and migration

- Legacy binaries: `/usr/local/bin/yee-shell`, `yee-settings`
  (→ `xyldara-control`), `yee-files`, `yee-store` (→ `xyldara-store`),
  `yee-browser` (→ `xyldara-browser`), `yee-defender` (→ `xyldara-defender`),
  `yee-hwd`, `yee-lockscreen`, `yee-login`, `yee-session`, `yee-welcome`,
  `yee-release`, `yee-wifi-sim`, and `yee-hw-report` are symlinks to the new
  binaries.
- Legacy PAM service `/etc/pam.d/yee-login` is an alias copy of
  `/etc/pam.d/xyldara-login`; `xyldara-lockscreen` falls back to `yee-login`
  when `xyldara-login` is missing.
- Legacy config paths `~/.config/yeeyee` and `/etc/yeeyee` are read as
  fallbacks by the shell, Xyldara Control, and Xyldara Files.
  `xyldara-session` copies `~/.config/yeeyee` to `~/.config/xyldara` when the
  new directory does not exist and leaves the old directory in place.
- Old environment variables (`YEE_FILES_QML`, `YEE_LOGIN_RESULT`, `YEE_*`)
  are read as fallbacks.
- `XYLDARA_KEEP_WORK` falls back to `YEE_KEEP_WORK`.
- Earlier 0.5.0 and 0.6.0 test evidence and screenshots are kept as
  historical records of the pre-rebrand YeeYeeOS releases; they are not
  rewritten.

### Xyldara Runtime (XYR) 0.1 preview (0.8.0 roadmap item)

- `xyldara-xyr` (Qt 6 Core, `/usr/local/bin`): `version`, `info`, `verify`,
  and `run` for `.xyldara` packages. A package is an uncompressed tar with a
  closed-set `xyldara.json` manifest, a `files.sha256` list of every payload
  file, an optional detached Ed25519 `manifest.sig` over the manifest bytes,
  and `app/`. Archive entries are checked before extraction (regular files
  and directories only, no `..`, no absolute paths, only known top-level
  entries); every payload file must match its SHA-256 hash.
- Signatures: verified with `openssl pkeyutl` against `*.pem` keys in
  `/etc/xyldara/xyr/trusted/`; the ISO build signs the sample packages with a
  per-build ephemeral Ed25519 key and installs only the public key
  `xyldara-live.pem`. Unsigned packages are rejected (exit 4) unless
  `--allow-unsigned` is given; a present but invalid signature is always
  rejected. Exit codes: 0 ok, 2 usage, 3 invalid package, 4 untrusted, 5
  sandbox failed.
- Sandbox: `bubblewrap` (`--unshare-all`, `--die-with-parent`,
  `--new-session`, cleared environment, read-only `/usr`, private `/proc`,
  `/dev`, `/tmp`, payload read-only at `/app`). Permissions from the manifest:
  `graphics` (the session's Wayland socket bound at `/run/xyr/wayland-0`),
  `network` (`--share-net` plus resolver files), `storage` (persistent
  per-app `~/.local/share/xyldara/data/<id>`, mode 0700, bound as
  `$HOME`). Without `storage`, `$HOME` is a tmpfs. XYR never runs a package
  without the sandbox.
- Packages in the ISO (`/usr/share/xyldara/apps/`): signed
  `xyldara-xyr-sample.xyldara` (Qt Quick sample window showing its XYR
  identity, permissions, and signature state), signed
  `xyldara-xyr-probe.xyldara` (no permissions), and unsigned
  `xyldara-xyr-probe-open.xyldara` (`network`, `storage`).
- Runs without root as the `xyldara` account: verification, the
  no-permission sandbox (uid 1000 inside, `/etc/shadow`, host home, `/usr` and
  `/app` writes, network, and Wayland socket blocked), and the
  network/storage permissions with the data directory under
  `/home/xyldara/.local/share/xyldara/data/<id>` owned by `xyldara` (mode
  0700). The signed sample also runs on the `xyldara` desktop session as a
  xyldara-owned labwc window through the `/run/user/1000` Wayland socket.
- Authoring CLI: `xyldara-xyr keygen` makes an Ed25519 key pair (private
  0600, public 0644) and `xyldara-xyr pack` builds a signed or unsigned
  package from `<source-dir>/app` with a generated manifest and SHA-256 list,
  deterministic tar, and the same checks as `verify`. Unsafe source trees
  (symlinks, special files, missing or non-executable entries, bad ids) and
  unknown permissions are rejected. A signed package is trusted after its
  public key is copied to `/etc/xyldara/xyr/trusted/`. Both commands work as
  root and as `xyldara`.
- Not in XYR 0.1: permission prompt UI, key rotation or revocation,
  fine-grained filesystem/network filtering, Windows compatibility. Xyldara
  Store 0.1 is a separate preview (below). Details: [XYR.md](XYR.md).

### Xyldara Store 0.1 preview (0.8.0 roadmap item)

- `xyldara-store` (Qt 6 Core/Gui/Qml/Quick, `/usr/local/bin`, `yee-store`
  alias): reads repository directories from `/etc/xyldara/store/sources.conf`
  (default `/usr/share/xyldara/store/repo`) and verifies every repository
  `index.json` with a detached Ed25519 `index.json.sig` against the public
  keys in `/etc/xyldara/store/trusted/*.pem`. Before install or update it
  checks the package size and SHA-256 against the signed index and then
  verifies the package itself with `xyldara-xyr verify`.
- CLI: `version`, `refresh`, `list [--json]`, `info <id> [--json]`,
  `install <id>`, `update [<id>]`, `remove <id>`, `run <id> [-- args]`, and
  `build-index [--sign KEY.pem] [--name NAME] <repo-dir>` (verifies every
  `.xyldara` package, picks the highest version per id, writes `index.json`,
  and signs it). Exit codes: 2 usage, 3 invalid repository/index or package
  mismatch, 4 untrusted signature, 5 operation failed. Installs, updates,
  and removals need root; `refresh`/`list`/`info`/`run`/`build-index` work
  as a normal user. Installed packages are copied to
  `/var/lib/xyldara/store/apps/<id>.xyldara` and recorded in
  `/var/lib/xyldara/store/installed.json`.
- Live repository `XYLDARA OS Live Repository` (`/usr/share/xyldara/store/repo`,
  trusted key `xyldara-live.pem`): `XYR Sample` (`graphics`), `XYR Sandbox
  Probe` (no permissions), and a signed copy of `XYR Open Probe` (`network`,
  `storage`). `build-xyr-packages.sh` packs the packages, signs the index with
  the build key, installs the trusted key and `sources.conf`, and runs
  `xyldara-store build-index --sign` inside the live rootfs.
- Store window (Qt Quick, 1000×560, labwc): header with emblem, title,
  version pill, last refresh time, and **Refresh**; summary bar; one row per
  package with emblem tile, name, description, id/version/permission chips, a
  state badge (`Available`, `Installed <version>`, `Update <version>`), and
  an **Install**/**Update** (crimson) or **Remove** (grey) button; a green or
  red status line; footer with the root requirement and `sources.conf` path.
  Started from a shell or its desktop entry (`xyldara-store.desktop`); the
  Start launcher does not list it yet.
- Limits: repositories are local directories only (no HTTP transport or
  download UI), installs and the installed state last for the live session
  (RAM), no dependencies or rollback, no key rotation or revocation list, no
  permission prompt UI, and the catalog list does not scroll (three live
  packages). Details: [STORE.md](STORE.md).

### Xyldara Browser 0.1 preview (0.8.0 roadmap item)

- `xyldara-browser` (Qt 6/QML + Qt WebEngine 6.140.1 / Chromium 140,
  `/usr/local/bin`, `yee-browser` alias, Super+B shortcut,
  `xyldara-browser.desktop` desktop entry): a private web browser that renders
  real pages with the Chromium-based Qt WebEngine engine.
- Private profile: off-the-record (no history, cookies, or cache on disk);
  **Clear** deletes all cookies and clears the HTTP cache.
- Built-in `xyldara://` scheme pages: `xyldara://start` (private start page
  with a green "Private session ready" badge and cards for the dashboard and
  about page), `xyldara://privacy` (privacy dashboard with the blocked
  request count, blocklist path/domains, and privacy facts), and
  `xyldara://about` (version, Qt WebEngine/Chromium versions, private
  profile, start page, blocklist, blocked count).
- Tracker blocking: a URL request interceptor blocks `http`, `https`, `ws`,
  and `wss` requests to the 16 domains in
  `/etc/xyldara/browser/blocklist.conf` and their subdomains, counts them,
  and logs `XYLDARA_BROWSER_BLOCKED`; the window shows `Blocked: N`.
  `XYLDARA_BROWSER_BLOCKLIST` overrides the blocklist file.
- Browser window (Qt Quick, 1000×560, labwc): header with **Clear** and
  **Privacy**; toolbar with **Back**, **Forward**, **Reload**, **Home**, an
  address field (a click selects the whole address), and **Go**; the page
  view; a green/red status footer; a `Blocked: N` counter.
- CLI: `xyldara-browser [URL]` / `--url URL`, `version`, `info [--json]`, and
  `check <URL>` (headless engine load, JavaScript read of title and text,
  blocked count; exit codes 0 ok, 2 usage/refused address, 3 load failed,
  4 check failed). Address input accepts `http`, `https`, `xyldara`, `about`,
  `data`, and `file`; other schemes are refused before any load.
- Limits: one window and one page (no tabs, bookmarks, history, downloads,
  find-in-page, or password manager); always off-the-record; static domain
  blocklist only (no filter lists, URL rules, element hiding, per-site
  exceptions, or fingerprinting protection); no proxy UI, extensions, or DRM;
  the Chromium sandbox is disabled in the root session; no Start launcher
  row. Details: [BROWSER.md](BROWSER.md).

### Xyldara Defender 0.1 preview (0.8.0 roadmap item)

- `xyldara-defender` (Qt 6/QML, `/usr/local/bin`, `yee-defender` alias,
  `xyldara-defender.desktop` desktop entry): a local security tool for
  signature scans, an integrity baseline check, quarantine, and an audit
  log.
- Signed signature database: `/etc/xyldara/defender/signatures.json` with a
  detached Ed25519 signature (`signatures.json.sig`) checked against
  `/etc/xyldara/defender/trusted/*.pem` with `openssl`. The live ISO ships 3
  test rules (`XYD-TEST-MARKER` pattern, `XYD-TEST-HASH` SHA-256, `XYD-EICAR`
  SHA-256). A rule-less or tampered database is refused (exit 3).
- Signed integrity baseline: `/usr/share/xyldara/defender/integrity.sha256`
  (+ `.sig`) lists SHA-256 hashes for 29 key XYLDARA OS files (main
  binaries, `/usr/lib/os-release`, browser/Defender config, store repo
  index and keys, Defender QML, AI CLI/backend/QML, perf binary/QML,
  security binary/QML). `integrity` reports
  `ok`, `checked`, `mismatches`, and `missing` (exit 4 on a mismatch or
  missing file).
- Scanning: `scan [--json] [--quarantine] <path>...` hashes regular files
  (SHA-256 rules) and reads files up to 4 MiB for ASCII pattern rules;
  skipped symlinks; exit 4 when threats are found.
- Quarantine: `scan --quarantine` moves detected files to
  `/var/lib/xyldara/defender/quarantine` (folder mode 0700, `<id>.bin` and
  `<id>.json` mode 0600). `quarantine list [--json]`, `quarantine restore
  <id>` (refuses an existing target), and `quarantine delete <id>`; changes
  need root.
- Audit log: `/var/lib/xyldara/defender/defender.jsonl` (JSON Lines) for
  scans with threats, integrity failures, and quarantine, restore, and
  delete actions; `log [--json] [count]`.
- Defender window (Qt Quick, 1000×560, labwc): **Integrity check** and
  **Scan** buttons, Detections list with **Quarantine** buttons, Quarantine
  list with **Restore** buttons, detection/quarantine counters, and a
  green/red status footer. `XYLDARA_DEFENDER_SCAN_PATH` sets the scan folder
  (default `/home/xyldara`).
- CLI: `version`, `info [--json]`, `signatures [--json]`, `integrity
  [--json]`, `scan [--json] [--quarantine] <path>...`, `quarantine
  list|restore|delete`, and `log [--json] [count]`. Exit codes: 0 ok, 2
  usage, 3 operation failed or untrusted signature, 4 detection found.
- Limits: 3-rule test signature database (not a malware feed, no update
  service), plain ASCII pattern matching in files up to 4 MiB, 29-file
  baseline, RAM-only quarantine/log/state on the live ISO, root needed for
  quarantine changes, no firewall UI, real-time protection, scheduled or
  boot-time scan, delete button in the window, or Start launcher row.
  Details: [DEFENDER.md](DEFENDER.md).

### Xyldara AI OS integration 0.1 preview (0.8.0 roadmap item)

- `xyldara-ai` (Qt 6/QML, `/usr/local/bin`, `yee-ai` alias,
  `xyldara-ai.desktop` desktop entry) and the Xyldara AI 0.2.0 Python backend
  (standard library only, `/usr/share/xyldara/ai`) with the new read-only OS
  bridge `os_integration.py`. No language model is bundled.
- Read-only OS facts: `/etc/os-release` (name, pretty name, version, id,
  id_like, file), kernel, architecture, hostname, user, session, CPU model
  and count, memory total/available, root disk total/free, uptime, and a
  summary of the `/run/xyldara/hardware.json` report (machine, GPUs,
  network interfaces, audio cards). No user files, commands, writes, or
  network access.
- Tools: the four core Xyldara AI 0.2.0 tools stay unchanged; the OS
  registry adds one read-only tool, `get_os_status` (`system.read`), for
  five tools in total.
- Offline answers (`xyai os ask`, `xyldara-ai ask`): deterministic replies
  for OS facts (`get_os_status`), time (`get_current_time`), arithmetic
  (`calculate`), text counts (`count_text`), capability limits, the
  capability list, identity, and greetings. Free-form input uses a local
  model when `llama-server` and a GGUF model are installed; otherwise the
  reply says that no local language model is installed. The integration
  always runs `mode=local-only` and never uses cloud.
- CLI: `xyldara-ai version`, `info|status [--json]`, `ask [--json]
  <question>`; backend `xyai os status|ask`. Exit codes: 0 ok, 2 usage, 3
  operation failed. Environment: `XYLDARA_AI_BACKEND`, `XYLDARA_AI_PYTHON`,
  `XYLDARA_AI_QML`, `XYLDARA_AI_CACHE_DIR` (default `/var/lib/xyldara/ai`).
- Xyldara AI window (Qt Quick, 1000×560, labwc): **This computer** facts,
  provider pill, conversation bubbles, four quick prompts (**System info**,
  **What time is it?**, **17 * 23**, **What can you do?**), an input field,
  **Ask**, and a green/red status footer with `Local only · 5 read-only
  tools`.
- Limits: no bundled language model (free-form needs a local model
  installed), deterministic offline answers only, read-only facts (no
  user files, commands, settings, or app integration), RAM-only
  conversation, blocking backend calls, no Start launcher row, and no
  voice, memory, file analysis, image generation, or cloud mode. The model
  path is tested with a stub provider, not in the ISO. Details:
  [AI.md](AI.md).

### Xyldara Performance 0.2 preview (0.9.0 roadmap item)

- `xyldara-perf` (Qt 6/QML, `/usr/local/bin`, `yee-perf` alias,
  `xyldara-perf.desktop` desktop entry): a local, read-only performance
  report for the live system.
- Boot breakdown from `systemd-analyze time` (components it reports, total,
  `graphical.target` time) and up to five slowest services from
  `systemd-analyze blame`. In the live ISO the components are kernel and
  userspace.
- System snapshot: OS pretty name, hostname, kernel, architecture, CPU model
  and count, memory total/available/used, swap, uptime, load averages, and
  root disk total/free GiB (read-only from `/proc`, `/etc/os-release`, and
  `statvfs`).
- Eight local benchmarks with low QEMU sanity thresholds: CPU integer
  (`cpu_int`, ≥ 20 Mops/s), CPU float (`cpu_float`, ≥ 10 Mflop/s), memory
  copy (`memory_copy`, ≥ 200 MiB/s), tmpfs write with `fsync`
  (`tmpfs_write`, ≥ 20 MiB/s), tmpfs read (`tmpfs_read`, ≥ 100 MiB/s), ISO
  image read (`iso_read`, ≥ 5 MiB/s), process spawn (`process_spawn`,
  ≤ 500 ms), and app start (`app_start`, ≤ 2000 ms). The only temporary
  writes are files under `/tmp` that the tool removes.
- **Benchmark history (0.2):** every benchmark run (CLI `bench` and the
  window **Run benchmarks** button) appends one JSON line
  `{time, source, passed, failed, ok, duration_ms, boot_total_s, benchmarks}`
  to `/var/lib/xyldara/performance/history.jsonl` (last 200 runs; path
  override `XYLDARA_PERF_HISTORY`); `source` is `cli` or `window`.
  `history [--json] [--limit N] [--clear]` lists entries newest first,
  limits, or clears the file; `bench --no-save` skips the entry; `report`
  and `info` never save; `info --json` adds a `history` summary
  (`path`, `total`, `last`). A non-root run cannot write the history file
  (`saved: false`).
- CLI: `xyldara-perf version`, `info [--json]`, `bench [--json] [--no-save]`,
  `report [--json]`, `history [--json] [--limit N] [--clear]`. Exit codes:
  0 ok, 2 usage, 3 history clear failed, 4 threshold failure. Environment:
  `XYLDARA_PERF_QML`, `XYLDARA_PERF_TMP_DIR`, `XYLDARA_PERF_FILE`,
  `XYLDARA_PERF_HISTORY`.
- Xyldara Performance window (Qt Quick, 1000×560, labwc): **Boot / System /
  History** panel (kernel, userspace, initrd, firmware, loader, total,
  graphical target, slowest service; CPU, cores and load, memory, uptime;
  HISTORY `N recorded`, LAST RUN `All passed · 8/8` or `—`); **Benchmarks**
  panel with eight rows (value and OK/FAIL badge) and **Run benchmarks**;
  green/red status footer with `Read-only · local only`. **Run benchmarks**
  saves a history entry (`source: window`) and updates the history rows.
- Limits: the thresholds are low QEMU sanity limits, not performance targets;
  the history is in RAM on the live image, keeps 200 runs, and has no
  signature or tamper protection, trend or comparison output, or export; the
  boot breakdown needs `systemd-analyze`; `iso_read` reads at most 32 MiB of
  one file; tmpfs benchmarks use RAM only; no real-storage, sustained-load,
  or real-hardware benchmark; the window shows only the history total and
  last result (no list or Clear button); one window action; no Start
  launcher row. Details: [PERFORMANCE.md](PERFORMANCE.md).

### Xyldara Security 0.2 preview (0.9.0 roadmap item)

- `xyldara-security` (Qt 6/QML, `/usr/local/bin`, `yee-security` alias,
  `xyldara-security.desktop` desktop entry): a local security audit with 14
  read-only checks in five groups: accounts (root password hash, empty
  passwords, UID 0 accounts, `/etc/shadow` permissions, `xyldara` admin
  group), files (world-writable files in system paths, safe SUID/SGID
  binaries, private `/home/xyldara`), trusted keys (root-owned, read-only,
  public-only `*.pem` keys), kernel hardening (ASLR, `dmesg_restrict`,
  `kptr_restrict`), and network exposure (unexpected TCP listeners, no SSH
  server).
- Security baseline: `/etc/sysctl.d/80-xyldara-security.conf` sets
  `kernel.dmesg_restrict = 1`, `kernel.kptr_restrict = 1`, and
  `kernel.yama.ptrace_scope = 1`.
- **Scheduled audit (0.2):** `xyldara-security-audit.timer` (`OnCalendar=daily`,
  `Persistent=false`, enabled in `timers.target.wants`) triggers the oneshot
  `xyldara-security-audit.service`, which runs
  `/usr/local/bin/xyldara-security audit --source scheduled` and treats exit
  code 4 as a successful run (`SuccessExitStatus=4`); the report lines go to
  the journal and one history entry is saved.
- **Audit history (0.2):** every audit run (CLI `audit`, window **Run
  audit**, scheduled service) appends one JSON line
  `{time, source, passed, failed, ok, duration_ms}` to
  `/var/lib/xyldara/security/history.jsonl` (last 200 runs; `XYLDARA_SECURITY_HISTORY`
  overrides the path). `history [--json] [--limit N] [--clear]` lists newest
  first, limits, or clears the file; `audit --no-save` skips the entry;
  `info` shows the schedule state (`systemctl show` ActiveState and
  NextElapseUSecRealtime) and history summary. A non-root run cannot write
  the history file (`saved: false`).
- CLI: `xyldara-security version`, `info [--json]`, `audit [--json]
  [--no-save] [--source cli|scheduled]`, `report [--json]`, `history [--json]
  [--limit N] [--clear]`. Exit codes: 0 ok, 2 usage, 3 history clear failed,
  4 check failure. Environment: `XYLDARA_SECURITY_QML`,
  `XYLDARA_SECURITY_HISTORY`.
- Xyldara Security window (Qt Quick, 1000×560, labwc): **System / Audit /
  Schedule** panel (host, kernel, OS, arch, accounts, UID 0 accounts, SUID
  files, trusted keys, audit counts, SCHEDULE `daily · active`, HISTORY
  `N recorded`, LAST AUDIT `All passed · 14/14`), **Checks** panel with 14
  rows (category, label, detail, PASS/FAIL badge) and **Run audit**,
  green/red status footer with `Read-only · local only`. **Run audit** saves
  a history entry (`source: window`) and updates the history rows.
- Installed systems: the audit reads `/etc/xyldara/install.json` and switches
  `root_password` (locked root), `xyldara_groups` (chosen user in `wheel`, no
  other regular admin), and `home_permissions` (chosen user's home) to the
  installed policy; the live ISO keeps the preview policy.
- Limits: 14 checks only (no vulnerability, malware, firewall, port,
  password-strength, or compliance scan); the checks report findings and do
  not fix them; a non-root run cannot read `/etc/shadow`, so two account
  checks fail (exit 4), and cannot write history; file scans cover the main
  system paths only; the listener check only allows DNS/LLMNR ports 53 and
  5355 on non-loopback addresses and reads TCP listeners; the timer has no
  catch-up runs, the history is in RAM on the live image, keeps 200 runs,
  and has no signature or tamper protection; the window shows only the
  history total, last result, and timer state (no list or Clear button);
  no Start launcher row. Details: [SECURITY.md](SECURITY.md).

### Xyldara Recovery 0.1 preview (0.9.0 roadmap item)

- Recovery boot entry: second systemd-boot entry `XYLDARA OS Recovery 0.1
  (UEFI)` (`02-xyldara-recovery.conf`, sort key 02) boots the live ISO with
  `xyldara.recovery=1`; `bootctl set-oneshot 02-xyldara-recovery.conf`
  selects it for the next boot.
- Recovery mode: `/root/.bash_profile` starts `xyldara-recovery console` on
  tty1 instead of `xyldara-login`; the login manager and desktop do not
  start. The serial console stays a root shell.
- `xyldara-recovery` (Qt 6 Core, `/usr/local/bin`, `yee-recovery` alias): 10
  read-only recovery checks in four groups: system (boot mode, live root
  overlay, available memory), files (13 components, 4 desktop/login config
  files, trusted keys), integrity (Defender database, Defender baseline of
  29 files verified), and config (security sysctl baseline, 3 enabled
  network units).
- CLI: `xyldara-recovery version`, `info [--json]`, `diagnose [--json]`,
  `report [--json]`, `export <dir>`, `console`. Exit codes: 0 ok, 2 usage,
  3 operation failed, 4 check failure.
- Text console (tty1): numbered menu (system information, diagnostics,
  Defender integrity, export to `/tmp/xyldara-recovery-report`, root shell,
  reboot, power off), line-based input, syslog + `/dev/kmsg` marker
  `XYLDARA_RECOVERY_CONSOLE_READY mode=recovery version=0.1.0 checks=10`.
- Limits: read-only diagnostics only (no installer, disk repair, backup, or
  restore); 10 fixed checks; text console only (no graphical window, not in
  the Start launcher); manual real-hardware boot-menu selection and a
  non-root console are not tested. Details: [RECOVERY.md](RECOVERY.md).

### Xyldara Installer 0.1 preview (0.9.0 roadmap item)

- `xyldara-installer` (Qt 6/QML window and CLI, `/usr/local/bin`,
  `yee-installer` alias, desktop entry `xyldara-installer.desktop`): installs
  the running live system to a blank whole disk of at least 8 GiB. The
  install erases the selected disk.
- 13 steps: validate, wipe (`wipefs`), GPT (`sfdisk`: 512 MiB EFI System
  partition + ext4 root), `mkfs.fat -F 32` `XYLDARA_ESP`, `mkfs.ext4`
  `xyldara-root`, mount under `/run/xyldara-installer/target` (+ `/efi`),
  `cp -a /run/archiso/airootfs` (and the `/etc/os-release` symlink),
  configure (hostname `xyldara`, new machine-id, `/etc/fstab` by UUID,
  installed `/etc/motd`, archiso hook config removed), user (remove the
  preview account `xyldara` and `/home/xyldara`, create the chosen user with
  `useradd -m -G wheel,seat,audio,video,input,render`, home mode 0700, lock
  root with `passwd -l root`, write `/etc/sudoers.d/10-xyldara-wheel` with
  `%wheel ALL=(ALL:ALL) ALL`, set the password through `chpasswd` on stdin),
  new initramfs with `mkinitcpio -k <kver> -S autodetect` in `arch-chroot`,
  systemd-boot on the ESP with the kernel, the initramfs, and the entry
  `XYLDARA OS 0.7.0 (installed)` (`root=UUID=<root> rw console=tty0
  console=ttyS0,115200 quiet loglevel=3`), manifest `/etc/xyldara/install.json`,
  `sync` and unmount.
- CLI: `xyldara-installer version`, `help`, `info [--json]`, `disks
  [--json]`, `plan [--disk DEV] [--json]`, `install --disk DEV
  --confirm-erase DEV --user NAME --password PASS [--json]`. Exit codes: 0
  ok, 2 usage, 3 operation failed. `info`, `disks`, and `plan` are read-only.
  Install needs root and a valid account: user names are 1-32 lowercase
  letters, digits, `_` or `-`, starting with a letter, not `root` and not an
  existing live account name (the preview name `xyldara` is allowed);
  passwords are 8-128 printable ASCII characters without space or `:`, not
  the user name and not the preview passwords `xyldara` or `xyldarauser`. A
  mismatch between `--disk` and `--confirm-erase`, a missing option value,
  missing `--user` or `--password`, an invalid user name or password,
  unknown commands, and a missing confirmation stop with exit 2 before any
  write; mounted disks, the live boot medium, partitions, small disks, and
  non-root installs are refused with exit 3 before any write. No password is
  written to the manifest or the report.
- Window (1000×560, labwc): live system facts, install plan, target disk
  list (up to 3 disks, eligible disks with a green `READY` badge), 13 step
  rows, **Install XYLDARA OS** → account confirmation overlay with user
  name, password, and confirm password fields (**Cancel** writes nothing;
  **Erase and install** runs the install); green/red status footer; Alt+F4
  closes the window.
- Markers: `XYLDARA_INSTALLER_READY`, `XYLDARA_INSTALLER_STEP`,
  `XYLDARA_INSTALLER_DONE`, `XYLDARA_INSTALLER_START`,
  `XYLDARA_INSTALLER_RUN`, `XYLDARA_INSTALLER_ERROR`; every install run
  writes `/run/xyldara/installer-report.json`.
- `getty.target.wants/getty@tty1.service` is now in the live rootfs, so the
  installed system starts the login manager on tty1 (the live ISO used to
  get this link from systemd's first-boot presets).
- The installed system's login screen hint reads `Installed system · sign in
  with your account` (the live ISO keeps `Developer preview live image ·
  root: xyldara · xyldara: xyldarauser`). The hint is chosen from
  `/etc/xyldara/install.json`; `XYLDARA_LOGIN_READY` logs `image=installed`
  on the installed system and `image=live` on the live ISO. The installer
  removes the preview account `xyldara` and locks root, so the installed
  login picker lists only the created user.
- QEMU tests: CLI check (info/disks/plan, GPT plan, credential and read-only
  refusals), window check (ready, confirmation dialog with account fields,
  Cancel, typed user and password, Erase and install, 13/13 steps, report
  JSON, on-disk result, Alt+F4), and installed boot check (the target disk
  alone with fresh OVMF variables: `root=UUID` ext4 root `/dev/vda2`, vfat
  `/efi`, hostname `xyldara`, new machine-id, no `/run/archiso`,
  `/etc/xyldara/install.json`, created user with uid 1000, sudo and six
  groups, root locked, preview account gone, `xyldara-security report --json`
  passes 14/14 with locked root, `alice in wheel`, and `/home/alice` mode 700,
  login screen on tty1 with the
  installed hint label (`image=installed`) and picker `accounts=<name>`,
  services active, clean power-off).
- Limits: erases the whole selected disk and writes only the live image's
  contents (no partition UI, encryption, dual boot, swap, or custom
  hostname; it creates one chosen user account and locks root); UEFI only;
  GPT, ext4 root, and 512 MiB FAT32 ESP only; the
  window lists up to 3 disks and blocks while installing; not in the
  Defender 29-file integrity baseline; no Start launcher row; tested only in
  QEMU/OVMF with an 8 GiB virtio target disk (the installed system is checked
  for boot, login screen, services, and power-off; the full desktop
  interaction test runs on the live ISO only); real disks and real firmware
  are not tested. Details: [INSTALLER.md](INSTALLER.md).

### Hardware compatibility testing: QEMU hardware profile matrix (0.9.0 roadmap item)

- `tests/test-hw-matrix.py`: boots the 0.7.0 ISO in 8 QEMU hardware profiles
  (fresh VM and fresh OVMF variables per profile): q35 baseline (1536 MiB,
  2 vCPU), 1024 MiB, 2048 MiB, 1 vCPU, i440FX `pc` (IDE CD-ROM), virtio-scsi
  CD-ROM, std VGA + Intel `e1000` NIC, and TCG `qemu64` (no KVM).
- 21 checks per profile: boot marker, serial root shell, kernel command line,
  `xyldara-hwd --json` facts (DMI product, CPU cores, memory size, GPU
  driver, CD-ROM, NIC driver, `HDA-Intel` audio, `intel` + `amd` microcode,
  linux-firmware), `xyldara-hwd.service` active, 0 failed units, DHCP
  connected, `XYLDARA_LOGIN_READY`, lockscreen and labwc processes, login
  screen screendump (1280x800, 55.9% lit), and clean power-off (rc 0,
  `reboot: Power down`).
- Result (2027-01-01): **8/8 profiles passed in 686.50 s** with QEMU 8.2.2,
  KVM, and OVMF 2024.02. Visible memory: 945 MiB at 1024 MiB, 1447-1448 MiB
  at 1536 MiB, 1951 MiB at 2048 MiB; 1 core at 1 vCPU; `bochs-drm` for std
  VGA; `e1000` for the Intel NIC; `ens3` on i440FX; TCG boot 174.5 s and
  login screen 246.4 s. Evidence:
  `docs/test-evidence/hardware-qemu-matrix-0.7.0.json`. Screenshots:
  `docs/screenshots/xyldara-hw-matrix-q35-stdvga-e1000-0.7.0.png`,
  `docs/screenshots/xyldara-hw-matrix-pc-i440fx-0.7.0.png`, and
  `docs/screenshots/xyldara-hw-matrix-q35-1024-0.7.0.png`.
- Limits: emulated QEMU hardware only; real hardware (Lenovo B50 and other
  physical machines) is **not tested**; each profile checks boot, login
  screen, and clean power-off (full desktop interaction stays on the
  baseline profile in `tests/test-iso-boot.py`); legacy BIOS boot, physical
  GPUs, Wi-Fi, and sound hardware are not tested. Details:
  [HARDWARE_MATRIX.md](HARDWARE_MATRIX.md).

### Tests

See [BUILD.md](BUILD.md) for the detailed 0.7.0 test record. The build with
the XYR 0.1 preview, the Xyldara Store 0.1 preview, the Xyldara Browser 0.1
preview, the Xyldara Defender 0.1 preview, the Xyldara AI OS integration 0.1
preview, the Xyldara Performance 0.2 preview, the Xyldara Security 0.2
preview, the Xyldara Recovery 0.1 preview, the Xyldara Installer 0.1
preview, and the QEMU/OVMF test run
(**97/97 checks in 1640.0 s**) are recorded in
`docs/test-evidence/linux-iso-boot-0.7.0.json` and
`docs/test-evidence/linux-iso-boot-0.7.0-serial.log` (ISO SHA-256
`f818a6b8a60f6b1606a052f89505b239deacfb5d983eb65e931ebfd7d7dd9c80`). The separate
hardware matrix run (**8/8 QEMU hardware profiles in 686.50 s**) is recorded
in `docs/test-evidence/hardware-qemu-matrix-0.7.0.json`. The run
includes the XYR checks (verification, sandbox, permissions, non-root,
desktop sample, authoring CLI) and the two Store checks: the Store CLI
(signed live and temporary repositories, text/JSON catalog, non-root
refusal, install/update/remove with sandboxed runs, tampered index, unsigned
index, same-size package tamper, unsigned package in `build-index`,
untrusted package signer, cleanup) and the Store window (open, row 0 Install
of `org.xyldara.xyr-probe`, Refresh, row 0 Remove, Alt+F4), and the two
Browser checks: the Browser `check` CLI (version/info, built-in pages,
JavaScript in a `data:` page, blocked tracker domain and subdomain, unlisted
host not blocked, refused addresses) and the Browser window (tracker page,
Home to the start page, Privacy dashboard, Back/Forward, typed
`xyldara://about` in the address bar, Clear, Alt+F4), and the two Defender
checks: the Defender CLI (version/info/signatures, signed database and
baseline, clean and two-threat scans as root and the non-root scan path,
non-root quarantine refusal, quarantine with mode 600 files in a 0700
folder, restore, delete, baseline tamper detection of
`/usr/lib/os-release`, untrusted signature database refusal, audit log, and
usage errors) and the Defender window (Scan, Quarantine row 0, Restore,
Integrity check, Alt+F4), and the two AI checks: the AI CLI (version/info,
read-only OS facts, offline math, time, system facts, text counts,
capability guard, honest no-model fallback, non-root `xyldara` answers, and
usage errors) and the AI window (quick prompts, typed free-form question
with the honest no-model reply, Alt+F4), and the three Performance checks:
the Performance CLI (version, JSON info with boot breakdown, system
snapshot, and history summary, JSON and text report with 8 benchmarks
within thresholds, non-root `xyldara` report, clean `/tmp`, usage errors),
the Performance window (boot, system, and history rows, **Run benchmarks**
fills all 8 rows with OK badges, Alt+F4), and the benchmark history check
(window and CLI bench save entries, history lists newest first, `--limit
1`, text listing, `bench --no-save`, non-root bench not saved, `info`
history fields, `history --clear`, usage errors), and the three Security
checks: the Security CLI (version,
JSON info, 14 security checks all pass, text report, non-root report with
two shadow failures, usage errors), the Security window (system facts,
14 check rows, **Run audit** fills PASS badges, schedule/history rows,
Alt+F4), and the scheduled audit and history check (timer enabled and
active, oneshot service run with REPORT and HISTORY_SAVED, history entries
from window/scheduled/CLI, `--limit 1`, text listing, `--clear`,
`--no-save`, `info` schedule fields, non-root rc 4 not saved, usage errors
exit 2), the two Recovery checks: the Recovery CLI (version, JSON info, 10 checks pass in
normal mode, text report, export, non-root diagnose, usage errors) and the
Recovery boot (systemd-boot one-shot entry, xyldara.recovery=1, tty1
recovery console, no desktop processes, choice 2 + Enter, power off), and
the three Installer checks: the Installer CLI (info/disks/plan, GPT plan,
credential and read-only refusals, disk still unpartitioned), the Installer
window (ready, frame, confirmation dialog with account fields, Cancel,
typed user and password, Erase and install, 13/13 steps, report JSON,
on-disk checks, Alt+F4), and the installed boot (target disk alone, fresh
OVMF variables, `root=UUID` ext4 root, vfat `/efi`, hostname `xyldara`,
new machine-id, manifest, created user with sudo, root locked, preview
account gone, login picker only the new user, services, clean power-off).
Recovery screenshots: `docs/screenshots/xyldara-recovery-console-0.7.0.png`
and `docs/screenshots/xyldara-recovery-diagnostics-0.7.0.png`; Installer
screenshots: `docs/screenshots/xyldara-installer-0.7.0.png`,
`docs/screenshots/xyldara-installer-confirm-0.7.0.png`,
`docs/screenshots/xyldara-installer-account-0.7.0.png`,
`docs/screenshots/xyldara-installer-done-0.7.0.png`, and
`docs/screenshots/xyldara-installed-login-0.7.0.png`; Performance
screenshots: `docs/screenshots/xyldara-perf-0.7.0.png`,
`docs/screenshots/xyldara-perf-run-0.7.0.png`, and
`docs/screenshots/xyldara-perf-desktop-back-0.7.0.png`; Security
screenshots: `docs/screenshots/xyldara-security-0.7.0.png`,
`docs/screenshots/xyldara-security-run-0.7.0.png`, and
`docs/screenshots/xyldara-security-desktop-back-0.7.0.png`; AI screenshots:
`docs/screenshots/xyldara-ai-0.7.0.png`,
`docs/screenshots/xyldara-ai-system-0.7.0.png`,
`docs/screenshots/xyldara-ai-calc-0.7.0.png`,
`docs/screenshots/xyldara-ai-offline-0.7.0.png`, and
`docs/screenshots/xyldara-ai-desktop-back-0.7.0.png`; Store
screenshots: `docs/screenshots/xyldara-store-0.7.0.png`,
`xyldara-store-installed-0.7.0.png`, `xyldara-store-refreshed-0.7.0.png`,
and `xyldara-store-removed-0.7.0.png`; Browser screenshots:
`docs/screenshots/xyldara-browser-0.7.0.png`,
`xyldara-browser-tracker-0.7.0.png`,
`xyldara-browser-privacy-0.7.0.png`,
`xyldara-browser-about-0.7.0.png`,
`xyldara-browser-back-0.7.0.png`,
`xyldara-browser-forward-0.7.0.png`,
`xyldara-browser-cleared-0.7.0.png`,
`xyldara-browser-desktop-back-0.7.0.png`; Defender screenshots:
`docs/screenshots/xyldara-defender-0.7.0.png`,
`xyldara-defender-scan-0.7.0.png`,
`xyldara-defender-quarantined-0.7.0.png`,
`xyldara-defender-restored-0.7.0.png`,
`xyldara-defender-integrity-0.7.0.png`, and
`xyldara-defender-desktop-back-0.7.0.png`; the XYR sample screenshots are
`docs/screenshots/xyldara-xyr-sample-0.7.0.png` (root desktop) and
`docs/screenshots/xyldara-xyr-sample-xyldara-0.7.0.png` (xyldara desktop).

### Known issues and not yet done

- Xyldara Installer 0.1: the installer is a preview. It erases the selected
  whole disk and installs only the live image's contents; there is no
  partition UI, encryption, dual boot, swap, or custom hostname. It creates
  one real user account with a chosen name and password, removes the preview
  account `xyldara`, and locks root (`sudo` through `wheel`); the fixed
  preview passwords are not kept. UEFI only (systemd-boot on a GPT
  ESP); ext4 root and 512 MiB FAT32 ESP only; the window lists up to 3
  disks and blocks while the install runs; the installer is not in the
  Defender 29-file baseline and has no Start launcher row. Only QEMU/OVMF
  with an 8 GiB virtio disk was tested; the installed system is checked for
  boot, login screen, services, and power-off, while the full desktop
  interaction test runs on the live ISO only; real disks and firmware are
  not tested. The installed system does not run systemd first-boot presets;
  only the units enabled in the live rootfs and `getty@tty1` start. See
  [INSTALLER.md](INSTALLER.md).
- Recovery on an installed system, persistence on the live image, the
  XyldaraFS management layer, disk repair, backup, and restore: not started.
- Xyldara Store 0.1: local repository directories only (no HTTP transport or
  download UI), RAM-only installs, no Start launcher row or dock button, no
  dependency resolution or rollback, no key rotation or revocation list, and
  no permission prompt UI. The QEMU run covers the window's install, refresh,
  and remove paths; the CLI covers update. The window does not scroll.
- Xyldara Browser 0.1: one window and one page (no tabs, bookmarks, history,
  downloads, find-in-page, or password manager), always off-the-record (Clear
  removes cookies and the HTTP cache only), static domain blocklist only (no
  filter lists, URL rules, element hiding, per-site exceptions, or
  fingerprinting protection), no custom user agent, proxy UI, extensions, or
  DRM, the Chromium sandbox is disabled in the root session, and there is no
  Start launcher row (shell, desktop entry, or Super+B). Real network
  browsing, HTTPS certificate errors, media playback, downloads, and
  non-root browser sessions are not tested in QEMU.
- Xyldara Defender 0.1: the live signature database is a 3-rule test set
  (no malware feed or update service); pattern rules are plain ASCII
  substrings in files up to 4 MiB; the integrity baseline covers 29 files;
  quarantine, log, and state are RAM-only on the live ISO; quarantine changes
  need root; there is no firewall UI, real-time protection, scheduled or
  boot-time scan, delete button in the window, or Start launcher row. The
  QEMU run covers the CLI (root and non-root scan/refusal paths) and the root
  desktop window; the untrusted baseline signature path, missing baseline
  files, and a non-root window session are not tested.
- Xyldara Performance 0.2: the thresholds are low QEMU sanity limits, not
  performance targets; the benchmark history is in RAM on the live image,
  keeps 200 runs, has no tamper protection and no trend, comparison, or
  export output; `bench` and the window save history, `report` does not,
  and a non-root run cannot save; the boot breakdown needs
  `systemd-analyze` and reports only kernel and userspace in the live ISO;
  `iso_read` reads at most 32 MiB of one file; tmpfs benchmarks use RAM
  only; there is no real-storage, sustained-load, or real-hardware
  benchmark; the window shows only the history total and last result; the
  window has one action and no Start launcher row. The QEMU run covers the
  CLI as root and as `xyldara`, the root desktop window, and the history
  command; a non-root window session is not tested. See
  [PERFORMANCE.md](PERFORMANCE.md).
- Xyldara Security 0.2: the audit covers 14 fixed checks only (no
  vulnerability, malware, firewall, network port, password-strength, or
  compliance scan) and reports findings without fixing them; a non-root run
  cannot read `/etc/shadow`, so two account checks fail (exit 4), and cannot
  write the history file; the file scans cover the main system paths only;
  the listener check allows DNS and LLMNR ports 53 and 5355 and reads TCP
  listeners only; the daily timer has no catch-up run (`Persistent=false`),
  and the scheduled run is tested by starting the oneshot service by hand
  (the timer unit state and next trigger are checked); the history keeps 200
  runs, is in RAM on the live image, and has no tamper protection; the
  window has one action and shows only the history total, last result, and
  timer state; no Start launcher row. The QEMU run covers the CLI (root and
  non-root), the root desktop window, and the scheduled audit + history; a
  non-root window session is not tested. See [SECURITY.md](SECURITY.md).
- Real hardware validation (Lenovo B50): not done; only QEMU/OVMF has run
  this ISO (KVM and TCG, 8 hardware profiles; see
  [HARDWARE_MATRIX.md](HARDWARE_MATRIX.md)).
- Xyldara AI: 108/108 unit tests pass (90 core tests and 18 OS integration
  tests). The Xyldara AI OS integration 0.1 preview (`xyldara-ai` window and
  CLI, read-only OS bridge, offline deterministic answers, local-only
  routing, `xyldara-ai.desktop`, `yee-ai` alias) is done in QEMU; see
  [AI.md](AI.md). No language model is bundled: free-form input gets the
  honest no-model reply, and the local-model path is tested with a stub
  provider only. The AI web UI uses the XYLDARA palette (graphite,
  titanium, crimson) with the geometric X emblem, and the five
  `XyldaraAI/docs/screenshots/xyai-web-*.png` images were recaptured on
  2026-12-31 from the live local backend.
- The default image omits `linux-firmware-amd` (non-GPU AMD firmware) to fit
  the build disk.
- Bluetooth (no BlueZ service), a user management UI, password change, and
  persistent accounts are not implemented.
- UEFI only; legacy BIOS boot is not supported.
