# YeeYeeOS Linux

**YeeYeeOS** is a Linux-based desktop operating system developed by
YeeYeeDevelopment. Arch Linux is the foundation: the Linux kernel handles
hardware, memory, scheduling, and device drivers. YeeYeeDevelopment builds the
operating system experience, desktop, applications, runtime, services, and
ecosystem on top.

- Version: **0.6.0 Developer Preview (Desktop Foundation)**
- Architecture: x86_64, UEFI
- Base: Arch Linux, systemd, Linux kernel 7.3
- Status: live development ISO boots in QEMU/OVMF to a Wayland session with
  the first YeeYeeOS Qt 6/QML shell screen. Firmware, microcode, Wi-Fi tools,
  and networking are in the image for a Lenovo B50 test. No installer, apps,
  or window management yet.

![YeeYeeOS Linux 0.6.0 desktop shell](docs/screenshots/yee-desktop-0.6.0.png)

![YeeYeeOS Start overview panel](docs/screenshots/yee-start-panel-0.6.0.png)

## What works today (0.6.0)

- **Wayland desktop session**: `cage` (wlroots 0.20) runs as a fullscreen
  Wayland compositor on tty1 with the DRM output (software pixman renderer).
  The serial console ttyS0 stays a root shell.
- **YeeYeeOS shell (`yee-shell`)**: a Qt 6 / QML shell built from
  `linux/shell/` with Qt Quick software rendering. It shows a graphite/glass
  desktop with:
  - dark grid backdrop, red accent glow, top bar with live clock and date;
  - greeting, description, and a live system card (host, resolution, Qt
    platform name, renderer);
  - floating dock with **Start** and **Power** buttons;
  - **Start overview**: opened and closed by the Start button, **F10**, Super,
    or Menu; it shows the current desktop/session facts and what is not in
    0.6.0 yet. **Esc** and clicking the empty desktop also close panels;
  - **Power panel**: Restart and Power off buttons call `systemctl reboot` /
    `systemctl poweroff`.
- **Hardware enablement for real laptops (Lenovo B50 target)**:
  - `linux-firmware` default set, 402 MiB installed (all vendor packages
    except the 1.5 GiB `linux-firmware-amd` non-GPU package): Intel Wi-Fi,
    Realtek, Broadcom, Atheros, MediaTek, AMD/NVIDIA GPUs, audio and more;
  - `intel-ucode` and `amd-ucode` CPU microcode with the initramfs microcode
    hook;
  - `iwd`, `systemd-networkd`, and `systemd-resolved` enabled, DHCP profiles
    for `en*`/`eth*`/`wl*`. Wi-Fi can be joined from a console with `iwctl`.
- **Linux foundation**: Linux 7.3.11, systemd 263, UEFI systemd-boot, squashfs
  live root (zstd), `/etc/os-release` 0.6.0, hostname `yee-live`,
  `yee-release.service`, `yee-welcome` banner, `yee-session`, autologin on tty1
  and serial ttyS0.
- **QEMU/OVMF boot and desktop test**: `tests/test-iso-boot.py` passes **9/9**
  checks in 37.78 s with KVM: boot marker, serial shell + banner, os-release,
  kernel, identity, firmware/microcode/network services, cage + yee-shell
  processes and Wayland environment, rendered 1280x800 shell screendump, and
  F10 opening/closing the Start panel. Evidence:
  [results JSON](docs/test-evidence/linux-iso-boot-0.6.0.json),
  [serial log](docs/test-evidence/linux-iso-boot-0.6.0-serial.log).

## Repository layout

```
linux/archiso/profile/   archiso profile: packages, branding, boot config, live overlay
linux/shell/             yee-shell sources: C++ entry point, QML screen, CMake build
linux/scripts/           setup-arch-env.sh (Arch + Qt 6 toolchain), build-iso.sh (ISO builder)
tests/test-iso-boot.py   QEMU/OVMF boot + desktop test for the ISO
docs/                    architecture, migration, roadmap, build, branding, licensing, hardware, evidence
YeeYeeAI/                existing YeeYee AI 0.2.0 project (preserved for later OS integration)
```

## Quick start

```sh
# 1. Prepare the Arch build environment (network required the first time)
linux/scripts/setup-arch-env.sh

# 2. Build the live development ISO (about 3-4 minutes with a warm package cache)
linux/scripts/build-iso.sh
# -> build/iso-out/yeeyeeos-0.6.0-dev-x86_64.iso (+ .sha256)

# 3. Boot and desktop-test it in QEMU/OVMF
source ~/toolchain/env.sh   # provides qemu-system-x86_64 and OVMF_DIR here
python3 tests/test-iso-boot.py --iso build/iso-out/yeeyeeos-0.6.0-dev-x86_64.iso
```

The same commands work on a normal Linux host with `qemu-system-x86_64`, OVMF,
`curl`, `tar`, `zstd`, and `python3`; root is not required.

## Live image at a glance

- UEFI El Torito ISO (1.01 GiB) with an attached FAT EFI system partition,
  systemd-boot, Linux 7.3.11, squashfs live root.
- tty1 starts `yee-session` → `cage` → `yee-shell` (1280x800 in QEMU).
  ttyS0 gives a root shell with the `yee-welcome` banner.
- Kernel command line: `archisobasedir=yee archisosearchuuid=...
  console=tty0 console=ttyS0,115200 systemd.firstboot=0`.
- Markers: `YEEYEEOS_LINUX_BOOT_OK version=0.6.0 ... desktop=wayland-qt6`
  from `yee-release.service`; `YEEYEEOS_SESSION_START ...` from `yee-session`;
  `YEEYEEOS_SHELL_READY version=0.6.0 ... platform=wayland` from `yee-shell`
  (stderr and kernel log).

## Trying the ISO on a Lenovo B50

1. Write `yeeyeeos-0.6.0-dev-x86_64.iso` to a USB stick or CD/DVD, or attach
   it as a CD-ROM. Boot in UEFI mode with Secure Boot off (the ISO is
   unsigned).
2. The desktop starts on tty1 with software rendering; the serial console
   (or tty1 shell after the session exits) gives a root shell.
3. Wired network uses DHCP automatically. For Wi-Fi, run `iwctl` in a console
   (for example `iwctl station wlan0 connect "<SSID>"`), then check
   `ip addr` / `ping`.
4. The image has no installer, so it runs from RAM only.

The Lenovo B50 test is still **unverified**: no physical-machine report exists
for this ISO yet. See [docs/HARDWARE_COMPATIBILITY.md](docs/HARDWARE_COMPATIBILITY.md)
for what to record.

## Not built yet

- Window management (cage runs one fullscreen client), application launching
  from the Start menu, dock app icons, search.
- Login manager and lock screen; YeeYee Settings; hardware detection service;
  NetworkManager or a desktop Wi-Fi panel; PipeWire audio; file manager.
- YeeYee Setup, YeeYee Runtime (YYR), `.yee` packages, YeeYee Store, YeeYee
  Browser, YeeYee Defender, YeeYee AI integration into the OS.
- Graphical installer, recovery environment, disk installation, persistence,
  YeeYeeFS management layer.
- Windows compatibility (no Wine/Proton backend yet; no compatibility claims).
- `linux-firmware-amd` (non-GPU AMD firmware, 1.5 GiB) is omitted to fit the
  build disk; add `linux-firmware` instead of the vendor list on a larger disk.
- Real hardware is untested; only QEMU/OVMF with KVM has run this ISO.
  Boot is UEFI-only. The ISO is not yet verified to build byte-for-byte
  identically across runs.

## Roadmap

See [docs/ROADMAP.md](docs/ROADMAP.md):

- **0.5.0 Linux Foundation** — done: build environment, bootable console ISO.
- **0.6.0 Desktop Foundation** — done in QEMU: Wayland session, first Qt 6/QML
  shell screen, Start overview, Power panel, firmware/microcode/network tools.
- **0.7.0 System Integration** — login manager, Settings, hardware detection,
  networking UI, PipeWire audio, file manager.
- **0.8.0 YeeYee Ecosystem** — YYR, `.yee` packages, Store, Browser, Defender.
- **0.9.0 Installation and Testing** — graphical installer, recovery, hardware
  compatibility, performance and security testing.
- **1.0.0 Initial Public Release** — stable ISO, complete desktop, docs,
  installation guide, release packaging.

## Previous custom-kernel YeeYeeOS

The earlier from-scratch kernel project is preserved on the `main` branch, tag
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
