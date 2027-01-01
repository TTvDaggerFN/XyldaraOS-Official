# Xyldara Defender 0.1

Xyldara Defender is the local security preview of XYLDARA OS (0.8.0 roadmap
item). Version 0.1.0 has four parts:

- a **signature scan** of files and folders with a signed signature database,
- an **integrity check** of key XYLDARA OS files against a signed baseline,
- a **quarantine** that stores detected files in a root-only folder, and
- an **audit log** of scans, integrity failures, and quarantine actions.

Defender uses standard Linux mechanisms: SHA-256 hashing, Ed25519 signatures
checked with `openssl`, file permissions, and a JSON Lines log. It does not
load a kernel module, does not use a background service, and does not send
data over the network.

## Sources

| Path | Purpose |
| --- | --- |
| `linux/defender/CMakeLists.txt` | Qt 6 Core/Gui/Qml/Quick build, binary `xyldara-defender` |
| `linux/defender/src/main.cpp` | CLI, scanning, integrity check, quarantine, log, and QML backend |
| `linux/defender/qml/main.qml` | Defender window (Detections, Quarantine, status footer) |
| `linux/defender/qml/DefenderButton.qml` | Window button component |
| `linux/defender/qml/XyldaraEmblem.qml` | XYLDARA OS emblem |
| `linux/scripts/build-defender-db.sh` | Builds and signs the signature database and the integrity baseline |
| `linux/archiso/profile/airootfs/usr/share/applications/xyldara-defender.desktop` | Desktop entry |

## How it works

### Signature database

`/etc/xyldara/defender/signatures.json` holds a name and a list of rules.
`/etc/xyldara/defender/signatures.json.sig` is a detached Ed25519 signature
over the exact bytes of the JSON file. Defender verifies the signature
against every public key in `/etc/xyldara/defender/trusted/*.pem` before it
reads any rule. If no trusted key verifies the file, Defender stops with
exit code 3 and prints
`xyldara-defender: signature database is not trusted: ...`.

Each rule has an `id`, a `name`, and a `kind`:

- `sha256`: the SHA-256 hash of a whole file (`sha256` field). Defender
  hashes every regular file and compares the hash with the rule.
- `pattern`: an ASCII byte pattern (`pattern` field). Defender reads regular
  files up to 4 MiB and searches for the pattern.

The live ISO ships a **test signature database** with three rules:

| Rule | Kind | Matches |
| --- | --- | --- |
| `XYD-TEST-MARKER` | pattern | the text `XYLDARA_DEFENDER_TEST_MARKER` |
| `XYD-TEST-HASH` | sha256 | a file with the exact content `XYLDARA_DEFENDER_HASH_TEST_FILE` and a newline |
| `XYD-EICAR` | sha256 | the EICAR antivirus test file (hash only) |

This is a test database, not a malware feed. The build script creates a new
Ed25519 key pair for each ISO build, signs the JSON file, installs the public
key as `/etc/xyldara/defender/trusted/xyldara-defender-live.pem`, and
discards the private key.

### Integrity baseline

`/usr/share/xyldara/defender/integrity.sha256` is a list of
`<sha256>  /<absolute path>` lines for 29 key XYLDARA OS files: the main
binaries (`xyldara-shell`, `xyldara-control`, `xyldara-files`,
`xyldara-store`, `xyldara-browser`, `xyldara-defender`, `xyldara-xyr`,
`xyldara-hwd`, `xyldara-lockscreen`), `/usr/lib/os-release`, the browser and
Defender configuration, the store repository index and keys, the Defender
QML files, and the AI CLI, backend launcher, OS integration module, and AI
QML (`xyldara-ai`, `/usr/share/xyldara/ai/xyai`,
`/usr/share/xyldara/ai/xyldara_ai/os_integration.py`, AI `main.qml`), and
the performance binary and QML (`xyldara-perf`,
`/usr/share/xyldara/perf/main.qml`), the security binary and QML
(`xyldara-security`, `/usr/share/xyldara/security/main.qml`), and the
recovery binary (`xyldara-recovery`).
`/usr/share/xyldara/defender/integrity.sha256.sig` is a
detached Ed25519 signature over the baseline file, verified with the same
trusted key. The build script writes both files after all components and
packages are installed.

`integrity` first verifies the baseline signature, then hashes every listed
file and compares the result with the baseline. A changed file is a mismatch
and a missing file is reported as missing.

### Scanning

`scan <path>...` accepts files and folders. For a folder it walks all
subfolders and skips symlinks. Files are hashed in sorted path order, so the
result list is stable. Unreadable files are skipped. A file that matches a
hash rule is a detection; a file that matches a pattern rule is a detection.
A file is counted in `files` only when it could be read.

With `--quarantine`, Defender moves every detected file into the quarantine
after the scan. Quarantine actions need root.

### Quarantine

The quarantine folder is `/var/lib/xyldara/defender/quarantine` with mode
`0700`. Each entry has two files:

- `<id>.bin`: the exact bytes of the detected file, mode `0600`, no execute
  bit,
- `<id>.json`: metadata (`id`, `original`, `rule`, `name`, `sha256`, `time`),
  mode `0600`.

The entry id is `q<unix-time>-<4 hex digits>`. `quarantine restore <id>`
copies the stored bytes back to the original path (mode `0644`), refuses if
a file already exists at that path, and removes the entry. `quarantine
delete <id>` removes the stored bytes and the metadata.

### Audit log

`/var/lib/xyldara/defender/defender.jsonl` gets one JSON object per line for
each scan that found threats or used `--quarantine`, each integrity failure,
and each quarantine, restore, and delete action. Each object has a UTC
`time` field. `log` prints the last 20 entries (or the given count).

## Command line

```
xyldara-defender [URL-like path]             open the Defender window
xyldara-defender version
xyldara-defender info [--json]
xyldara-defender signatures [--json]
xyldara-defender integrity [--json]
xyldara-defender scan [--json] [--quarantine] <path>...
xyldara-defender quarantine list [--json]
xyldara-defender quarantine restore <id>
xyldara-defender quarantine delete <id>
xyldara-defender log [--json] [count]
```

Exit codes: 0 success and clean, 2 usage error, 3 operation failed (missing
path, untrusted signature, missing quarantine entry, permission denied), 4
detection found (threats in `scan`, mismatch or missing file in `integrity`).

`info` prints these lines (and the same data as one JSON object with
`--json`):

```
XYLDARA_DEFENDER_INFO name=Xyldara Defender version=0.1.0
XYLDARA_DEFENDER_INFO signatures=/etc/xyldara/defender/signatures.json name="XYLDARA Defender Test Signatures" rules=3 key=xyldara-defender-live.pem
XYLDARA_DEFENDER_INFO integrity=/usr/share/xyldara/defender/integrity.sha256 files=29 key=xyldara-defender-live.pem
XYLDARA_DEFENDER_INFO quarantine=/var/lib/xyldara/defender/quarantine entries=0
```

Markers:

- `XYLDARA_DEFENDER_SIGNATURES file=... name="..." rules=N key=...` and
  `XYLDARA_DEFENDER_RULE id=... kind=... name="..."` from `signatures`,
- `XYLDARA_DEFENDER_THREAT path=... rule=... kind=... name="..." sha256=...`
  and `XYLDARA_DEFENDER_SCAN files=N threats=M clean=<0|1> path=...` from
  `scan` (one `SCAN` line per path argument),
- `XYLDARA_DEFENDER_QUARANTINE id=... original=... rule=...` from
  `scan --quarantine` and `quarantine list` (with the original sha256 in the
  list form), plus `XYLDARA_DEFENDER_QUARANTINE_LIST entries=N`,
- `XYLDARA_DEFENDER_RESTORE ok=1 id=... path=...` and
  `XYLDARA_DEFENDER_DELETE ok=1 id=... path=...`,
- `XYLDARA_DEFENDER_MISMATCH path=... expected=... actual=...`,
  `XYLDARA_DEFENDER_MISSING path=...`, and
  `XYLDARA_DEFENDER_INTEGRITY ok=<0|1> checked=N mismatches=M missing=K`,
- `XYLDARA_DEFENDER_LOG <json>` from `log`.

Errors go to standard error as `xyldara-defender: <message>`.

## Defender window

`xyldara-defender` with no arguments opens a Qt Quick window (1000×560) on
labwc. Environment variables: `XYLDARA_DEFENDER_SCAN_PATH` sets the scan
folder (default `/home/xyldara`); `XYLDARA_DEFENDER_QML` sets the QML
directory (default `/usr/share/xyldara/defender`).

- Header: emblem, "Xyldara Defender", pill `0.1.0 Developer Preview`.
- Action bar: detection and quarantine counts, **Integrity check**, **Scan**.
- Detections panel: one row per detection (rule name, rule id, file path)
  with a crimson **Quarantine** button. The empty state says "No detections."
- Quarantine panel: one row per entry (file name, first 20 hex digits of the
  SHA-256) with a **Restore** button. The empty state says "Quarantine is
  empty."
- Footer: green status text on success, red status text on detections or
  failure; right side shows the rule count and baseline file count.

The window prints `XYLDARA_DEFENDER_READY`, `XYLDARA_DEFENDER_SCAN`,
`XYLDARA_DEFENDER_THREAT` (as text), `XYLDARA_DEFENDER_QUARANTINE`,
`XYLDARA_DEFENDER_RESTORE`, `XYLDARA_DEFENDER_INTEGRITY` (and
`XYLDARA_DEFENDER_MISMATCH` when the baseline fails) to standard output, so
the QEMU test can check each action.

The window scans one folder, quarantines a detection, restores a quarantine
entry, and runs the integrity check. It does not have a delete button (use
`quarantine delete`), a scan-history view, or scheduled scans.

## Build integration

- `linux/scripts/build-iso.sh` builds `linux/defender` with `build_component`,
  installs the binary in `/usr/local/bin`, copies `qml/` to
  `/usr/share/xyldara/defender/`, installs the desktop entry, adds the
  `yee-defender` alias, and runs `build-defender-db.sh` after
  `build-xyr-packages.sh`.
- `build-defender-db.sh` writes and signs `/etc/xyldara/defender/signatures.json`
  and `/usr/share/xyldara/defender/integrity.sha256`, and installs
  `/etc/xyldara/defender/trusted/xyldara-defender-live.pem`.
- The build verification loop checks the binary, desktop entry, QML files,
  signature database, signature file, trusted key, baseline, and baseline
  signature.

## Tests

The QEMU/OVMF test `tests/test-iso-boot.py` has two Defender checks; both
passed in the 93/93 run (`1406.31 s`, ISO SHA-256
`ce31c12f7063f60734929709118eefa0427fb8b474509d82e1f76ad8d212aa6b`):

1. **Defender CLI check** (run from the serial root shell):
   - `version`, `info`, `info --json`, and `signatures` passed; the binary,
     `yee-defender` alias, desktop entry, QML, signature database, signature
     file, trusted key, baseline, and baseline signature exist. `info` and
     the JSON report `Xyldara Defender` 0.1.0, the database
     `XYLDARA Defender Test Signatures` with 3 rules trusted by
     `xyldara-defender-live.pem`, and a 29-file integrity baseline trusted by
     the same key.
   - Clean scan of one file (rc 0) worked as root and as `xyldara`
     (`XYLDARA_DEFENDER_SCAN files=1 threats=0 clean=1`).
   - Scan of a folder with two test files found `XYD-TEST-HASH` (kind
     `sha256`) and `XYD-TEST-MARKER` (kind `pattern`): text output
     `XYLDARA_DEFENDER_SCAN files=2 threats=2 clean=0`, exit code 4, and the
     same two threats in `scan --json`.
   - `runuser -l xyldara -c 'xyldara-defender scan --quarantine ...'` exited
     3 with `xyldara-defender: cannot copy to quarantine ...` and left both
     files in place.
   - `scan --quarantine` as root exited 4, moved both files out of the test
     folder, and created two `.bin` files with mode 600 in the quarantine
     folder (mode 700). `quarantine list` showed both entries with their
     original paths and rules.
   - `quarantine restore <marker id>` returned `XYLDARA_DEFENDER_RESTORE
     ok=1`, put `marker.txt` back with its marker text, and left one entry.
     A second restore of the same id exited 3 with
     `xyldara-defender: quarantine entry not found`. `quarantine delete
     <hash id>` removed the stored bytes and metadata; the list was empty.
   - `integrity` reported `XYLDARA_DEFENDER_INTEGRITY ok=1 checked=29
     mismatches=0 missing=0` (rc 0). Appending one line to
     `/usr/lib/os-release` produced `XYLDARA_DEFENDER_MISMATCH
     path=/usr/lib/os-release expected=... actual=...` and
     `ok=0 checked=29 mismatches=1` (rc 4); restoring the file made the
     check pass again.
   - Appending one byte to `/etc/xyldara/defender/signatures.json` made
     `scan` print `xyldara-defender: signature database is not trusted:
     signature is not valid for any trusted key` (rc 3); restoring the file
     made the scan pass again.
   - `log` showed `scan`, `quarantine`, `restore`, `delete`, and `integrity`
     events. `xyldara-defender bogus` and `xyldara-defender scan` (no path)
     exited 2; `quarantine restore q-does-not-exist` exited 3.
2. **Defender window check** (root labwc desktop, Qt Quick, frame
   `(139, 82, 1140, 667)`; scan folder
   `/home/xyldara/defender-demo` with `hash.txt`, `marker.txt`, and
   `clean/note.txt`):
   - The window started and printed `XYLDARA_DEFENDER_READY version=0.1.0
     signatureRules=3 integrityFiles=29 scanPath=/home/xyldara/defender-demo`
     (diff 6.9% vs the desktop for the scan result, saved as
     `xyldara-defender.png` for the initial window).
   - **Scan** (screen 1068,190) printed `XYLDARA_DEFENDER_SCAN files=3
     threats=2 clean=0`; the window listed two detections with crimson
     **Quarantine** buttons (3133 red pixels in each button box, diff 6.9%
     vs the initial window, saved as `xyldara-defender-scan.png`).
   - **Quarantine** on row 0 (screen 676,294) printed
     `XYLDARA_DEFENDER_QUARANTINE id=q1798744686-9d3e
     original=/home/xyldara/defender-demo/hash.txt rule=XYD-TEST-HASH`; the
     window moved `hash.txt` to the Quarantine panel with a **Restore**
     button and a green status `Quarantined hash.txt.` (green status pixels
     473, row 1 button red 0, diff 5.8%, saved as
     `xyldara-defender-quarantined.png`).
   - **Restore** on quarantine row 0 (screen 1054,294) printed
     `XYLDARA_DEFENDER_RESTORE ok=1 id=q1798744686-9d3e
     path=/home/xyldara/defender-demo/hash.txt`; the test found `hash.txt`
     back in the scan folder, the Quarantine panel was empty again, and the
     status was green `Restored hash.txt.` (green pixels 393, diff 2.2%,
     saved as `xyldara-defender-restored.png`).
   - **Integrity check** (screen 936,190) printed
     `XYLDARA_DEFENDER_INTEGRITY ok=1 checked=29 mismatches=0 missing=0`;
     the status was green `Integrity check passed: 29 files verified.`
     (green pixels 869, 1537 changed footer pixels vs the restored window,
     saved as `xyldara-defender-integrity.png`).
   - Alt+F4 closed the window and returned to the desktop (diff 0.0%, saved
     as `xyldara-defender-desktop-back.png`).

The window test used the test folder `/home/xyldara/defender-demo` and the
test signature database from the live ISO. Evidence:
`docs/test-evidence/linux-iso-boot-0.7.0.json` and
`docs/test-evidence/linux-iso-boot-0.7.0-serial.log`. Screenshots:
`docs/screenshots/xyldara-defender-0.7.0.png` (initial window),
`xyldara-defender-scan-0.7.0.png`, `xyldara-defender-quarantined-0.7.0.png`,
`xyldara-defender-restored-0.7.0.png`,
`xyldara-defender-integrity-0.7.0.png`, and
`xyldara-defender-desktop-back-0.7.0.png`.

## Limits (0.1)

- The live signature database is a test set (3 rules), not a malware feed;
  there is no signature update service and no online reputation lookup.
- Pattern rules are plain ASCII substring matches in files up to 4 MiB; there
  is no regular-expression engine, archive unpacking, or memory scanning.
- Files larger than 4 MiB are checked only by SHA-256 hash rules.
- The integrity baseline covers 29 files, not the whole system; verify it
  from a trusted source in a real deployment.
- The quarantine, log, and state folder are in RAM on the live ISO and last
  for the live session.
- Quarantine changes need root. A normal user can scan and read `info`,
  `signatures`, `integrity`, and `log`, but cannot quarantine, restore, or
  delete entries.
- There is no firewall UI, real-time protection, scheduled scan, boot-time
  scan, notification service, delete button in the window, or Start launcher
  row. Start the window from a shell or the desktop entry.
