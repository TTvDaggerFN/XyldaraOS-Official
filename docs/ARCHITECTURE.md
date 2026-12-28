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
| Userland | Arch base + networking/disk tools + firmware/microcode | In the live ISO; tty1 desktop shell, ttyS0 console shell |

## Desktop stack (0.6.0)

| Layer | Choice | State |
| --- | --- | --- |
| Display protocol | Wayland | Active on tty1 through `cage` (wlroots 0.20) |
| Desktop technology | Qt 6 and QML | `yee-shell` (Qt 6.10, Qt Quick software rendering) shows the first shell screen |
| Compositor / window management | `cage` kiosk compositor for 0.6.0; original YeeYee compositor later | One fullscreen shell client; no window management yet |
| Graphics | virtio-gpu/DRM with wlroots pixman renderer and Mesa included; hardware GL/Vulkan not exercised | Software rendering only in tests |
| CPU microcode / firmware | `intel-ucode`, `amd-ucode`, `linux-firmware` default set without `linux-firmware-amd` (1.5 GiB non-GPU AMD) | Installed in the live root (402 MiB of firmware) |
| Wi-Fi / network stack | `iwd` + `systemd-networkd` + `systemd-resolved`, DHCP on `en*`/`eth*`/`wl*` | Services enabled; no desktop Wi-Fi UI yet |
| Audio | PipeWire | Not started |
| Login manager / lock screen | YeeYee own | Not started (agetty autologin starts tty1 session) |
| Settings | Unified YeeYee Settings app | Not started |

## 0.6.0 desktop session

- Sources: `linux/shell/` (`src/main.cpp`, `qml/main.qml`, `qml/YeeButton.qml`,
  `qml/YeeChip.qml`). `build-iso.sh` compiles it with CMake in the Arch build
  environment and installs `/usr/local/bin/yee-shell` plus
  `/usr/share/yeeyee/shell/` into the live root.
- Session start: `/root/.bash_profile` starts `/usr/local/bin/yee-session`
  only on `/dev/tty1`. The script sets the Wayland/Qt environment and runs
  `cage -- /usr/local/bin/yee-shell` as one fullscreen client. The serial
  console (`ttyS0`) remains a plain root shell.
- Rendering: `WLR_RENDERER=pixman` (wlroots software renderer) and
  `QT_QUICK_BACKEND=software` (Qt Quick software backend). No GPU driver or
  OpenGL is required for the shell to draw. Mesa is in the image for later
  hardware-accelerated work.
- Shell screen: top bar (brand, live clock/date, Wayland chip), greeting and
  description, live system card (host, display size, Qt platform name,
  renderer), floating dock with **Start** and **Power** buttons.
- Start overview: the Start button or **F10** (also Super/Menu keys) opens and
  closes the system overview panel. **Esc** closes open panels; clicking the
  empty desktop also closes them.
- Power panel: Power button opens Restart and Power off buttons. They call
  `systemctl reboot` / `systemctl poweroff` through `QProcess`.
- Ready markers: `yee-session` prints `YEEYEEOS_SESSION_START ...` to
  `/dev/console` and the kernel log; `yee-shell` prints
  `YEEYEEOS_SHELL_READY version=0.6.0 ... platform=wayland` to stderr and the
  kernel log once the QML window is loaded.

## Planned layers (0.7.0 and later)

| Layer | Choice | State |
| --- | --- | --- |
| Networking UI | NetworkManager or YeeYee network panel over iwd/networkd | Not started |
| Login manager / lock screen | YeeYee own | Not started |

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
   `YEEYEEOS_LINUX_BOOT_OK ...` on the console and kernel log.
5. agetty auto-logs in `root` on tty1 and ttyS0; `/etc/profile.d` runs
   `yee-welcome` to show the YeeYeeOS Linux banner.
6. On tty1, `/root/.bash_profile` runs `yee-session`: `cage` takes the DRM
   output and starts `yee-shell`, which loads the QML shell and writes the
   `YEEYEEOS_SHELL_READY ...` marker. ttyS0 stays a root shell.
7. `iwd`, `systemd-networkd`, and `systemd-resolved` run in the background
   (enabled services) for wired and wireless networking on real hardware.
