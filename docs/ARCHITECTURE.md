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
| Userland | minimal Arch base + networking/disk tools | In the live ISO; console only |

## Planned desktop stack (0.6.0 and later)

| Layer | Choice | State |
| --- | --- | --- |
| Display protocol | Wayland | Not started |
| Desktop technology | Qt 6 and QML | Not started |
| Compositor / window management | YeeYee compositor (original) | Not started |
| Graphics | Vulkan/OpenGL where supported, software fallback | Not started |
| Audio | PipeWire | Not started |
| Networking UI/stack | NetworkManager | Not started (live ISO uses dhcpcd) |
| Login manager / lock screen | YeeYee own | Not started |
| Settings | Unified YeeYee Settings app | Not started |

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
