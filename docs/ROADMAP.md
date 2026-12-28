# YeeYeeOS Linux roadmap

Status date: 2026-12-28. This roadmap replaces the custom-kernel roadmap.
The old kernel work is preserved on `main` (tag `kernel-0.4.0-preview`).

Status values: **done** means built and tested; **partial** means some real
code exists; **not started** means no code yet.

## 0.5.0 — Linux Foundation

| Item | Status | Notes |
| --- | --- | --- |
| Arch build environment | done | `linux/scripts/setup-arch-env.sh`: official Arch bootstrap in proot, pacman keyring, archiso/tooling |
| Bootable development ISO | done | `linux/scripts/build-iso.sh`: live Arch rootfs (squashfs), systemd-boot, Linux 7.3.11, UEFI El Torito ISO; 6/6 checks in `tests/test-iso-boot.py` (19.94 s, KVM) |
| Kernel and boot configuration | done | Linux 6.x, archiso initramfs hooks, serial + tty1 autologin, `yee-release` marker |
| Repository migration | done | `linux-foundation` branch, old kernel refs preserved, YeeYee AI kept, migration notes in `docs/MIGRATION.md` |
| Real hardware validation of the new ISO | not started | Only QEMU/OVMF has booted the new ISO so far |

## 0.6.0 — Desktop Foundation

| Item | Status | Notes |
| --- | --- | --- |
| Wayland compositor | done | `cage` (wlroots 0.20) kiosk compositor on tty1, DRM + wlroots pixman software renderer |
| QML desktop shell | done (first screen) | `yee-shell` (Qt 6 / QML, Qt Quick software backend): top bar, live clock/date, system card, dock; built from `linux/shell/` and installed in the live ISO |
| Start Menu | partial | Start button or F10 opens the system overview panel; no app launching or search yet |
| Dock | partial | Start and Power buttons; no application icons or launchers yet |
| Power panel | done | Restart and Power off buttons call `systemctl reboot` / `systemctl poweroff` |
| Window management | not started (superseded in 0.7.0) | One fullscreen shell client in 0.6.0; labwc window management arrived in 0.7.0 |
| Firmware, microcode, networking for real hardware | done (untested on hardware) | `intel-ucode`, `amd-ucode`, 402 MiB of `linux-firmware` (default set without `linux-firmware-amd`), `iwd` + `systemd-networkd` + `systemd-resolved` enabled |
| Real hardware validation of the 0.6.0 ISO | not started | Lenovo B50 test report needed |
| Automated QEMU boot + desktop test | done | `tests/test-iso-boot.py`: 9/9 checks (boot, firmware/ucode/network services, cage + yee-shell, rendered 1280x800 shell, F10 Start panel open/close) |

## 0.7.0 — System Integration

| Item | Status | Notes |
| --- | --- | --- |
| Window management | done in QEMU | `labwc` 0.20.3 (wlroots stacking compositor) replaces `cage`; YeeYee titlebar theme; labwc defaults plus F10/Super+Space Start, Super+Return Settings, Super+E Files, XF86 audio keys. Opens, Alt+F4 close, and Super+E were exercised in `tests/test-iso-boot.py`; mouse drag/resize was not |
| Desktop shell on layer-shell | done in QEMU | `yee-shell` (Qt 6 / QML + LayerShellQt): desktop background layer, top bar, and bottom dock surface with Start launcher and Power panel; F10 toggles Start, Enter opens the selected app, Esc closes |
| Start Menu | done in QEMU | Launcher rows for YeeYee Settings and YeeYee Files with Up/Down/Enter/Esc; F10 and mouse click paths exist but only the keyboard path is tested |
| Login manager / lock screen | not started | agetty autologin still starts the tty1 session |
| Settings application | partial | `yee-settings`: System, Hardware, Network, Audio, and Display panes show live facts from `yee-hwd --json`, processes, and the Qt session; Refresh re-reads them. No change controls yet |
| Hardware detection service | done in QEMU | `yee-hwd` (Qt 6 Core) and enabled `yee-hwd.service` write `/run/yeeyee/hardware.json`; report checked by the boot test. No driver installs |
| Networking (NetworkManager) | not started | `iwd`, `systemd-networkd`, and `systemd-resolved` stay in place; no desktop network UI |
| Audio (PipeWire) | partial | `pipewire` 1.6 + `wireplumber` 0.5 + `pipewire-pulse` + `pipewire-alsa` started by `yee-session`; both daemons run in the test and `wpctl` controls the XF86 keys. No mixer UI in Settings yet |
| File manager | partial (read-only) | `yee-files`: Places sidebar, folder navigation, text/image/binary preview, and `--list PATH` JSON output. No copy, move, rename, or delete |
| Automated QEMU boot + desktop test | done | `tests/test-iso-boot.py`: 15/15 checks in 46.94 s (KVM): boot, tools, firmware, `yee-hwd --json`, `yee-files --list`, labwc + layer-shell shell, PipeWire/WirePlumber, rendered desktop, F10 Start, Enter opens Settings window, Alt+F4 closes it, Super+E opens Files window |
| Real hardware validation of the 0.7.0 ISO | not started | Lenovo B50 test report needed |

## 0.8.0 — YeeYee Ecosystem

| Item | Status |
| --- | --- |
| YeeYee Runtime (YYR) | not started |
| `.yee` application packages | not started |
| YeeYee Store | not started |
| YeeYee Browser | not started |
| YeeYee Defender | not started |

## 0.9.0 — Installation and Testing

| Item | Status |
| --- | --- |
| Graphical installer | not started |
| Recovery environment | not started |
| Hardware compatibility testing | partial (QEMU only for the Linux ISO; old kernel had a user-reported Lenovo B50 boot) |
| Performance testing | not started |
| Security testing | not started |

## 1.0.0 — Initial Public Release

| Item | Status |
| --- | --- |
| Stable bootable ISO | not started |
| Complete desktop experience | not started |
| Documentation and installation guide | partial (foundation docs exist) |
| Release packaging | not started |

## Open design items

- YeeYeeFS management layer: define on top of ext4/btrfs rather than a new
  kernel file system.
- YYR sandbox and packaging format: decide before implementing; no fake
  claims about isolation or Windows compatibility.
- Licensing split: proprietary YeeYee components vs Arch/GPL third-party
  packages; see `docs/LICENSING.md`.
- Driver detection must never install untrusted packages automatically.
