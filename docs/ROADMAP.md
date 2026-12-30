# YeeYeeOS Linux roadmap

Status date: 2026-12-30. This roadmap replaces the custom-kernel roadmap.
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
| Window management | done in QEMU | `labwc` 0.20.3 (wlroots stacking compositor) replaces `cage`; YeeYee titlebar theme; labwc defaults plus F10/Super+Space Start, Super+Return Settings, Super+E Files, Super+L lock, XF86 audio keys. Opens, Alt+F4 close, Super+E, Super+L, dock Start/Settings/Files mouse clicks, a Start launcher row click, mouse clicks on the titlebar maximize/restore/minimize/close buttons (Alt+Tab brings a minimized window back), and mouse drags that move the window by its titlebar and resize it from the right edge, drags from the titlebar to the left or right edge that snap the window to that half of the usable area, a drag to the top-left corner that snaps it to that quarter, a drag to the top edge that maximizes it, and drags on the bottom-right and top-left corners that resize width and height together were exercised in `tests/test-iso-boot.py` |
| Desktop shell on layer-shell | done in QEMU | `yee-shell` (Qt 6 / QML + LayerShellQt): desktop background layer, top bar, and bottom dock surface with Start launcher and Power panel; F10 toggles Start, Enter opens the selected app, Esc closes |
| Start Menu | done in QEMU | Launcher rows for YeeYee Settings and YeeYee Files with Up/Down/Enter/Esc and a search box below the rows that filters them as you type (Enter opens the match, Esc clears the text first, then closes); keyboard (F10, Enter, typed `fil`), mouse (dock Start button, click on the Settings row) paths are tested |
| Login manager / lock screen | done in QEMU | `yee-login` on tty1 runs a private labwc (`/etc/yee-login/labwc/rc.xml`, no autostart) with `yee-lockscreen --login` as primary client; `yee-lockscreen` (Qt offscreen + wl_shm, xkbcommon, `ext-session-lock-v1`) authenticates through PAM service `yee-login` (`pam_unix`). Test: login screen renders, wrong password rejected, `root`/`yeeyee` starts `yee-session`, Super+L locks, lock screen rejects wrong password and unlocks. The test clicks outside and on the password field before typing on both the login and lock screens (typing and Enter are ignored while the field is unfocused), opens the Power panel by clicking Power in the dock, and clicks its Lock button with the mouse before clicking the password field and unlocking |
| Settings application | done in QEMU | `yee-settings`: System, Hardware, Network, Audio, and Display panes over live data (Up/Down or Left/Right switch panes, F5/Refresh re-reads). Network pane: NetworkManager controls (device Disconnect/Connect, Wi-Fi radio off/on, Scan, join form). Audio pane: WirePlumber controls for the default output (output-device list with a green Default badge where a click makes that device the default output, Volume down, Volume up in 5% steps, Mute/Unmute, level meter, live percentage), the default input (Volume down, Volume up, Mute/Unmute), and each playback stream (Vol -, Vol +, Mute/Unmute), plus a 1.5 s hot-plug watch that refreshes devices and streams without a click. System pane: COMPUTER NAME field with Apply (`hostnamectl`, live session only). Display pane: SCREEN card with the active labwc output from `wlr-randr` (name, current mode, scale), a chip for every reported mode, and scale presets 100% and 75%; a click changes the mode or scale at once (live session only). TOP BAR CLOCK buttons write `/etc/yeeyee/display.conf` (24-hour clock on/off, seconds on/off) and the shell clock follows within a second. The Hardware pane and the other Display facts stay read-only. CLI: `--network-json`/`--network-action`, `--audio-json`/`--audio-action` (output, input, stream actions), `--system-json`/`--system-action set-hostname`, `--display-json`/`--display-action` (`set-clock24`, `set-seconds`, `set-mode`, `set-scale`; output actions need the session environment). Tested in QEMU: pane switching by keyboard and mouse, Network controls and the Wi-Fi join against `yee-wifi-sim`, output volume/mute, a PipeWire null sink listed and removed without a click (hot-plug), output-device clicks (WirePlumber default), input volume/mute, a `pw-cat` playback stream in the Applications list with its volume/mute buttons, the computer name field with Apply (checked through `/proc/sys/kernel/hostname`, restored through the CLI), the TOP BAR CLOCK buttons (checked in `display.conf` and in top-bar clock pixels), the SCREEN resolution chips (1024 × 768 and back to 1280 × 800, checked with `wlr-randr` and the screendump size) and scale buttons (75% and back to 100%, checked with `wlr-randr` and the desktop pixels), Refresh and F5. The null sink and `pw-cat` silence were test inputs, not real sound hardware |
| Hardware detection service | done in QEMU | `yee-hwd` (Qt 6 Core) and enabled `yee-hwd.service` write `/run/yeeyee/hardware.json`; report checked by the boot test. `yee-hw-report` (with `--tone`) writes a hardware test bundle (`report.md`, `hardware.json`, `logs/`) checked by the boot test, and `getty@tty2.service` adds a text console for physical-machine runs (docs/HARDWARE_TEST_KIT.md). No driver installs |
| Networking (NetworkManager) | done in QEMU | `NetworkManager` 1.58 + `wpa_supplicant` + `systemd-resolved` (`dns=systemd-resolved`) replace `iwd`, `systemd-networkd`, and `dhcpcd`; networkd units are masked. Test: `enp0s2` connected via DHCP (`10.0.2.15/24`, MAC `52:54:00:12:34:56`), disconnect, reconnect, and Wi-Fi radio off/on through `yee-settings --network-action`. Wi-Fi scan and join (WPA2-PSK, wrong and right password, DHCP lease) verified in QEMU against a simulated access point (`yee-wifi-sim`: `mac80211_hwsim` + `hostapd` + `dnsmasq`); real wireless hardware and real access points untested |
| Audio (PipeWire) | done in QEMU | `pipewire` 1.6 + `wireplumber` 0.5 + `pipewire-pulse` + `pipewire-alsa` started by `yee-session`, which waits for the PipeWire socket before starting WirePlumber (startup race fix); both daemons run in the test and `wpctl` controls the XF86 keys. The YeeYee Settings Audio pane lists output devices (a click makes the default output through WirePlumber), the default input, and each playback stream, with volume (5% steps) and mute through `wpctl` and a hot-plug watch; the boot test clicks output, input, and stream buttons and output rows with the mouse (the second output was a PipeWire null sink; the stream was `pw-cat` playing silence). No real sound hardware test and no audible output check |
| File manager | done in QEMU | `yee-files`: Places sidebar, folder navigation, text/image/binary preview, and `--list PATH` JSON output. Copy, Move, Rename, Delete, Trash, and Undo through the toolbar (Copy…, Move…, Rename…, Delete, Trash, Undo) plus the **New folder** button and the header **search box**, F2, Ctrl+Z, and the Delete key: a click selects an item, Ctrl+click and Ctrl+A select several, dragging on the empty list area draws a rubber band that selects every row it touches, a modal dialog takes the new name or destination folder path (Enter confirms, Esc cancels), Copy and Move recurse into folders and ask **Replace existing item?** before replacing an existing name (the old copy goes to the Trash), **Trash** moves to `~/.local/share/Trash` with a `.trashinfo` file, **Undo** steps back through copy, move, rename, trash, delete, new folder, and replace (Delete keeps the item in a session undo area `~/.local/share/yee-files/undo` that is removed when Files closes), and dragging a row onto a folder row moves it (a name conflict opens the same Replace prompt). A green status line reports the result. The **New folder** button asks for a folder name and creates it (Undo removes it while empty); the **search box** in the header searches below the open folder by name on Enter, shows each match with its folder, previews a clicked result, and opens the containing folder with the file selected on Enter (Esc clears it). Limits: a drag works within the open folder only (no drag between windows or drag copy), search matches names only below the open folder (no content search), and changes last for the live session. Tested in QEMU with mouse and keyboard input on a `/root/lab` fixture: F2 rename, copy of a file and of a folder, move, delete, Trash + Undo, Ctrl+click multi-select into the Replace prompt with Replace and Ctrl+Z Undo, drag and drop, rubber-band selection with Trash + Ctrl+Z, a drag onto a folder with a name conflict into the Replace prompt with Replace and Ctrl+Z, Delete + Undo (the file waits in the session undo area and closing Files removes it), New folder + Undo, and a search for a subfolder file with preview and reveal, each result checked on disk from the serial shell |
| Automated QEMU boot + desktop test | done | `tests/test-iso-boot.py`: 64/64 checks in 912.69 s (KVM): boot, tools, firmware/NetworkManager/login tools, `yee-hwd --json`, `yee-files --list`, login screen, typing ignored until the password field is clicked, wrong password rejected, sign-in after clicking the field starts `yee-session`, labwc + layer-shell shell, PipeWire/WirePlumber, NetworkManager wired DHCP, disconnect/reconnect + Wi-Fi radio actions, rendered desktop, F10 Start launcher, the launcher search box (`fil` filters to YeeYee Files, Enter opens it), Enter opens the Settings window, Network pane switch, mouse clicks on Disconnect/Connect and the Wi-Fi radio button, Alt+F4 closes it, Super+E opens the Files window, Super+L lock screen, lock typing ignored until the field is clicked and wrong/right password, mouse clicks on dock Power and the Power panel Lock button, dock Start + Settings row click, dock Settings, mouse clicks on the Settings titlebar maximize/restore/minimize/close buttons with Alt+Tab restoring the minimized window, mouse drags that move the window (+60, +15) and resize it from the right edge (-120 px; the vacated strip shows the desktop again), titlebar drags to the left/right edges that snap the window to that half of the usable area, to the top-left corner that snap it to that quarter, and to the top edge that maximize it (restored with the maximize button), and bottom-right and top-left corner drags that resize width and height together (the vacated strips show the desktop again), dock Files, the YeeYee Files operations on a `/root/lab` fixture (Home button click, folder row click and Enter, F2 rename and Enter, Copy… for a file and the `docs` folder, Move… and Enter, Delete key and dialog Delete button, Trash + Undo, Ctrl+click multi-select into the Replace prompt with Replace and Ctrl+Z, drag of a file row onto a folder row, rubber-band selection with Trash + Ctrl+Z, a drag onto a folder row with a name conflict into the Replace prompt with Replace + Ctrl+Z, Delete + Undo (the file waits in the session undo area and closing Files removes it), New folder + Undo, and a search for a subfolder file with preview and reveal; results checked on disk from the serial shell), the simulated Wi-Fi access point `yee-wifi-sim` (sidebar Network row click, Scan, mouse wheel scroll, click on the listed network, join form with a wrong password rejected and the right password joining `YeeYee-Lab` with DHCP), the Audio pane (Volume down/up 0.40 → 0.35 → 0.40, Mute/Unmute, hot-plug listing of a null sink, output-row clicks switching the default sink through WirePlumber and back, the row disappearing after `pw-cli destroy`, input Volume down/up 1.00 → 0.95 → 1.00 and Mute/Unmute, a `pw-cat` stream listed under APPLICATIONS with its Vol -/Vol +/Mute/Unmute buttons and the list empty again after `pkill`), the System pane (sidebar click, COMPUTER NAME field + Ctrl+A + typed `yee-lab` + Apply -> kernel hostname and `--system-json` `yee-lab`, CLI restore `yee-live`), the Hardware and Display panes, the Display TOP BAR CLOCK buttons (Seconds on/off and 24-hour on/off checked in `display.conf` and in the top-bar clock pixels), the Display SCREEN resolution and scale controls (1024 × 768 chip and back to 1280 × 800, 75% and 100% buttons; checked with `wlr-randr`, the screendump sizes, and the green messages), the Refresh button and F5 key re-reading a 0.25 volume change, the hardware test kit (`getty@tty2.service` active; `yee-hw-report --tone` bundle with `report.md`, `hardware.json`, and 23 logs read back over serial), the Power panel Restart button (reboot, second boot, second sign-in), and the Power off button (clean shutdown, QEMU exit code 0). Real Wi-Fi and sound hardware were not tested |
| Real hardware validation of the 0.7.0 ISO | not started | Test kit ready: `docs/HARDWARE_TEST_KIT.md`, `yee-hw-report` in the ISO, evidence template `docs/test-evidence/hardware/README.md`; Lenovo B50 run and report still needed |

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
