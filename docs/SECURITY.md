# Xyldara Security 0.2

Xyldara Security is the **Security testing** roadmap item of 0.9.0. It is a
local, read-only security audit for XYLDARA OS: it checks account records,
file permissions, kernel hardening settings, TCP listeners, trusted signing
keys, and remote login tools, and reports each check as pass or fail.
Version 0.2 adds **scheduled audits** (a daily systemd timer) and an
**audit history** (one line per audit run).

The tool changes no system setting and uploads nothing. It reads files under
`/etc`, `/usr/local/bin`, `/usr/share/xyldara`, `/proc/sys/kernel`,
`/proc/net/tcp`, and `/proc/net/tcp6` only. Every audit run appends one
line to `/var/lib/xyldara/security/history.jsonl` (the history file only;
the last 200 runs are kept). It is not a vulnerability scanner, a malware
scanner (that is Xyldara Defender), or a compliance benchmark.

## Sources

| Path | Purpose |
| --- | --- |
| `linux/security/CMakeLists.txt` | Qt 6 Gui/Qml/Quick build, binary `xyldara-security` |
| `linux/security/src/main.cpp` | checks, system snapshot, history, schedule, CLI, QML backend, markers |
| `linux/security/qml/main.qml` | Xyldara Security window (system, audit summary, schedule and history, 14 checks) |
| `linux/security/qml/SecurityButton.qml` | Window button component |
| `linux/security/qml/XyldaraEmblem.qml` | XYLDARA OS emblem |
| `linux/archiso/profile/airootfs/etc/sysctl.d/80-xyldara-security.conf` | Security baseline: `kernel.dmesg_restrict=1`, `kernel.kptr_restrict=1`, `kernel.yama.ptrace_scope=1` |
| `linux/archiso/profile/airootfs/etc/systemd/system/xyldara-security-audit.service` | Oneshot scheduled audit service |
| `linux/archiso/profile/airootfs/etc/systemd/system/xyldara-security-audit.timer` | Daily timer (`OnCalendar=daily`) |
| `linux/archiso/profile/airootfs/etc/systemd/system/timers.target.wants/xyldara-security-audit.timer` | Enables the timer at boot |
| `linux/archiso/profile/airootfs/usr/share/applications/xyldara-security.desktop` | Desktop entry |

## How it works

### Checks

There are 14 checks in five groups. Every check returns `name`, `label`,
`category`, `detail`, and `ok`. The audit passes only when all 14 checks
pass.

| # | Name | Category | Label | Pass rule | Live ISO value |
| --- | --- | --- | --- | --- | --- |
| 1 | `root_password` | accounts | Root account has a password hash (live); Root account is locked (installed) | live: `/etc/shadow` has a `root` hash that starts with `$`; installed: the hash is locked (`!` or `*`) and `/etc/xyldara/install.json` records `root_locked: true` and the chosen user | live: `yescrypt`; installed: `locked (user alice)` |
| 2 | `empty_passwords` | accounts | No account has an empty password | no empty password field in `/etc/shadow` or `/etc/passwd` | `0 empty of 23` |
| 3 | `uid0_accounts` | accounts | Only root has UID 0 | exactly one UID 0 entry and it is `root` | `root only` |
| 4 | `shadow_permissions` | accounts | `/etc/shadow` is private to root | regular file, owner `root`, no group or other mode bits | `mode 600, root` |
| 5 | `xyldara_groups` | accounts | live: xyldara is not in an admin group; installed: `<user>` is in the `wheel` admin group | live: `xyldara` is not in `wheel`, `sudo`, `root`, `admin`, `adm`, or `staff`; installed: the chosen user is in `wheel` and no other regular login user (UID >= 1000, not 65534) is in an admin group | live: `not in wheel/sudo`; installed: `alice in wheel` |
| 6 | `world_writable` | files | No world-writable files in system paths | no world-writable regular file under `/etc`, `/usr/local/bin`, `/usr/share/xyldara` (symlinks skipped) | `0 files` |
| 7 | `suid_safe` | files | SUID/SGID binaries are safe | at least one SUID/SGID regular file in `/usr/bin`, `/usr/sbin`, `/usr/local/bin`, and all are owned by `root` with no world-write bit | `15 binaries` |
| 8 | `home_permissions` | files | live: `/home/xyldara` is private; installed: `<home>` is private | live: directory owned by uid 1000 (`xyldara`), no group or other mode bits; installed: the chosen user's home directory from `/etc/passwd` (`/home/alice`), owned by that user, no group or other mode bits | live: `mode 700, xyldara`; installed: `mode 700, alice` |
| 9 | `trusted_keys` | keys | Trusted keys are root-owned and read-only | at least three `*.pem` files under `/etc/xyldara/*/trusted`, all regular, owner `root`, no group or other write bit, and none contains a private key | `3 public keys` (Defender, Store, XYR) |
| 10 | `aslr` | kernel | ASLR is enabled | `/proc/sys/kernel/randomize_va_space` is `2` | `value 2` |
| 11 | `dmesg_restrict` | kernel | Kernel logs are root-only | `/proc/sys/kernel/dmesg_restrict` is `1` | `value 1` |
| 12 | `kptr_restrict` | kernel | Kernel pointers are hidden | `/proc/sys/kernel/kptr_restrict` is `1` or `2` | `value 1` |
| 13 | `listening_sockets` | network | No unexpected TCP listeners | every `LISTEN` socket in `/proc/net/tcp` and `/proc/net/tcp6` is either loopback or on port 53/5355 (systemd-resolved DNS/LLMNR) | `2 non-loopback (5355)` |
| 14 | `remote_login` | network | No SSH server is installed | no `sshd` in `/usr/bin`, `/usr/sbin`, `/usr/local/bin`, `/usr/local/sbin`, or `PATH` | `no sshd binary` |

Notes:

- **Installed systems:** the audit reads `/etc/xyldara/install.json` (written
  by the installer) to find the installed account policy. When the manifest
  exists, the three account and home checks use the chosen user, that user's
  admin group (`wheel`), the user's home directory, and the locked-root flag.
  On the live ISO there is no manifest, so the preview policy stays active
  (hashed root, account `xyldara` not in an admin group, `/home/xyldara`
  owned by uid 1000). The check name `xyldara_groups` is kept for report
  compatibility in both modes. The window shows the installed labels and
  details after **Run audit**.
- The shadow-reading checks (`root_password`, `empty_passwords`) need root.
  A non-root run cannot read `/etc/shadow`; those two checks fail with
  `cannot read /etc/shadow (run as root)`, the other 12 checks still run,
  and `audit`/`report` exit 4.
- The kernel baseline file `/etc/sysctl.d/80-xyldara-security.conf` sets
  `kernel.kptr_restrict = 1`. The kernel default is `0`; systemd-sysctl
  applies the file at boot. `kernel.dmesg_restrict` and
  `kernel.yama.ptrace_scope` are already `1` in the Arch kernel and are
  also written in the file.
- `listening_sockets` allows port 53 and 5355 on non-loopback addresses
  because systemd-resolved listens for LLMNR on `0.0.0.0:5355` and
  `[::]:5355` in the live image. Any other non-loopback port fails the
  check.
- `world_writable` is a quick check of the main system paths, not a
  whole-disk scan. It skips symlinks and non-regular files.

### System snapshot

Read-only facts for the window and `info`: OS pretty name, hostname, kernel
release, architecture, number of login accounts in `/etc/passwd` (accounts
whose shell is not `nologin`/`false`/`sync`/`shutdown`/`halt`), UID 0
account count, SUID/SGID binary count, and trusted public key count.

### Audit history

Every audit run (CLI `audit`, the window **Run audit** button, and the
scheduled service) appends one JSON line to
`/var/lib/xyldara/security/history.jsonl`:

```json
{"time":"2027-01-01T03:30:00Z","source":"scheduled","passed":14,"failed":0,"ok":true,"duration_ms":120.5}
```

- `source` is `cli`, `window`, or `scheduled` (the service runs
  `xyldara-security audit --source scheduled`).
- The file keeps the last 200 runs (oldest entries are dropped).
- `xyldara-security history` lists entries newest first (default limit 10):
  `--json` prints `{ok, tool, path, total, count, entries}`; `--limit N`
  sets the count (1..200); `--clear` removes the file.
- `xyldara-security audit --no-save` runs the checks without adding an
  entry. `report` never adds an entry.
- A non-root run cannot write `/var/lib/xyldara/security/`; the checks
  still run, the entry is not saved (`saved: false`), and the exit code is
  unchanged.
- The history file path can be changed with the `XYLDARA_SECURITY_HISTORY`
  environment variable (used for tests).

### Scheduled audit

- `xyldara-security-audit.timer` (`OnCalendar=daily`, `Persistent=false`)
  triggers `xyldara-security-audit.service` once a day.
- `xyldara-security-audit.service` is a oneshot service that runs
  `/usr/local/bin/xyldara-security audit --source scheduled` and treats
  exit code 4 (a failed check) as a successful service run
  (`SuccessExitStatus=4`); the check results stay in the journal and the
  history file.
- The timer is enabled through
  `/etc/systemd/system/timers.target.wants/xyldara-security-audit.timer`, so
  it is active at boot. The service does not run at boot; the first run is
  at the next daily trigger (or manual `systemctl start
  xyldara-security-audit.service`).
- `info --json` and the window read the timer state with
  `systemctl show xyldara-security-audit.timer -p ActiveState -p
  NextElapseUSecRealtime`: `schedule` has `unit`, `service`, `calendar`
  (`daily`), `enabled`, `active`, and `next`.

## Command line

```
xyldara-security                                 open the Xyldara Security window
xyldara-security version
xyldara-security info [--json]                   system snapshot, schedule, history
xyldara-security audit [--json] [--no-save] [--source cli|scheduled]
                                                 14 local security checks; saves one history line
xyldara-security report [--json]                 system snapshot and 14 checks (no history line)
xyldara-security history [--json] [--limit N] [--clear]
                                                 audit history, newest first (default limit 10)
```

Exit codes: 0 ok (all checks pass), 2 usage error, 3 operation failed
(history clear could not remove the file), 4 at least one check failed.

With `--json` the tool prints one JSON object:

- `info`: `{ok, tool, system, history, schedule}`
- `audit`: `{ok, tool, checks, passed, failed, duration_ms, history}`
  where `history` is `{saved, no_save, entries, source}`
- `report`: `{ok, tool, system, checks, passed, failed, duration_ms}`
- `history`: `{ok, tool, path, total, count, entries}` (`--clear` prints
  `{ok, tool, cleared, path, total: 0, count: 0, entries: []}`)

`tool` is `{name: "Xyldara Security", version: "0.2.0", preview: true,
read_only: true, local_only: true, history: true, scheduled: true}`.
`system` has `os`, `hostname`, `kernel`, `architecture`, `accounts`,
`uid0_accounts`, `suid_files`, and `trusted_keys`. `history` in `info` is
`{path, total, last}` (`last` is the newest entry or `null`). Each entry in
`checks` has `name`, `label`, `category`, `detail`, and `ok` (boolean).
`category` is `accounts`, `files`, `keys`, `kernel`, or `network`.

`xyldara-security report` prints text lines:

```
XYLDARA_SECURITY_INFO name="Xyldara Security" version=0.2.0
XYLDARA_SECURITY_SYSTEM hostname=xyldara-live kernel=<kernel> arch=x86_64 os="<OS>" accounts=2 uid0=1 suid=15 trusted_keys=3
XYLDARA_SECURITY_CHECK name=root_password category=accounts state=pass detail="yescrypt"
... (14 XYLDARA_SECURITY_CHECK lines)
XYLDARA_SECURITY_REPORT ok=1 passed=14 failed=0 duration_ms=<D>
```

`info` prints the INFO and SYSTEM lines. `audit` prints the INFO, the check
lines, the REPORT line, and then
`XYLDARA_SECURITY_HISTORY_SAVED saved=<1|0> entries=<N> source=<source>`.
`history` prints:

```
XYLDARA_SECURITY_HISTORY entries=3 shown=3
XYLDARA_SECURITY_HISTORY_ENTRY index=1 time=<ISO-8601 UTC> source=cli passed=14 failed=0 ok=1 duration_ms=<D>
... (one line per shown entry, newest first)
XYLDARA_SECURITY_HISTORY_END entries=3
```

`history --clear` prints
`XYLDARA_SECURITY_HISTORY_CLEARED ok=1 path="<path>"`.

## Xyldara Security window

`xyldara-security` with no arguments opens a Qt Quick window (1000×560) on
labwc:

- Header: emblem, "Xyldara Security", pill `0.2.0 Preview`, and
  "Local only · read-only".
- **System / Audit / Schedule** panel (left): HOST, KERNEL, OS, ARCH,
  ACCOUNTS, UID 0, SUID FILES, TRUSTED KEYS; CHECKS (14), PASSED, FAILED,
  RESULT; and SCHEDULE (`daily · active`), HISTORY (`N recorded`), and LAST
  AUDIT (`All passed · 14/14` or `—`).
- **Checks** panel (right): 14 rows (category, label, detail, PASS/FAIL
  badge) and the **Run audit** button. Rows show `—` until the button is
  clicked.
- Footer: green status text, or red on errors; right side shows
  `Read-only · local only`.

At startup the window runs `info` only (fast) and shows the system facts,
the timer state, and the history summary. **Run audit** runs the 14 checks
plus a fresh system read, fills the rows with details and PASS badges, and
appends one history entry (`source: "window"`); the HISTORY and LAST AUDIT
values update.

Window-local coordinates (content origin on the 1280×800 desktop is screen
(140, 108)):

| Element | Window position | Screen |
| --- | --- | --- |
| **Run audit** button | 372..552, 428..462 | center (602, 553) |
| Check badges | 916..972, 108..520 | 1056..1112, 216..520 |
| Schedule / history rows | 136..432, 432..497 | 160..456, 540..605 |
| Footer status text | 24..744, 516..560 | 164..884, 624..668 |

Markers on standard output: `XYLDARA_SECURITY_READY version=0.2.0 checks=14
accounts=2 uid0=1 suid=15 trusted_keys=3 history=<N> schedule=<enabled|disabled>`
once at startup, `XYLDARA_SECURITY_RUN ok=1 passed=14 failed=0
duration_ms=<D> history=<N>` for each audit run, and
`XYLDARA_SECURITY_ERROR <message>` on a backend or QML failure.

The backend call is synchronous (the audit takes well under a second) and
the window shows `Running security audit...` in the footer. Check results
stay in memory; the history summary comes from the history file.

## Build integration

- `linux/scripts/build-iso.sh` builds `linux/security` with `build_component`,
  installs the binary in `/usr/local/bin`, the QML files in
  `/usr/share/xyldara/security/`, and the desktop entry
  `xyldara-security.desktop`; it adds the `yee-security` compatibility alias
  and verifies the binary, desktop entry, QML files, the sysctl baseline
  file, the audit service and timer units, and the enabled timer symlink.
- `linux/scripts/build-defender-db.sh` adds `xyldara-security` and
  `/usr/share/xyldara/security/main.qml` to the signed Defender integrity
  baseline, which covers 29 files.

## Tests

The 1.0.0 QEMU/OVMF test `tests/test-iso-boot.py` has three Xyldara Security
checks (`names[88]`, `names[89]`, and `names[92]`); all three passed in the
97/97 run (`1546.3 s`, ISO SHA-256 `831ee50c8d5ce84f53205c967728da5440246640ec360ad531129d476a6e78b5`):

1. **CLI check** (run from the serial root shell):

   Xyldara Security CLI: 14 checks passed in 13.3 ms on 2 login accounts (UID 0:
   root), 15 SUID/SGID binaries, 3 trusted keys: yescrypt, shadow mode 600,
   root, 0 files, mode 700, xyldara, kernel value 2/value 1/value 1, listeners
   2 non-loopback (5355), no sshd binary; non-root report: 12 passed, 2 shadow
   checks failed (rc 4); usage errors exit 2

2. **Window check** (root desktop session, QMP mouse click and Alt+F4):

   Xyldara Security window (frame (139, 82, 1140, 667), Qt Quick): ready
   (system facts, 14 check rows pending, green status 861, diff 26.3% vs
   desktop); Run audit (screen 602,553) passed all 14 checks with PASS badges
   (badge pixels changed 13394, detail pixels changed 2820, history rows
   pixels changed 336, green status 603, diff 2.5% vs initial); Alt+F4 closed
   the window and returned to the desktop (diff 0.0%)

3. **Scheduled audit and history check** (serial root shell and `xyldara`
   user):

   Xyldara Security 0.2 scheduled audit and history: xyldara-security-
   audit.timer enabled and active (daily, next Sun 2027-01-03 00:00:00 UTC);
   starting xyldara-security-audit.service exited 0 and logged REPORT ok=1
   passed=14 failed=0 and HISTORY_SAVED saved=1 entries=2 source=scheduled;
   history after the window run and the timer: total 2 (newest scheduled, then
   window); CLI audit saved entry 3 (source cli); history --limit 1 returned
   the newest entry; text history listed 3 entries newest first; non-root
   audit: 12 passed, 2 failed, rc 4, no history saved; audit --no-save: rc 0,
   not saved; history --clear removed the file (total 0); info --json reports
   schedule daily/active and history path; usage errors exit 2

The installed boot check (`names[96]`) also runs `xyldara-security report
--json` on the installed disk and confirms 14/14 pass with the installed
account policy: `root_password` detail `locked (user alice)`, `xyldara_groups`
detail `alice in wheel`, `home_permissions` detail `mode 700, alice`. The
parsed installed report is saved as
[test-evidence/security-installed-1.0.0.json](test-evidence/security-installed-1.0.0.json).

The CLI check saves the parsed report as
[test-evidence/security-1.0.0.json](test-evidence/security-1.0.0.json).
The scheduled audit and history check saves the parsed history state as
[test-evidence/security-history-1.0.0.json](test-evidence/security-history-1.0.0.json).
The full run record is
[test-evidence/linux-iso-boot-1.0.0.json](test-evidence/linux-iso-boot-1.0.0.json)
and the serial log is
[test-evidence/linux-iso-boot-1.0.0-serial.log](test-evidence/linux-iso-boot-1.0.0-serial.log).

Screenshots:
[screenshots/xyldara-security-1.0.0.png](screenshots/xyldara-security-1.0.0.png)
(initial window: SYSTEM facts, SCHEDULE `daily · active`, HISTORY
`0 recorded`, LAST AUDIT `—`, 14 pending rows),
[screenshots/xyldara-security-run-1.0.0.png](screenshots/xyldara-security-run-1.0.0.png)
(after **Run audit**: PASS badges in all 14 rows, HISTORY `1 recorded`,
LAST AUDIT `All passed · 14/14`), and
[screenshots/xyldara-security-desktop-back-1.0.0.png](screenshots/xyldara-security-desktop-back-1.0.0.png)
(desktop after Alt+F4).

## Limits (0.2)

- The audit checks 14 specific items only. It is not a vulnerability scan, a
  malware scan, a firewall test, a network port scan, a password-strength
  audit, or a compliance certification. Xyldara Defender covers signature
  scans and file integrity.
- The checks are read-only. The tool reports findings and does not fix them.
  It writes only its own history file (`/var/lib/xyldara/security/history.jsonl`).
- The `world_writable` check scans only `/etc`, `/usr/local/bin`, and
  `/usr/share/xyldara`. The `suid_safe` check scans only `/usr/bin`,
  `/usr/sbin`, and `/usr/local/bin`. The `trusted_keys` check requires at
  least three `*.pem` keys under `/etc/xyldara/*/trusted`.
- A non-root run cannot read `/etc/shadow`, so two account checks fail, and
  it cannot write the history file (`saved: false`). Run `xyldara-security
  report` as root for the complete audit.
- `listening_sockets` allows ports 53 and 5355 on non-loopback addresses for
  systemd-resolved. It reports TCP listeners only (`/proc/net/tcp` and
  `/proc/net/tcp6`), not UDP sockets or processes.
- **Scheduled audit:** the timer runs once a day (`OnCalendar=daily`, no
  catch-up runs, `Persistent=false`) with no start-time randomization
  beyond the systemd default accuracy. No scheduled run at boot is tested:
  the test starts the oneshot service manually and checks the timer unit
  state and next trigger. On the live image the history is in RAM (overlay
  file system) and is lost at power off; no rotation, retention policy,
  export, or notification exists besides the 200-entry cap.
- **History:** the file has no signature or tamper protection; any root
  process can edit it. The window shows only the total, the last result,
  and the timer state (no history list, no Clear button). `history --clear`
  removes the whole file.
- The window has one action (**Run audit**), no Refresh button, and no
  export button; it is not in the Start launcher. A non-root window session
  and real hardware are not tested.
