# YeeYeeOS Linux

**YeeYeeOS** is a Linux-based desktop operating system developed by
YeeYeeDevelopment. Arch Linux is the foundation: the Linux kernel handles
hardware, memory, scheduling, and device drivers. YeeYeeDevelopment builds the
operating system experience, desktop, applications, runtime, services, and
ecosystem on top.

- Version: **0.7.0 Developer Preview (System Integration)**
- Architecture: x86_64, UEFI
- Base: Arch Linux, systemd, Linux kernel 7.3
- Status: live development ISO boots in QEMU/OVMF to a labwc Wayland desktop
  with the layer-shell YeeYeeOS Qt 6/QML shell, window management, a Start
  launcher that opens YeeYee Settings and YeeYee Files, the `yee-hwd` hardware
  report, and PipeWire audio. No installer or login manager yet.

![YeeYeeOS Linux 0.7.0 desktop](docs/screenshots/yee-desktop-0.7.0.png)

![YeeYeeOS Start launcher](docs/screenshots/yee-start-panel-0.7.0.png)

![YeeYee Settings window over labwc](docs/screenshots/yee-settings-0.7.0.png)

![YeeYee Files window over labwc](docs/screenshots/yee-files-0.7.0.png)

## What works today (0.7.0)

- **Window management and Wayland session**: `labwc` 0.20 (wlroots stacking
  compositor) runs on tty1 with the DRM output and the pixman software
  renderer. Applications open as normal windows with YeeYee titlebars (theme
  in `/usr/share/themes/YeeYee/openbox-3`). labwc defaults give drag, resize,
  minimize, maximize, **Alt+Tab**, **Alt+F4**, **Super+A**, snap-to-edge, and
  four virtual desktops. The serial console ttyS0 stays a root shell.
- **YeeYeeOS shell (`yee-shell`)**: a Qt 6 / QML shell from `linux/shell/`
  built on Qt LayerShellQt. It uses three wlr-layer-shell surfaces:
  - **desktop** (background layer): grid backdrop, red accent glow, greeting;
  - **top bar** (top layer, 52 px): brand, version, Wayland chip, live clock
    and date;
  - **dock** (bottom layer surface, 680 px wide): **Start**, Settings, Files,
    and Power buttons. It expands upward while a panel is open.
  - **Start launcher**: F10 or **Super+Space** toggles it; the dock takes
    keyboard focus while it is open. Up/Down selects, **Enter** opens YeeYee
    Settings or YeeYee Files, **Esc** closes. Mouse clicks on the launcher
    rows and dock buttons also work (not exercised by the automated test).
  - **Power panel**: Restart and Power off call `systemctl reboot` /
    `systemctl poweroff` (buttons not pressed in the automated test).
- **labwc shortcuts** (`/etc/xdg/labwc/rc.xml`): F10 / Super+Space toggle the
  Start launcher; **Super+Return** opens YeeYee Settings; **Super+E** opens
  YeeYee Files; **Ctrl+Super+Left/Right** switch virtual desktops; the
  XF86 audio keys call `wpctl` for volume and mute.
- **YeeYee Settings (`yee-settings`)**: a 1000x560 window with System,
  Hardware, Network, Audio, and Display panes. Every value comes from the live
  system: the `yee-hwd --json` report, running processes, the Qt screen and
  platform, and the session environment. A Refresh button re-reads them. There
  are no mock controls and no change buttons yet.
- **YeeYee Files (`yee-files`)**: a 1000x560 read-only file browser with a
  Places sidebar (Home, Root, System config, Shared data, YeeYee, Temporary),
  folder navigation, and text/image/binary preview. `yee-files --list PATH`
  prints the folder listing as JSON for scripts and tests.
- **Hardware detection (`yee-hwd`)**: a Qt 6 Core tool and enabled oneshot
  service (`yee-hwd.service`) that writes `/run/yeeyee/hardware.json`. It
  reports system identity, CPU, memory, GPUs, storage, network PCI devices and
  interfaces, audio PCI devices and ALSA cards, and firmware/microcode state.
  It does not install or load drivers.
- **Audio (PipeWire)**: `pipewire` 1.6, `pipewire-pulse`, `pipewire-alsa`, and
  `wireplumber` 0.5 are in the image. `yee-session` starts `pipewire` and
  `wireplumber` directly in the session (the Arch user units skip root). In a
  manual session `wpctl status` listed the emulated HDA sink.
- **Hardware enablement for real laptops (Lenovo B50 target)**:
  - `linux-firmware` default set, 402 MiB installed (all vendor packages
    except the 1.5 GiB `linux-firmware-amd` non-GPU package): Intel Wi-Fi,
    Realtek, Broadcom, Atheros, MediaTek, AMD/NVIDIA GPUs, audio and more;
  - `intel-ucode` and `amd-ucode` CPU microcode with the initramfs microcode
    hook;
  - `iwd`, `systemd-networkd`, and `systemd-resolved` enabled, DHCP profiles
    for `en*`/`eth*`/`wl*`. Wi-Fi can be joined from a console with `iwctl`.
- **Linux foundation**: Linux 7.3.11, systemd 263, UEFI systemd-boot, squashfs
  live root (zstd), `/etc/os-release` 0.7.0, hostname `yee-live`,
  `yee-release.service`, `yee-welcome` banner, `yee-session`, autologin on tty1
  and serial ttyS0.
- **QEMU/OVMF boot and desktop test**: `tests/test-iso-boot.py` passes **15/15**
  checks in 46.94 s with KVM: boot marker, serial shell + banner, os-release,
  kernel, identity, firmware/ucode/tools, `yee-hwd --json`, `yee-files --list`,
  labwc + layer-shell shell ready, PipeWire + WirePlumber, rendered 1280x800
  desktop, F10 Start launcher, Enter opening YeeYee Settings as a labwc window,
  Alt+F4 closing it back to the desktop, and Super+E opening YeeYee Files.
  Evidence: [results JSON](docs/test-evidence/linux-iso-boot-0.7.0.json),
  [serial log](docs/test-evidence/linux-iso-boot-0.7.0-serial.log).

## Repository layout

```
linux/archiso/profile/   archiso profile: packages, branding, boot config, live overlay
linux/shell/             yee-shell: layer-shell desktop, top bar, dock, Start launcher
linux/settings/          yee-settings: YeeYee Settings window
linux/files/             yee-files: YeeYee Files browser and --list backend
linux/hwd/               yee-hwd: hardware detection tool and --json report
linux/scripts/           setup-arch-env.sh (Arch + Qt 6 toolchain), build-iso.sh (ISO builder)
tests/test-iso-boot.py   QEMU/OVMF boot + desktop test for the ISO
docs/                    architecture, migration, roadmap, build, branding, licensing, hardware, evidence
YeeYeeAI/                existing YeeYee AI 0.2.0 project (preserved for later OS integration)
```

## Quick start

```sh
# 1. Prepare the Arch build environment (network required the first time)
linux/scripts/setup-arch-env.sh

# 2. Build the live development ISO (about 4-6 minutes with a warm package cache)
linux/scripts/build-iso.sh
# -> build/iso-out/yeeyeeos-0.7.0-dev-x86_64.iso (+ .sha256)

# 3. Boot and desktop-test it in QEMU/OVMF
source ~/toolchain/env.sh   # provides qemu-system-x86_64 and OVMF_DIR here
python3 tests/test-iso-boot.py --iso build/iso-out/yeeyeeos-0.7.0-dev-x86_64.iso
```

The same commands work on a normal Linux host with `qemu-system-x86_64`, OVMF,
`curl`, `tar`, `zstd`, and `python3`; root is not required.

## Live image at a glance

- UEFI El Torito ISO (1.05 GiB) with an attached FAT EFI system partition,
  systemd-boot, Linux 7.3.11, squashfs live root.
- tty1 starts `yee-session` → PipeWire/WirePlumber + `labwc` → `yee-shell`
  (1280x800 in QEMU). ttyS0 gives a root shell with the `yee-welcome` banner.
- Kernel command line: `archisobasedir=yee archisosearchuuid=... console=tty0 console=ttyS0,115200 systemd.firstboot=0`.
- Markers: `YEEYEEOS_LINUX_BOOT_OK version=0.7.0 ... desktop=wayland-qt6`
  from `yee-release.service`; `YEEYEEOS_SESSION_START version=0.7.0
  compositor=labwc shell=yee-shell` from `yee-session`;
  `YEEYEEOS_SHELL_READY version=0.7.0 compositor=labwc shell=yee-shell
  qml=loaded platform=wayland windows=3` from `yee-shell` (stderr and kernel
  log).

## Trying the ISO on a Lenovo B50

1. Write `yeeyeeos-0.7.0-dev-x86_64.iso` to a USB stick or CD/DVD, or attach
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

- Login manager and lock screen; NetworkManager or a desktop Wi-Fi panel;
  change controls in YeeYee Settings (the panes show live facts only).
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
- **0.7.0 System Integration** — in progress in QEMU: labwc window management,
  layer-shell desktop shell, Start launcher, YeeYee Settings, YeeYee Files,
  hardware detection service, PipeWire audio. Still missing: login manager,
  NetworkManager, desktop network UI.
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
