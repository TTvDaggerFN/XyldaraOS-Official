# YeeYeeOS Linux roadmap

Status date: 2026-12-29. This roadmap replaces the custom-kernel roadmap.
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
| Window management | done in QEMU | `labwc` 0.20.3 (wlroots stacking compositor) replaces `cage`; YeeYee titlebar theme; labwc defaults plus F10/Super+Space Start, Super+Return Settings, Super+E Files, Super+L lock, XF86 audio keys. Opens, Alt+F4 close, Super+E, Super+L, dock Start/Settings/Files mouse clicks, a Start launcher row click, mouse clicks on the titlebar maximize/restore/minimize/close buttons (Alt+Tab brings a minimized window back), and mouse drags that move the window by its titlebar and resize it from the right edge were exercised in `tests/test-iso-boot.py`; edge snapping and corner resizing were not |
| Desktop shell on layer-shell | done in QEMU | `yee-shell` (Qt 6 / QML + LayerShellQt): desktop background layer, top bar, and bottom dock surface with Start launcher and Power panel; F10 toggles Start, Enter opens the selected app, Esc closes |
| Start Menu | done in QEMU | Launcher rows for YeeYee Settings and YeeYee Files with Up/Down/Enter/Esc; keyboard (F10, Enter) and mouse (dock Start button, click on the Settings row) paths are tested |
| Login manager / lock screen | done in QEMU | `yee-login` on tty1 runs a private labwc (`/etc/yee-login/labwc/rc.xml`, no autostart) with `yee-lockscreen --login` as primary client; `yee-lockscreen` (Qt offscreen + wl_shm, xkbcommon, `ext-session-lock-v1`) authenticates through PAM service `yee-login` (`pam_unix`). Test: login screen renders, wrong password rejected, `root`/`yeeyee` starts `yee-session`, Super+L locks, lock screen rejects wrong password and unlocks. The test clicks outside and on the password field before typing on both the login and lock screens (typing and Enter are ignored while the field is unfocused), opens the Power panel by clicking Power in the dock, and clicks its Lock button with the mouse before clicking the password field and unlocking |
| Settings application | partial | `yee-settings`: System, Hardware, Network, Audio, and Display panes over live data (Up/Down or Left/Right switch panes, F5/Refresh re-reads). The Network pane has real NetworkManager controls (device Disconnect/Connect, Wi-Fi radio off/on, Scan, join form) and the Audio pane has real WirePlumber controls (output-device list with a green Default badge where a click makes that device the default output through WirePlumber, Volume down, Volume up in 5% steps, Mute/Unmute through `wpctl`, level meter, live percentage); System, Hardware, and Display remain read-only. Test switches to the Network pane, clicks Disconnect, Connect, and the Wi-Fi radio button with the mouse (state checked through `--network-json`), and also exercises the actions through `yee-settings --network-action`. Against a simulated Wi-Fi access point (`yee-wifi-sim`) the test clicks the sidebar Network row, clicks Scan, scrolls the list with the mouse wheel, clicks the listed network, types a wrong password (rejected with an error message) and the right password in the join form, and checks the joined state with DHCP. The test also clicks the sidebar Audio row and the Volume down, Volume up, and Mute buttons, checking the volume steps and the mute toggle through `wpctl`, adds a PipeWire null sink from the shell, clicks Refresh, clicks the YeeYee Lab Output row and then the Built-in Audio row, checking the default output with `wpctl` and `yee-settings --audio-json`, destroys the null sink, clicks the sidebar System, Hardware, and Display rows (pane redraw, red selection bar on the clicked row), and clicks Refresh after setting the sink to 0.25 from the shell (the Audio pane then shows 25% and a new "Updated" time, and 40% again after a second refresh), and presses F5 with the sink at 0.25 after the Wi-Fi form was used (the pane shows 25% and matches the Refresh-button result outside the "Updated" time, then 40% again after a second F5; pane switches and a closing join form return keyboard focus to the window). The System, Hardware, and Display panes have no controls; real Wi-Fi hardware was not tested |
| Hardware detection service | done in QEMU | `yee-hwd` (Qt 6 Core) and enabled `yee-hwd.service` write `/run/yeeyee/hardware.json`; report checked by the boot test. No driver installs |
| Networking (NetworkManager) | done in QEMU | `NetworkManager` 1.58 + `wpa_supplicant` + `systemd-resolved` (`dns=systemd-resolved`) replace `iwd`, `systemd-networkd`, and `dhcpcd`; networkd units are masked. Test: `enp0s2` connected via DHCP (`10.0.2.15/24`, MAC `52:54:00:12:34:56`), disconnect, reconnect, and Wi-Fi radio off/on through `yee-settings --network-action`. Wi-Fi scan and join (WPA2-PSK, wrong and right password, DHCP lease) verified in QEMU against a simulated access point (`yee-wifi-sim`: `mac80211_hwsim` + `hostapd` + `dnsmasq`); real wireless hardware and real access points untested |
| Audio (PipeWire) | partial | `pipewire` 1.6 + `wireplumber` 0.5 + `pipewire-pulse` + `pipewire-alsa` started by `yee-session`, which waits for the PipeWire socket before starting WirePlumber (startup race fix); both daemons run in the test and `wpctl` controls the XF86 keys. The YeeYee Settings Audio pane lists the output devices and changes the default output through WirePlumber, plus volume (5% steps) and mute through `wpctl`; the boot test clicks Volume down, Volume up, Mute, and output rows with the mouse (the second output was a PipeWire null sink). No per-application mixer, no automatic hot-plug refresh, no real sound hardware test, and no sound output check |
| File manager | done in QEMU | `yee-files`: Places sidebar, folder navigation, text/image/binary preview, and `--list PATH` JSON output. Copy, Move, Rename, and Delete work on the selected file or folder through the toolbar (Copy…, Move…, Rename…, Delete), F2, and the Delete key: a click selects an item (a folder opens with a double-click or Enter), a modal dialog takes the new name or destination folder path (Enter confirms, Esc cancels), Copy and Move recurse into folders, an existing target name is refused with a message, and a green status line reports the result. No multi-select, drag and drop, overwrite prompt, undo, or trash; changes stay in RAM. Tested in QEMU with mouse and keyboard input on a `/root/lab` fixture: F2 rename, copy of a file and of a folder, move, and delete, each result checked on disk from the serial shell |
| Automated QEMU boot + desktop test | done | `tests/test-iso-boot.py`: 48/48 checks in 500.64 s (KVM): boot, tools, firmware/NetworkManager/login tools, `yee-hwd --json`, `yee-files --list`, login screen, typing ignored until the password field is clicked, wrong password rejected, sign-in after clicking the field starts `yee-session`, labwc + layer-shell shell, PipeWire/WirePlumber, NetworkManager wired DHCP, disconnect/reconnect + Wi-Fi radio actions, rendered desktop, F10 Start, Enter opens Settings window, Network pane switch, mouse clicks on Disconnect/Connect and the Wi-Fi radio button, Alt+F4 closes it, Super+E opens Files window, Super+L lock screen, lock typing ignored until the field is clicked and wrong/right password, mouse clicks on dock Power and the Power panel Lock button, dock Start + Settings row click, dock Settings, mouse clicks on the Settings titlebar maximize/restore/minimize/close buttons with Alt+Tab restoring the minimized window, mouse drags that move the window (+60, +15) and resize it from the right edge (-120 px), dock Files, the YeeYee Files operations on a `/root/lab` fixture (Home button click, folder row click and Enter, a file renamed with F2 and Enter, the renamed file and the `docs` folder copied with Copy… and the dialog Copy button, a file moved with Move… and Enter, a file deleted with the Delete key and the dialog Delete button; results checked on disk from the serial shell), the simulated Wi-Fi access point `yee-wifi-sim` (mouse click on the Settings sidebar Network row and on Scan; mouse wheel scroll; click on the listed network; join form with a wrong password rejected by NetworkManager and the right password joining `YeeYee-Lab` with DHCP IPv4 `192.168.60.18/24`), mouse clicks on the Settings Audio pane (Volume down and Volume up change the `wpctl` volume 0.40 → 0.35 → 0.40; Mute and Unmute toggle the mute flag and redraw the meter and state text; a PipeWire null sink added from the shell appears in the output list after a Refresh click, a click on its row makes it the default sink, and a click on the built-in row switches back, checked with `wpctl`), mouse clicks on the Settings sidebar System, Hardware, and Display rows (screen diffs 12.9%, 11.4%, and 5.0% vs the previous pane, red selection accent on the clicked row), a mouse click on Refresh (the Audio pane switches from 40% to 25% and the meter from 2332 to 1452 green pixels after an out-of-band `wpctl` change, then back to 2332), the F5 key (the Audio pane switches from 40% to 25% and back to 40%, 0 pixels differ from the Refresh-button result outside the "Updated" time box), a mouse click on the Power panel Restart button (systemd reboot target and `reboot: Restarting system` on serial, QEMU stays alive, the ISO boots again, and a second mouse sign-in returns to the desktop), and the Power panel Power off button (final check: VM powers off cleanly, QEMU exit code 0 in 3.9 s, serial shows `reboot: Power down` and the systemd power-off target) |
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
