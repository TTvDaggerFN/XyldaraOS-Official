# Migration and rebrand history

## XYLDARA OS rebrand (2026-12-31)

The project was renamed from **YeeYeeOS** to **XYLDARA OS** (short name
**Xyldara**, developer **YeeYeeDevelopment**, tagline **Beyond the Expected.**).
This was a rebrand and migration of the existing Linux-based 0.7.0 project,
not a rebuild: all features, architecture, QML desktop components, services,
and the Arch Linux foundation are preserved.

### Name map

| Previous | Current |
| --- | --- |
| YeeYeeOS | XYLDARA OS |
| YeeYee Launcher | Xyldara Launcher |
| YeeYee Control / YeeYee Settings | Xyldara Control |
| YeeYee Files | Xyldara Files |
| YeeYee Browser | Xyldara Browser |
| YeeYee AI | Xyldara AI |
| YeeYee Runtime (YYR) | Xyldara Runtime (XYR) |
| YeeYee Store | Xyldara Store |
| YeeYeeDevelopment | YeeYeeDevelopment (unchanged) |

### Identifiers migrated

- OS release: `NAME="XYLDARA OS"`, `ID=xyldara`, `ID_LIKE=arch`,
  `LOGO=xyldara`, `PRETTY_NAME="XYLDARA OS 0.7.0 Developer Preview"`; project
  URLs point to `https://github.com/TTvDaggerFN/XyldaraOS-Official`.
- Hostname `xyldara-live`, install dir `xyldara`, boot entry `xyldara-linux`,
  ISO `xyldaraos-0.7.0-dev-x86_64.iso`.
- Live accounts: `root` (password `xyldara`) and `xyldara` (uid 1000,
  `/home/xyldara`, password `xyldarauser`).
- Binaries: `xyldara-shell`, `xyldara-control`, `xyldara-files`,
  `xyldara-hwd`, `xyldara-lockscreen`, `xyldara-login`, `xyldara-session`,
  `xyldara-welcome`, `xyldara-release`, `xyldara-splash`, `xyldara-wifi-sim`,
  `xyldara-hw-report`.
- Paths: `/etc/xyldara`, `/run/xyldara`, `/usr/share/xyldara`,
  `~/.config/xyldara`, `/etc/xyldara-login`, window theme
  `/usr/share/themes/Xyldara`.
- systemd units: `xyldara-hwd.service`, `xyldara-release.service`,
  `xyldara-splash.service`; PAM service `xyldara-login`.
- C++/QML: `Xyldara*` classes (`XyldaraButton`, `XyldaraChip`), types
  `XyldaraEmblem`; environment variables `XYLDARA_*`; markers
  `XYLDARA_LINUX_BOOT_OK`, `XYLDARA_LOGIN_READY`, `XYLDARA_LOGIN_SUCCESS`,
  `XYLDARA_LOGIN_FAILED`, `XYLDARA_SESSION_USER`, `XYLDARA_SERIAL_SHELL_OK`.
- Xyldara AI: directory `XyldaraAI/`, Python package `xyldara_ai`,
  executable `xyai` (package `xyldara_ai`), `XYAI` prefix, `XYR` (runtime).
- License identifier: `LicenseRef-XyldaraOS-Proprietary` replaces
  `LicenseRef-YeeYeeOS-Proprietary`.
- Repository: `TTvDaggerFN/YeeYeeOS-Official` renamed to
  `TTvDaggerFN/XyldaraOS-Official` (Git history preserved).

### Compatibility measures

- **Old binary names**: `build-iso.sh` installs `/usr/local/bin/yee-shell`,
  `yee-settings` (→ `xyldara-control`), `yee-files`, `yee-hwd`,
  `yee-lockscreen`, `yee-login`, `yee-session`, `yee-welcome`,
  `yee-release`, `yee-wifi-sim`, and `yee-hw-report` as symlinks to the
  current `xyldara-*` binaries.
- **Legacy PAM service**: `/etc/pam.d/yee-login` is an alias copy of
  `/etc/pam.d/xyldara-login`; the lock/login screen uses `xyldara-login` when
  present and falls back to `yee-login`.
- **Legacy config directories**: the shell, Xyldara Control, and Xyldara
  Files read the old `~/.config/yeeyee` (and `/etc/yeeyee` for system
  defaults) as fallbacks. `xyldara-session` copies `~/.config/yeeyee` to
  `~/.config/xyldara` when the new directory does not exist; the old
  directory is not deleted. Xyldara Control's Clear proxy action removes the
  proxy file in both locations.
- **Legacy environment variables**: `XYLDARA_*` variables are read first,
  then the old `YEE_*` names (`YEE_FILES_QML`, `YEE_LOGIN_RESULT`, shell
  env fallbacks); `XYLDARA_KEEP_WORK` falls back to `YEE_KEEP_WORK`.
- **Historical records**: `docs/test-evidence/linux-iso-boot-0.5.0*` and
  `0.6.0*` and their screenshots are retained unchanged as pre-rebrand
  YeeYeeOS release records.

The remaining `yee-*` names in source code are compatibility aliases and
fallback paths only; user-facing branding uses XYLDARA OS / Xyldara
everywhere.

## Migration from the custom kernel to the Linux-based XYLDARA OS

Date: 2026-12-28
Branch: `linux-foundation` (development branch for the Linux-based XYLDARA OS)

### Decision

XYLDARA OS became a Linux-based desktop operating system. Arch Linux is the
foundation: the Linux kernel handles hardware, memory, scheduling, and device
drivers; systemd is the init system; Wayland, Qt 6, and QML are the desktop
stack. The earlier custom kernel is no longer the primary OS kernel.

### Where the old custom-kernel project is preserved

The custom-kernel work (0.3.0 and 0.4.0 developer previews) is kept in the
original `TTvDaggerFN/YeeYeeOS` repository, not in this tree:

| Ref | Content |
| --- | --- |
| `main` (commit `99d51f3` at migration time) | 0.3.0 developer preview: custom x86-64 kernel, SMP/scheduler/hardening work, 0.4.0 kernel-mode desktop preview, evidence, screenshots, docs |
| tag `kernel-0.4.0-preview` | Points at the same `99d51f3` commit |
| `kernel-vfs-wip` (commit `8ee210d`) | Paused, unbuilt work from the 0.4.0 development package: RAM VFS copied into `kernel/fs`, shell commands, boot init, host and QEMU tests |

This repository (`TTvDaggerFN/XyldaraOS-Official`) holds the Linux-based
XYLDARA OS from 0.5.0 onward. Its `main` branch is the current 1.0.0
stable release line; the repository history from the original YeeYeeOS
project is preserved.

### Reused work

| Earlier work | Where it is now / how it is reused |
| --- | --- |
| Xyldara AI 0.2.0 (`XyldaraAI/`, 90 unit tests; formerly YeeYee AI) | Kept at `XyldaraAI/`; planned as the basis of Xyldara AI in the OS |
| Desktop look and visual direction | Captured as design tokens in `docs/BRANDING.md` (graphite/black, silver/metal, crimson accent, glass, industrial styling) and now the XYLDARA OS brand system |
| Desktop preview behavior concepts | Used as requirements for the 0.6.0 QML shell and the 0.7.0 Start launcher, dock, window management, Xyldara Control, widgets, notifications |
| Hardware inventory approach | Replaced by Linux drivers and the `xyldara-hwd` detection service; compatibility notes in `docs/HARDWARE_COMPATIBILITY.md` |
| Documentation style and evidence discipline | Reused: every claim in docs matches a build, test result, or explicit "not built" note |
| Screenshots and demo images | Remain in the original custom-kernel repository; current screenshots come from the live ISO and desktop |

### New layout

```
linux/archiso/profile/   archiso profile: packages, branding, boot config, live root overlay
linux/scripts/           build environment and ISO build scripts
linux/shell/             Qt 6/QML desktop shell (xyldara-shell)
linux/settings/          Xyldara Control application
linux/files/             Xyldara Files application
linux/login/             xyldara-lockscreen (login greeter and lock screen)
linux/installer/         xyldara-installer (graphical installer preview)
branding/                original SVG brand assets
tests/                   QEMU boot test for the built ISO (test-iso-boot.py)
docs/                    architecture, migration, roadmap, build, branding, release notes, licensing, hardware
XyldaraAI/               existing Xyldara AI project (kept for later integration)
```

### Status notes

- At migration time (0.5.0) there was no desktop environment, window
  management, login manager, Settings, or installer. The 0.6.0 and 0.7.0
  milestones added the Wayland desktop, labwc, login/lock screen, Xyldara
  Control, Xyldara Files, hardware detection, NetworkManager, and PipeWire;
  see [ROADMAP.md](ROADMAP.md).
- Added later in the 0.7.0 preview line: Xyldara Runtime (XYR),
  `.xyldara` packages, Store, Browser, Defender, AI OS integration,
  Performance, Security, Recovery, the QEMU hardware matrix, and the
  Xyldara Installer 0.1 preview (installs the live system to a blank disk;
  see [INSTALLER.md](INSTALLER.md)).
- 1.0.0 stable release: the OS version is 1.0.0 (`PRETTY_NAME="XYLDARA OS
  1.0.0"`, ISO `xyldaraos-1.0.0-x86_64.iso`). The `0.7.0 Developer
  Preview` names above record the rebrand at the time of 0.7.0.
- Still not done: persistence on the live image, the XyldaraFS management
  layer, disk repair and backup, and Windows compatibility (no Wine/Proton
  backend yet).
