# Xyldara Security 0.1

Xyldara Security is the **Security testing** roadmap item of 0.9.0. It is a
local, read-only security audit for XYLDARA OS: it checks account records,
file permissions, kernel hardening settings, TCP listeners, trusted signing
keys, and remote login tools, and reports each check as pass or fail.

The tool changes no system setting and uploads nothing. It reads files under
`/etc`, `/usr/local/bin`, `/usr/share/xyldara`, `/proc/sys/kernel`,
`/proc/net/tcp`, and `/proc/net/tcp6` only. It is not a vulnerability
scanner, a malware scanner (that is Xyldara Defender), or a compliance
benchmark.

## Sources

| Path | Purpose |
| --- | --- |
| `linux/security/CMakeLists.txt` | Qt 6 Gui/Qml/Quick build, binary `xyldara-security` |
| `linux/security/src/main.cpp` | checks, system snapshot, CLI, QML backend, markers |
| `linux/security/qml/main.qml` | Xyldara Security window (system, audit summary, 14 checks) |
| `linux/security/qml/SecurityButton.qml` | Window button component |
| `linux/security/qml/XyldaraEmblem.qml` | XYLDARA OS emblem |
| `linux/archiso/profile/airootfs/etc/sysctl.d/80-xyldara-security.conf` | Security baseline: `kernel.dmesg_restrict=1`, `kernel.kptr_restrict=1`, `kernel.yama.ptrace_scope=1` |
| `linux/archiso/profile/airootfs/usr/share/applications/xyldara-security.desktop` | Desktop entry |

## How it works

### Checks

There are 14 checks in five groups. Every check returns `name`, `label`,
`category`, `detail`, and `ok`. The audit passes only when all 14 checks
pass.

| # | Name | Category | Label | Pass rule | Live ISO value |
| --- | --- | --- | --- | --- | --- |
| 1 | `root_password` | accounts | Root account has a password hash | `/etc/shadow` has a `root` hash that starts with `$` | `yescrypt` |
| 2 | `empty_passwords` | accounts | No account has an empty password | no empty password field in `/etc/shadow` or `/etc/passwd` | `0 empty of 23` |
| 3 | `uid0_accounts` | accounts | Only root has UID 0 | exactly one UID 0 entry and it is `root` | `root only` |
| 4 | `shadow_permissions` | accounts | `/etc/shadow` is private to root | regular file, owner `root`, no group or other mode bits | `mode 600, root` |
| 5 | `xyldara_groups` | accounts | xyldara is not in an admin group | `xyldara` is not in `wheel`, `sudo`, `root`, `admin`, `adm`, or `staff` | `not in wheel/sudo` |
| 6 | `world_writable` | files | No world-writable files in system paths | no world-writable regular file under `/etc`, `/usr/local/bin`, `/usr/share/xyldara` (symlinks skipped) | `0 files` |
| 7 | `suid_safe` | files | SUID/SGID binaries are safe | at least one SUID/SGID regular file in `/usr/bin`, `/usr/sbin`, `/usr/local/bin`, and all are owned by `root` with no world-write bit | `15 binaries` |
| 8 | `home_permissions` | files | `/home/xyldara` is private | directory owned by uid 1000 (`xyldara`), no group or other mode bits | `mode 700, xyldara` |
| 9 | `trusted_keys` | keys | Trusted keys are root-owned and read-only | at least three `*.pem` files under `/etc/xyldara/*/trusted`, all regular, owner `root`, no group or other write bit, and none contains a private key | `3 public keys` (Defender, Store, XYR) |
| 10 | `aslr` | kernel | ASLR is enabled | `/proc/sys/kernel/randomize_va_space` is `2` | `value 2` |
| 11 | `dmesg_restrict` | kernel | Kernel logs are root-only | `/proc/sys/kernel/dmesg_restrict` is `1` | `value 1` |
| 12 | `kptr_restrict` | kernel | Kernel pointers are hidden | `/proc/sys/kernel/kptr_restrict` is `1` or `2` | `value 1` |
| 13 | `listening_sockets` | network | No unexpected TCP listeners | every `LISTEN` socket in `/proc/net/tcp` and `/proc/net/tcp6` is either loopback or on port 53/5355 (systemd-resolved DNS/LLMNR) | `2 non-loopback (5355)` |
| 14 | `remote_login` | network | No SSH server is installed | no `sshd` in `/usr/bin`, `/usr/sbin`, `/usr/local/bin`, `/usr/local/sbin`, or `PATH` | `no sshd binary` |

Notes:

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

## Command line

```
xyldara-security                                 open the Xyldara Security window
xyldara-security version
xyldara-security info [--json]                   system snapshot
xyldara-security audit [--json]                  14 local security checks
xyldara-security report [--json]                 system snapshot and 14 checks
```

Exit codes: 0 ok (all checks pass), 2 usage error, 3 operation failed,
4 at least one check failed.

With `--json` the tool prints one JSON object:

- `info`: `{ok, tool, system}`
- `audit`: `{ok, tool, checks, passed, failed, duration_ms}`
- `report`: `{ok, tool, system, checks, passed, failed, duration_ms}`

`tool` is `{name: "Xyldara Security", version: "0.1.0", preview: true,
read_only: true, local_only: true}`. `system` has `os`, `hostname`, `kernel`,
`architecture`, `accounts`, `uid0_accounts`, `suid_files`, and
`trusted_keys`. Each entry in `checks` has `name`, `label`, `category`,
`detail`, and `ok` (boolean). `category` is `accounts`, `files`, `keys`,
`kernel`, or `network`.

`xyldara-security report` prints text lines:

```
XYLDARA_SECURITY_INFO name="Xyldara Security" version=0.1.0
XYLDARA_SECURITY_SYSTEM hostname=xyldara-live kernel=<kernel> arch=x86_64 os="<OS>" accounts=2 uid0=1 suid=15 trusted_keys=3
XYLDARA_SECURITY_CHECK name=root_password category=accounts state=pass detail="yescrypt"
... (14 XYLDARA_SECURITY_CHECK lines)
XYLDARA_SECURITY_REPORT ok=1 passed=14 failed=0 duration_ms=<D>
```

`info` prints the INFO and SYSTEM lines; `audit` prints the INFO, the check
lines, and the REPORT line.

## Xyldara Security window

`xyldara-security` with no arguments opens a Qt Quick window (1000×560) on
labwc:

- Header: emblem, "Xyldara Security", pill `0.1.0 Preview`, and
  "Local only · read-only".
- **System / Audit** panel (left): HOST, KERNEL, OS, ARCH, ACCOUNTS, UID 0,
  SUID FILES, TRUSTED KEYS; then CHECKS (14), PASSED, FAILED, and RESULT.
- **Checks** panel (right): 14 rows (category, label, detail, PASS/FAIL
  badge) and the **Run audit** button. Rows show `—` until the button is
  clicked.
- Footer: green status text, or red on errors; right side shows
  `Read-only · local only`.

At startup the window runs `info` only (fast) and shows the system facts.
**Run audit** runs `report` (all 14 checks plus a fresh system read) and
fills the rows with details and PASS badges.

Window-local coordinates (content origin on the 1280×800 desktop is screen
(140, 108)):

| Element | Window position | Screen |
| --- | --- | --- |
| **Run audit** button | 372..552, 428..462 | center (602, 553) |
| Check badges | 916..972, 108..520 | 1056..1112, 216..520 |
| Footer status text | 24..744, 516..560 | 164..884, 624..668 |

Markers on standard output: `XYLDARA_SECURITY_READY version=0.1.0 checks=14
accounts=2 uid0=1 suid=15 trusted_keys=3` once at startup,
`XYLDARA_SECURITY_RUN ok=1 passed=14 failed=0 duration_ms=<D>` for each audit
run, and `XYLDARA_SECURITY_ERROR <message>` on a backend or QML failure.

The backend call is synchronous (the audit takes well under a second) and
the window shows `Running security audit...` in the footer. Results stay in
memory only.

## Build integration

- `linux/scripts/build-iso.sh` builds `linux/security` with `build_component`,
  installs the binary in `/usr/local/bin`, the QML files in
  `/usr/share/xyldara/security/`, and the desktop entry
  `xyldara-security.desktop`; it adds the `yee-security` compatibility alias
  and verifies the binary, desktop entry, QML files, and the sysctl baseline
  file.
- `linux/scripts/build-defender-db.sh` adds `xyldara-security` and
  `/usr/share/xyldara/security/main.qml` to the signed Defender integrity
  baseline, which now covers 28 files.

## Tests

The QEMU/OVMF test `tests/test-iso-boot.py` has two Xyldara Security
checks (`names[88]` and `names[89]`); both passed in the 90/90 run
(`1332.66 s`, ISO SHA-256 `3f9b7e67ad55968521750ba1448601d5bc7f206c6abea7ed107e72f9fc21d76d`):

1. **Security CLI check** (run from the serial root shell):
   Xyldara Security CLI: 14 checks passed in 11.6 ms on 2 login accounts (UID
   0: root), 15 SUID/SGID binaries, 3 trusted keys: yescrypt, shadow mode 600,
   root, 0 files, mode 700, xyldara, kernel value 2/value 1/value 1, listeners
   2 non-loopback (5355), no sshd binary; non-root report: 12 passed, 2 shadow
   checks failed (rc 4); usage errors exit 2

2. **Security window check** (root labwc desktop, Qt Quick):
   Xyldara Security window (frame (139, 82, 1140, 667), Qt Quick): ready
   (system facts, 14 check rows pending, green status 861, diff 26.2% vs
   desktop); Run audit (screen 602,553) passed all 14 checks with PASS badges
   (badge pixels changed 13394, detail pixels changed 2820, green status 603,
   diff 2.3% vs initial); Alt+F4 closed the window and returned to the desktop
   (diff 0.0%)

The CLI check saves the parsed report as
`docs/test-evidence/security-0.7.0.json` (the QEMU artifact
`xyldara-security-report.json`).

Screenshots from that run:

- `docs/screenshots/xyldara-security-0.7.0.png`: initial window (SYSTEM
  facts, 14 check rows with `—` placeholder and grey badges, green
  `Ready. 14 security checks. Press Run audit.`).
- `docs/screenshots/xyldara-security-run-0.7.0.png`: after **Run audit**
  (details and green PASS badges in all 14 rows, green `All 14 security
  checks passed.`).
- `docs/screenshots/xyldara-security-desktop-back-0.7.0.png`: desktop after
  Alt+F4 closed the window.

## Limits (0.1)

- The audit checks 14 specific items only. It is not a vulnerability scan, a
  malware scan, a firewall test, a network port scan, a password-strength
  audit, or a compliance certification. Xyldara Defender covers signature
  scans and file integrity.
- The tool is read-only. It reports findings and does not fix them.
- The `world_writable` check scans only `/etc`, `/usr/local/bin`, and
  `/usr/share/xyldara`. The `suid_safe` check scans only `/usr/bin`,
  `/usr/sbin`, and `/usr/local/bin`. The `trusted_keys` check requires at
  least three `*.pem` keys under `/etc/xyldara/*/trusted`.
- A non-root run cannot read `/etc/shadow`, so two account checks fail. Run
  `xyldara-security report` as root for the complete audit.
- `listening_sockets` allows ports 53 and 5355 on non-loopback addresses for
  systemd-resolved. It reports TCP listeners only (`/proc/net/tcp` and
  `/proc/net/tcp6`), not UDP sockets or processes.
- The window has one action (**Run audit**), no Refresh button, no history,
  and no export button; it is not in the Start launcher. A non-root window
  session and real hardware are not tested.
