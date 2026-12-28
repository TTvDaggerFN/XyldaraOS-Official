# YeeYeeOS Linux architecture

YeeYeeOS is a Linux-based desktop operating system developed by
YeeYeeDevelopment. Linux provides the kernel and drivers; YeeYeeDevelopment
builds the experience, services, runtime, and ecosystem.

## Foundation (0.5.0)

| Layer | Choice | State |
| --- | --- | --- |
| Base distribution | Arch Linux (rolling) | Live rootfs built from official Arch packages |
| Kernel | Linux (x86_64) | In the live ISO; boots under UEFI/OVMF |
| Init | systemd | PID 1 in the live ISO; release marker service and serial/getty autologin |
| Boot | UEFI, systemd-boot | El Torito UEFI boot with an attached FAT EFI system partition image |
| Live root | squashfs (zstd), archiso initramfs hooks | Built by `linux/scripts/build-iso.sh` |
| Userland | Arch base + networking/disk tools + firmware/microcode | In the live ISO; tty1 desktop session, ttyS0 console shell |

## Desktop stack (0.7.0)

| Layer | Choice | State |
| --- | --- | --- |
| Display protocol | Wayland | Active on tty1 |
| Compositor / window management | `labwc` 0.20.3 (wlroots stacking compositor) | Runs on tty1 with SSD titlebars, default labwc key/mouse bindings, 4 virtual desktops; YeeYee theme in `/usr/share/themes/YeeYee/openbox-3/` |
| Desktop technology | Qt 6 and QML | `yee-shell` (Qt Quick software rendering, Qt LayerShellQt) draws the desktop, top bar, and dock as layer-shell surfaces |
| Applications | Qt 6 / QML | `yee-settings`, `yee-files`, `yee-hwd` (Qt 6 Core) installed in `/usr/local/bin` |
| Graphics | virtio-gpu/DRM with wlroots pixman renderer and Mesa included; hardware GL/Vulkan not exercised | Software rendering only in tests |
| CPU microcode / firmware | `intel-ucode`, `amd-ucode`, `linux-firmware` default set without `linux-firmware-amd` (1.5 GiB non-GPU AMD) | Installed in the live root (402 MiB of firmware) |
| Hardware detection | `yee-hwd` + enabled oneshot `yee-hwd.service` | Writes `/run/yeeyee/hardware.json` at boot; `--json` and `--summary` for tools and consoles |
| Wi-Fi / network stack | `iwd` + `systemd-networkd` + `systemd-resolved`, DHCP on `en*`/`eth*`/`wl*` | Services enabled; no NetworkManager and no desktop network UI yet |
| Audio | PipeWire 1.6 + WirePlumber 0.5 (`pipewire`, `pipewire-pulse`, `pipewire-alsa`, `wireplumber`) | Started by `yee-session`; XF86 volume/mute keys call `wpctl`; no mixer UI |
| Login manager / lock screen | YeeYee own | Not started (agetty autologin starts the tty1 session) |
| Settings | `yee-settings` | Read-only panes (System, Hardware, Network, Audio, Display) over live data |

## 0.7.0 desktop session

- Sources: `linux/shell/` (`src/main.cpp`, `qml/main.qml`, `qml/YeeButton.qml`,
  `qml/YeeChip.qml`), `linux/settings/`, `linux/files/`, `linux/hwd/`.
  `build-iso.sh` compiles each component with CMake in the Arch build
  environment and installs `/usr/local/bin/yee-shell|yee-settings|yee-files|yee-hwd`
  plus QML files under `/usr/share/yeeyee/{shell,settings,files}/`.
- Session start: `/root/.bash_profile` starts `/usr/local/bin/yee-session`
  only on `/dev/tty1`. The script sets the Wayland/Qt environment, starts
  `pipewire` and `wireplumber` (the Arch user units skip root, so it runs the
  daemons directly), and runs `labwc`. The serial console (`ttyS0`) remains a
  plain root shell.
- labwc configuration: `/etc/xdg/labwc/rc.xml` enables the labwc default
  keybinds and mouse bindings (`<keyboard><default/></keyboard>`,
  `<mouse><default/></mouse>`) and adds the YeeYee shortcuts: F10 and
  Super+Space run `pkill -USR1 -x yee-shell` (toggle Start), Super+Return
  opens `yee-settings`, Super+E opens `yee-files`, Ctrl+Super+Left/Right
  switch virtual desktops, and XF86AudioLowerVolume/RaiseVolume/Mute call
  `wpctl`. `/etc/xdg/labwc/autostart` runs `yee-shell`. Window placement is
  centered.
- Rendering: `WLR_RENDERER=pixman` (wlroots software renderer) and
  `QT_QUICK_BACKEND=software` (Qt Quick software backend). No GPU driver or
  OpenGL is required for the shell or the apps to draw. Mesa is in the image
  for later hardware-accelerated work.
- Shell surfaces: `yee-shell` loads one QML document whose root is the
  desktop `Window` (background layer, anchored to all edges, exclusive zone
  -1). The document also owns the shell state `QtObject` (`shellState`) and two
  child windows: the top bar (top layer, 52 px exclusive zone) and the dock
  (top layer, bottom-anchored, 680 px wide, 102 px closed / 440 px open,
  exclusive zone 102). C++ reads `layerWindows` and applies the LayerShellQt
  role to each window before `show()`.
- Start launcher and focus: closed, the dock is `KeyboardInteractivityNone`
  so application windows keep keyboard focus. While a panel is open, the dock
  switches to `KeyboardInteractivityExclusive` and calls `requestActivate()`,
  so QML receives Esc, Up/Down, Enter, and F10. Closing the panel returns the
  dock to `None`, and labwc focuses the topmost window again.
- Signals: labwc keybinds run `pkill -USR1 -x yee-shell`. A `sigaction`
  handler writes one byte to a `SOCK_DGRAM` socketpair; a `QSocketNotifier`
  reads it and calls `toggleStart()` on `shellState`. The datagram socket
  keeps the handler safe in signal context and the read never blocks.
- Applications: the Start launcher's Enter action calls `QProcess::startDetached`
  for `/usr/local/bin/yee-settings` or `/usr/local/bin/yee-files`. Both are
  normal xdg-shell (Wayland) windows managed by labwc.
- YeeYee Settings: `hardwareJson()` runs `yee-hwd --json` (falling back to
  `/run/yeeyee/hardware.json`); `runtimeJson()` reports PipeWire process state,
  the Qt screen geometry, Qt platform name, and `QT_QUICK_BACKEND`.
- YeeYee Files: `list()`, `preview()`, and `places()` return JSON strings to
  QML. `yee-files --list PATH` runs the same backend under `QCoreApplication`
  and prints the listing without a display.
- Hardware report: `yee-hwd` reads `/etc/os-release`, `uname`, DMI files,
  `/proc/cpuinfo`, `/proc/meminfo`, `/sys/class/drm`, `/sys/block`,
  `/sys/class/net`, `/sys/bus/pci`, `/proc/asound/cards`, and firmware
  directories, and prints JSON (schema 1). `yee-hwd.service` runs it once at
  boot into `/run/yeeyee/hardware.json`.
- Ready markers: `yee-session` prints `YEEYEEOS_SESSION_START version=0.7.0
  compositor=labwc shell=yee-shell` to `/dev/console` and the kernel log;
  `yee-shell` prints `YEEYEEOS_SHELL_READY version=0.7.0 compositor=labwc
  shell=yee-shell qml=loaded platform=wayland windows=3` to stderr and the
  kernel log.

## Planned layers (later releases)

| Layer | Choice | State |
| --- | --- | --- |
| Networking UI / NetworkManager | NetworkManager or a YeeYee network panel | Not started; console `iwctl` only |
| Login manager / lock screen | YeeYee own | Not started |
| Settings change controls | Network, audio, display controls in `yee-settings` | Not started (panes are read-only) |
| File operations | Copy, move, rename, delete in `yee-files` | Not started (read-only live image) |

## YeeYee layers (planned)

- **YeeYeeFS management layer:** lives on top of Linux file systems. It is a
  management/UX layer and package layout, not a replacement kernel file
  system. Not started; design must be documented before code.
- **YeeYee Runtime (YYR):** proprietary application runtime for `.yee`
  packages with manifests, signatures, permissions, and sandboxed execution.
  Backends planned: native Linux and YeeYee applications first; Windows
  compatibility only through an optional, separately tested backend.
- **YeeYee Setup:** first-boot wizard for network, hardware, drivers (with
  explicit approval, never silent installs), account, locale, time zone,
  privacy, and updates.
- **YeeYee AI:** optional assistant. The existing `YeeYeeAI/` 0.2.0 Python
  core is preserved for later integration. The OS must work offline and
  without AI; privileged changes require explicit approval.
- **YeeYee Browser:** original Qt-based privacy browser. Not started; do not
  claim completion without real engine integration and tests.
- **YeeYee Defender:** integrity, signature, scanning, firewall UI,
  quarantine, logs, and update verification inside established Linux security
  mechanisms. Not started.
- **YeeYee Store:** signed repositories, discovery, install/update/remove.
  Not started.

## Module boundaries

- Every component is a separate directory/package with its own build and
  tests, so parts can be upgraded independently.
- Proprietary YeeYee code stays under `LicenseRef-YeeYeeOS-Proprietary`.
  Arch packages and third-party components keep their own licenses; see
  [LICENSING.md](LICENSING.md).
- The live ISO profile is isolated in `linux/archiso/profile/`; the build
  tooling is in `linux/scripts/`.

## Data flow at boot (current live ISO)

1. OVMF firmware starts `EFI/BOOT/BOOTX64.EFI` (systemd-boot) from the
   attached FAT EFI system partition.
2. systemd-boot loads `yee/boot/x86_64/vmlinuz-linux` and
   `initramfs-linux.img` with `archisobasedir=yee archisosearchuuid=...`.
3. The archiso initramfs hooks find the ISO by UUID, mount
   `yee/x86_64/airootfs.sfs` as the live root, and switch to it.
4. systemd starts the base system; `yee-release.service` prints
   `YEEYEEOS_LINUX_BOOT_OK ...` on the console and kernel log;
   `yee-hwd.service` writes `/run/yeeyee/hardware.json`.
5. agetty auto-logs in `root` on tty1 and ttyS0; `/etc/profile.d` runs
   `yee-welcome` to show the YeeYeeOS Linux banner.
6. On tty1, `/root/.bash_profile` runs `yee-session`: it starts `pipewire`
   and `wireplumber`, then `labwc`. labwc's autostart starts `yee-shell`,
   which loads the QML shell over layer-shell and writes the
   `YEEYEEOS_SHELL_READY ...` marker. ttyS0 stays a root shell.
7. `iwd`, `systemd-networkd`, and `systemd-resolved` run in the background
   (enabled services) for wired and wireless networking on real hardware.
