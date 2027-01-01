# Xyldara Recovery 0.1

Xyldara Recovery is the **Recovery environment** roadmap item of 0.9.0. It
adds a recovery boot entry to the live ISO and a local, read-only recovery
environment: a text recovery console on tty1 and the `xyldara-recovery` CLI.

The recovery environment does not start the login manager or the desktop. It
checks the live system (boot mode, live root, memory, installed components,
trusted keys, the Xyldara Defender database and integrity baseline, the
security sysctl baseline, and enabled network services), prints the results,
and can write a report to a directory. It changes no system setting and
uploads nothing. It is not an installer and does not repair disks.

## Sources

| Path | Purpose |
| --- | --- |
| `linux/recovery/CMakeLists.txt` | Qt 6 Core build, binary `xyldara-recovery` (no Qt Quick window in 0.1) |
| `linux/recovery/src/main.cpp` | checks, system snapshot, CLI, export, text recovery console, markers |
| `linux/archiso/profile/efiboot/loader/entries/02-xyldara-recovery.conf` | systemd-boot entry `XYLDARA OS Recovery 0.1 (UEFI)` (kernel parameter `xyldara.recovery=1`) |
| `linux/archiso/profile/airootfs/root/.bash_profile` | starts `xyldara-recovery console` on tty1 when the kernel command line has `xyldara.recovery=1`, otherwise `xyldara-login` |

## How it works

### Boot entries

The ISO EFI partition has two systemd-boot entries:

| Sort key | Entry file | Title | Extra kernel parameter |
| --- | --- | --- | --- |
| 01 (default) | `01-xyldara-linux.conf` | `XYLDARA OS 0.7.0 Developer Preview (UEFI)` | none |
| 02 | `02-xyldara-recovery.conf` | `XYLDARA OS Recovery 0.1 (UEFI)` | `xyldara.recovery=1` |

The menu timeout is 3 seconds (`/loader/loader.conf`). The default entry boots
the normal desktop. The recovery entry boots the same live ISO with
`xyldara.recovery=1` added to the kernel command line.

`bootctl set-oneshot 02-xyldara-recovery.conf` selects the recovery entry for
the next boot only (the `LoaderEntryOneShot` UEFI variable); the test uses it
to boot the recovery entry without keyboard input at the boot menu.

### Recovery mode

On tty1, `/root/.bash_profile` reads `/proc/cmdline`:

- with `xyldara.recovery=1` and `/usr/local/bin/xyldara-recovery` present:
  it runs `xyldara-recovery console` and never starts `xyldara-login`;
- otherwise it starts `xyldara-login` as before.

The serial console (ttyS0) stays a plain root shell in both modes.

### Checks

There are 10 checks in four groups. Every check returns `name`, `label`,
`category`, `detail`, and `ok`. The diagnose passes only when all 10 checks
pass.

| # | Name | Category | Label | Pass rule | Live ISO value |
| --- | --- | --- | --- | --- | --- |
| 1 | `boot_mode` | system | Boot mode is detected | always passes; reports the mode from `/proc/cmdline` | `normal` (recovery entry: `recovery`) |
| 2 | `live_root` | system | The live root is an overlay on squashfs | `/` in `/proc/mounts` is `overlay` with `lowerdir=/run/archiso/airootfs` | `overlay on squashfs` |
| 3 | `memory` | system | Enough memory is available | `MemAvailable` in `/proc/meminfo` is at least 256 MiB | `<N> MiB available` |
| 4 | `components` | files | XYLDARA OS components are installed | all 13 binaries under `/usr/local/bin` exist and are executable (`shell`, `control`, `files`, `store`, `browser`, `defender`, `xyr`, `ai`, `perf`, `security`, `recovery`, `lockscreen`, `hwd`) | `13 binaries` |
| 5 | `desktop_config` | files | Desktop and login configuration is present | `/etc/xdg/labwc/rc.xml`, `/etc/xdg/labwc/autostart`, `/etc/xyldara-login/labwc/rc.xml`, `/etc/pam.d/xyldara-login` exist | `4 files` |
| 6 | `trusted_keys` | files | Trusted signing keys are present and public | at least three `*.pem` files under `/etc/xyldara/*/trusted`, all regular, owner `root`, no group or other write bit, and none contains a private key | `3 public keys` (Defender, Store, XYR) |
| 7 | `defender_db` | integrity | Defender database and integrity baseline are signed | `signatures.json`, `signatures.json.sig`, `integrity.sha256`, `integrity.sha256.sig` exist and are not empty; rules and baseline files are counted | `3 rules, 29 files` |
| 8 | `integrity` | integrity | System file integrity baseline verifies | `/usr/local/bin/xyldara-defender integrity --json` exits 0 with `ok: true` and `checked > 0` | `29 files verified` |
| 9 | `security_baseline` | config | Security sysctl baseline is installed | `/etc/sysctl.d/80-xyldara-security.conf` sets `kernel.kptr_restrict = 1` and `kernel.dmesg_restrict = 1` | `kptr_restrict=1` |
| 10 | `network_services` | config | Network services are enabled | `NetworkManager.service`, `systemd-resolved.service`, `xyldara-hwd.service` symlinks exist in `/etc/systemd/system/multi-user.target.wants` | `3 units enabled` |

Notes:

- The checks are read-only. `integrity` runs the existing Xyldara Defender
  binary; this works as root and as the non-root `xyldara` account (Defender
  logs only failed integrity runs).
- `boot_mode` reports the mode instead of failing: the same diagnostics run
  in the normal live system and in the recovery environment.

### System snapshot

Read-only facts for `info` and `report`: boot mode (`normal` or `recovery`),
recovery flag, kernel command line, OS pretty name, hostname, kernel release,
architecture, total and available memory in MiB, root file system type, and
uptime in seconds.

## Command line

```
xyldara-recovery version
xyldara-recovery help
xyldara-recovery info [--json]                 boot mode and system snapshot
xyldara-recovery diagnose [--json]             10 local recovery checks
xyldara-recovery report [--json]               system snapshot and 10 checks
xyldara-recovery export <dir>                  write recovery-report.json and recovery-report.txt
xyldara-recovery console                       text recovery console (tty1)
```

Exit codes: 0 ok (all checks pass, or export wrote both files), 2 usage error,
3 operation failed (export cannot write the directory), 4 at least one check
failed (`diagnose`, `report`).

With `--json` the tool prints one JSON object:

- `info`: `{ok, tool, system}`
- `diagnose`: `{ok, tool, checks, passed, failed, duration_ms}`
- `report`: `{ok, tool, system, checks, passed, failed, duration_ms}`

`tool` is `{name: "Xyldara Recovery", version: "0.1.0", preview: true,
read_only: true, local_only: true}`. `system` has `mode`, `recovery`,
`cmdline`, `os`, `hostname`, `kernel`, `architecture`, `memory_total_mib`,
`memory_available_mib`, `root_filesystem`, and `uptime_seconds`. Each entry in
`checks` has `name`, `label`, `category`, `detail`, and `ok` (boolean).
`category` is `system`, `files`, `integrity`, or `config`.

`xyldara-recovery report` prints text lines:

```
XYLDARA_RECOVERY_INFO name="Xyldara Recovery" version=0.1.0
XYLDARA_RECOVERY_SYSTEM hostname=xyldara-live kernel=<kernel> arch=x86_64 mode=normal os="<OS>" memory_total_mib=<T> memory_available_mib=<A> root=overlay
XYLDARA_RECOVERY_CHECK name=boot_mode category=system state=pass detail="normal"
... (10 XYLDARA_RECOVERY_CHECK lines)
XYLDARA_RECOVERY_REPORT ok=1 passed=10 failed=0 duration_ms=<D>
```

`info` prints the INFO and SYSTEM lines; `diagnose` prints the INFO, the check
lines, and the REPORT line.

`export <dir>` creates the directory if needed and writes
`recovery-report.json` (the `report --json` object) and `recovery-report.txt`
(the text lines). It prints
`XYLDARA_RECOVERY_EXPORT dir=<dir> files=2`. If the directory cannot be
created or written, it prints an error and exits 3.

## Recovery console

`xyldara-recovery console` is the text-mode recovery environment on tty1 in
the recovery boot entry. It clears the screen, writes
`XYLDARA_RECOVERY_CONSOLE_READY mode=recovery version=0.1.0 checks=10` to
syslog and `/dev/kmsg`, and shows a numbered menu:

```
================================================================
  XYLDARA OS Recovery 0.1  -  recovery environment
  Local only. Read-only diagnostics. No changes are made.
================================================================
  [1] System information
  [2] Run diagnostics (10 checks)
  [3] Verify system files (Xyldara Defender integrity)
  [4] Export recovery report to /tmp/xyldara-recovery-report
  [5] Open a root shell
  [6] Reboot
  [7] Power off
Choice: 
```

Each action prints its result and `Press Enter to return to the recovery
menu.` Action 3 prints
`XYLDARA_RECOVERY_INTEGRITY ok=1 verified=29 mismatch=0 missing=0` (or
`ok=0` with mismatch and missing counts on failure). Action 4 writes the two
report files to `/tmp/xyldara-recovery-report` and prints the export marker.

The console is line-based (type a number, press Enter). It has no graphics,
so it works when the desktop does not. The serial console remains a separate
root shell.

## Build integration

- `linux/scripts/build-iso.sh` builds `linux/recovery` with `build_component`,
  installs `/usr/local/bin/xyldara-recovery`, adds the `yee-recovery`
  compatibility alias, and verifies both paths.
- `linux/archiso/profile/efiboot/loader/entries/02-xyldara-recovery.conf` is
  copied to the ISO `loader/entries` and the EFI system partition by the
  existing loader entry loop; it is the second systemd-boot menu entry.
- `linux/scripts/build-defender-db.sh` adds `usr/local/bin/xyldara-recovery`
  to the signed Defender integrity baseline, which now covers 29 files.

## Tests

The QEMU/OVMF test `tests/test-iso-boot.py` has two Xyldara Recovery
checks (`names[90]` and `names[91]`); both passed in the 93/93 run
(`1406.31 s`, ISO SHA-256 `ce31c12f7063f60734929709118eefa0427fb8b474509d82e1f76ad8d212aa6b`):

1. **Recovery CLI check** (run from the serial root shell):
   Xyldara Recovery CLI: 10 checks passed in 35.2 ms in normal mode (overlay
   on squashfs, 1067 MiB available, 13 binaries, 4 files, 3 public keys, 3
   rules, 29 files, 29 files verified, kptr_restrict=1, 3 units enabled); boot
   entry 02-xyldara-recovery.conf present on the ISO; export wrote 2 files;
   non-root xyldara diagnose 10/10; usage errors exit 2 and a non-root export
   to /root fails with exit 3

2. **Recovery boot check** (a second QEMU boot with the same OVMF variables
   after `bootctl set-oneshot 02-xyldara-recovery.conf`):
   second boot with systemd-boot one-shot 02-xyldara-recovery.conf: boot
   marker=True, serial shell=True, kernel cmdline xyldara.recovery=1=True,
   bootctl Current Entry 02-xyldara-recovery.conf=True; xyldara-recovery info
   mode=recovery=True; diagnose 10/10 (boot_mode='recovery', rc 0)=True; no
   desktop processes and 1 recovery console process=True; journal
   XYLDARA_RECOVERY_CONSOLE_READY=True; tty1 recovery console screendump
   (bright pixels 10891, diff 100.0% vs desktop)=True; choice '2' + Enter
   changed 34346 pixels=True; serial poweroff exit 0 in 1.8 s=True

The CLI check saves the parsed report as
`docs/test-evidence/recovery-0.7.0.json` (the QEMU artifact
`xyldara-recovery-report.json`).

Screenshots from that run:

- `docs/screenshots/xyldara-recovery-console-0.7.0.png`: the tty1 text
  recovery console in the recovery boot entry (menu with options 1-7 and
  the `Choice:` prompt).
- `docs/screenshots/xyldara-recovery-diagnostics-0.7.0.png`: after typing
  `2` and Enter, the console shows the 10 checks (all pass,
  `boot_mode="recovery"`, `29 files verified`) and the
  `XYLDARA_RECOVERY_REPORT` line.

## Limits (0.1)

- The recovery environment is a preview. It has no installer, no disk or
  partition tool, no file manager, no backup or restore, and no repair
  action. Actions 6 and 7 call `systemctl reboot` / `systemctl poweroff`;
  action 5 opens `/bin/bash`; everything else reads and reports.
- The 10 checks are fixed. `components` checks the 13 binaries under
  `/usr/local/bin` only; `desktop_config` checks four files; the `integrity`
  and `defender_db` checks cover the Defender baseline of 29 files, not the
  whole system.
- The recovery environment has no graphical window; the only interface is the
  tty1 text console and the CLI. It is not in the Start launcher.
- QEMU tests cover the CLI in normal mode, the recovery boot entry through
  the systemd-boot one-shot mechanism and the OVMF variables, the tty1 console
  menu, and the raw power-off. Manual boot-menu selection with a keyboard on
  real hardware, a non-root console, and real hardware are not tested.
- `export` writes plain files with no signature, encryption, or upload.
- `/tmp/xyldara-recovery-report` is RAM-only, as is the whole live image.
