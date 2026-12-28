# YeeYeeOS Linux

**YeeYeeOS** is a Linux-based desktop operating system developed by
YeeYeeDevelopment. Arch Linux is the foundation: the Linux kernel handles
hardware, memory, scheduling, and device drivers. YeeYeeDevelopment builds the
operating system experience, desktop, applications, runtime, services, and
ecosystem on top.

- Version: **0.5.0 Developer Preview (Linux Foundation)**
- Architecture: x86_64, UEFI
- Base: Arch Linux, systemd, Linux kernel
- Status: live development ISO boots in QEMU/OVMF to a YeeYeeOS console.
  No desktop, installer, or ecosystem apps yet.

![YeeYeeOS Linux 0.5.0 console](docs/screenshots/yee-linux-0.5.0-console.png)

## What works today (0.5.0)

- **Arch build environment** without root: `linux/scripts/setup-arch-env.sh`
  downloads the official Arch bootstrap, runs pacman in proot, and installs
  `archiso` and `mkinitcpio`.
- **Bootable development ISO**: `linux/scripts/build-iso.sh` builds a 445 MiB
  UEFI ISO from official Arch packages with a squashfs live root (zstd), the
  archiso initramfs hook, and systemd-boot.
- **YeeYeeOS identity in the live system**: `/etc/os-release`
  (`NAME="YeeYeeOS Linux"`, `ID=yeeyeeos`, `ID_LIKE=arch`, `VERSION_ID=0.5.0`),
  hostname `yee-live`, motd, issue, `yee-welcome`, `yee-release.service`,
  autologin on tty1 and serial ttyS0.
- **QEMU/OVMF boot test**: `tests/test-iso-boot.py` passes **6/6** checks
  (boot marker, serial autologin + welcome banner, os-release, Linux 7.3.11
  x86_64 kernel, hostname/cmdline/tools, real console screendump) in 19.94 s.
  Evidence: [results JSON](docs/test-evidence/linux-iso-boot-0.5.0.json),
  [serial log](docs/test-evidence/linux-iso-boot-0.5.0-serial.log).

## Repository layout

```
linux/archiso/profile/   archiso profile: packages, branding, boot config, live overlay
linux/scripts/           setup-arch-env.sh (Arch toolchain), build-iso.sh (ISO builder)
tests/test-iso-boot.py   QEMU/OVMF boot test for the ISO
docs/                    architecture, migration, roadmap, build, branding, licensing, hardware, evidence
YeeYeeAI/                existing YeeYee AI 0.2.0 project (preserved for later OS integration)
```

## Quick start

```sh
# 1. Prepare the Arch build environment (network required the first time)
linux/scripts/setup-arch-env.sh

# 2. Build the live development ISO (about 1-2 minutes with warm package cache)
linux/scripts/build-iso.sh
# -> build/iso-out/yeeyeeos-0.5.0-dev-x86_64.iso (+ .sha256)

# 3. Boot-test it in QEMU/OVMF
source ~/toolchain/env.sh   # provides qemu-system-x86_64 and OVMF_DIR here
python3 tests/test-iso-boot.py --iso build/iso-out/yeeyeeos-0.5.0-dev-x86_64.iso
```

The same commands work on a normal Linux host with `qemu-system-x86_64`, OVMF,
`curl`, `tar`, `zstd`, and `python3`; root is not required.

## Live image at a glance

- UEFI El Torito ISO with an attached FAT EFI system partition, systemd-boot,
  Linux 7.3.11 (`vmlinuz-linux` + archiso initramfs), squashfs live root.
- Boots to tty1 and serial console with `root` autologin, `yee-welcome` banner,
  and a machine-readable `YEEYEEOS_LINUX_BOOT_OK version=0.5.0 arch=x86_64
  init=systemd base=archlinux` marker from `yee-release.service`.
- Kernel command line: `archisobasedir=yee archisosearchuuid=... console=tty0
  console=ttyS0,115200 systemd.firstboot=0`.

## Not built yet

- Desktop environment, Wayland compositor, Qt 6/QML shell, Start Menu, dock,
  window management, login manager, lock screen, widgets, Control Center.
- Settings, hardware detection service, NetworkManager, PipeWire, file manager.
- YeeYee Setup, YeeYee Runtime (YYR), `.yee` packages, YeeYee Store, YeeYee
  Browser, YeeYee Defender, YeeYee AI integration into the OS.
- Graphical installer, recovery environment, disk installation, persistent
  system, YeeYeeFS management layer.
- Windows compatibility (no Wine/Proton backend yet; no compatibility claims).
- `linux-firmware`, so physical hardware (Wi-Fi/GPU) is not expected to work;
  only QEMU/OVMF has been tested with this ISO.
- The ISO is not yet verified to build byte-for-byte identically across runs.

## Roadmap

See [docs/ROADMAP.md](docs/ROADMAP.md):

- **0.5.0 Linux Foundation** — done in QEMU: build environment, bootable ISO,
  kernel/boot configuration, repository migration.
- **0.6.0 Desktop Foundation** — Wayland compositor, QML shell, Start Menu,
  dock, window management.
- **0.7.0 System Integration** — login manager, Settings, hardware detection,
  networking, audio, file manager.
- **0.8.0 YeeYee Ecosystem** — YYR, `.yee` packages, Store, Browser, Defender.
- **0.9.0 Installation and Testing** — graphical installer, recovery, hardware
  compatibility, performance and security testing.
- **1.0.0 Initial Public Release** — stable ISO, complete desktop, docs,
  installation guide, release packaging.

## Previous custom-kernel YeeYeeOS

The earlier from-scratch kernel project (0.3.0 developer preview plus 0.4.0
desktop-preview increments) is preserved on the `main` branch, tag
`kernel-0.4.0-preview`, and branch `kernel-vfs-wip` (paused RAM VFS work).
See [docs/MIGRATION.md](docs/MIGRATION.md).

## Documentation

- [Architecture](docs/ARCHITECTURE.md)
- [Migration plan](docs/MIGRATION.md)
- [Roadmap](docs/ROADMAP.md)
- [Build and test](docs/BUILD.md)
- [Branding](docs/BRANDING.md)
- [Hardware compatibility](docs/HARDWARE_COMPATIBILITY.md)
- [Licensing](docs/LICENSING.md)
- [YeeYee AI 0.2.0](YeeYeeAI/README.md)

## License

Proprietary: `LicenseRef-YeeYeeOS-Proprietary`. Arch Linux and third-party
components keep their own licenses; see [docs/LICENSING.md](docs/LICENSING.md)
and [LICENSE](LICENSE).
