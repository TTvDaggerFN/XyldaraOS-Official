# XYLDARA OS hardware compatibility

Status date: 2027-01-01. Only tested configurations are listed as verified.

## Verified with the XYLDARA OS 0.7.0 development ISO

| Item | Value | Status | Evidence |
| --- | --- | --- | --- |
| Machine | QEMU `q35`, `-m 1536`, `-smp 2`, KVM when available (baseline); 8 QEMU hardware profiles (q35 and i440FX, 1024/1536/2048 MiB, 1/2 vCPU, SATA/IDE/virtio-scsi CD-ROM, virtio/std VGA, virtio-net/e1000, KVM/TCG) | Verified in QEMU | `tests/test-iso-boot.py` and `tests/test-hw-matrix.py` results; [HARDWARE_MATRIX.md](HARDWARE_MATRIX.md) |
| Firmware | OVMF 2024.02 (`OVMF_CODE_4M.fd` + fresh `OVMF_VARS_4M.fd`), UEFI | Verified | Boot marker, serial log, screendump |
| Boot media | El Torito UEFI CD-ROM (ISO with attached FAT EFI system partition, systemd-boot) | Verified | ISO boot test |
| Installed disk | 8 GiB virtio target disk installed by Xyldara Installer 0.1 preview (GPT, 512 MiB FAT32 ESP `XYLDARA_ESP`, ext4 root `xyldara-root`, systemd-boot, kernel + initramfs on the ESP), then booted alone with fresh OVMF variables (no ISO) | Verified in QEMU | Installer window check, installed-boot check (`tests/test-iso-boot.py`); real disks not tested |
| CPU | x86_64 virtual CPU (host passthrough under KVM), 2 cores | Verified | `xyldara-hwd --json`, kernel log |
| Memory | 1447 MiB visible to the live system | Verified | `xyldara-hwd --json` |
| Display | QEMU virtio-gpu, 1280x800 DRM output, labwc with wlroots pixman renderer, Qt Quick software rendering | Verified | QMP screendumps of the login screen (focused, unfocused, focused again, error), lock screen (via Super+L, unfocused, error, via the Power panel Lock button), desktop, Start launcher (F10 and dock click, the search box with `fil` typed and the single Files row), Power panel (before Lock, Restart, and Power off), Settings (System pane opened from the sidebar with the COMPUTER NAME card, the field with `xyldara-lab` and `Computer name changed.`, the REGIONAL card with `Europe/Berlin`, `America/Chicago`, and `Deutsch` selected, the KEYBOARD card with `Deutsch` selected, the NETWORK PROXY card before Apply (`Not set`), after Apply (`http://proxy.lab:8080`), and after Clear (`Not set`), Hardware, Display with the SCREEN card (22 mode chips, 100%/75%) and the TOP BAR CLOCK card, the 1024x768 screen after the 1024 × 768 chip click, the 1280x800 screen after the 1280 × 800 chip click, the 75% scale desktop, the 100% scale desktop, top bar with seconds `23:05:39` and the green message, top bar with 12-hour `11:05 PM` and the message, Network, disconnected, reconnected, Wi-Fi off/on, Wi-Fi list and scan, join form, wrong-password error, joined network, Audio pane, volume down, volume up, muted, unmuted, the INPUT VOLUME card, input down, input up, input muted with a grey meter and red Unmute, input unmuted, Audio pane before and after Refresh and restored, Audio pane before and after F5 and restored, output-device list with the built-in sink and the Xyldara Lab Output null sink, after a click on the lab output, after a click back on the built-in sink, after the null sink is destroyed and the row is gone, the APPLICATIONS list with the `pw-cat` stream row and after `pkill` when it is empty again, maximized, minimized, moved, resized, closed from the titlebar, snapped to the right half, left half, and top-left quarter, maximized by a top-edge drag and restored, resized from the bottom-right and top-left corners), Files (empty home from the dock click, the folder opened from the launcher search; the lab folder with a selected file and text preview; the rename dialog; the renamed file with status; the copy dialog; the copied file; the copied folder; the move dialog; the moved file; the delete dialog; the deleted file; the green status after Trash and after Undo; the Replace existing item? dialog; after Replace; after Ctrl+Z Undo; after the drag and drop with the green status; the rubber band over two rows while dragging; after Trash of both selected rows; after Ctrl+Z Undo; the Replace prompt from a drag name conflict; after Replace; after Ctrl+Z Undo; the Delete dialog with the Undo note; after Delete; after Undo; the New folder dialog and the created folder; after Undo of the new folder; the search result row for a subfolder file; the search preview; the containing folder opened with the file selected; and the close of Files that removes the session undo folder), restored desktop, the login screen after Restart, and the desktop after the second sign-in |
| Input | QEMU virtio keyboard (QMP `send-key`) and virtio tablet pointer (QMP `input-send-event` absolute motion, press, release): typing passwords, Enter, F10, Alt+F4, Super+E, Super+L, F5 in Settings after the Wi-Fi form, the new file name and destination folder paths in the Xyldara Files dialogs, and F2 and the Delete key in Xyldara Files; typing the Wi-Fi password in the Settings join form and `proxy.lab:8080` in the NETWORK PROXY field; mouse clicks on the KEYBOARD Deutsch chip, the NETWORK PROXY Apply and Clear buttons, the login and lock password fields (focus/unfocus), dock Power, Start, Settings, and Files buttons, the Start launcher Settings row, the Power panel Lock, Restart, and Power off buttons, Settings sidebar System, Hardware, Display, and Audio rows, Refresh button in the Settings header, Disconnect/Connect buttons, Wi-Fi radio button, Scan button, listed network row, join form password field and Connect button, Volume down, Volume up, and Mute buttons, output-device rows (Xyldara Lab Output and Built-in Audio Analog Stereo), the OK button on the COMPUTER NAME card, the Seconds and 24-hour clock buttons in the Display pane, the 1024 × 768 and 1280 × 800 resolution chips and the 100% and 75% scale buttons in the Display pane, the input Volume down, Volume up, and Mute buttons, the application row Vol -, Vol +, Mute, and Unmute buttons, the Settings titlebar maximize/restore/minimize/close buttons, and in Xyldara Files the Home button, the file and folder rows, the Copy…, Move…, Rename…, Trash, Undo, and New folder toolbar buttons, the dialog Copy, Delete, Replace, and Create buttons, Ctrl+click on a file row, the header search box and a search result row, and the Trash and Undo toolbar buttons after a rubber-band drag; typing `fil` in the Start launcher search, the computer name in the Settings field, F2, Enter, Delete, the new folder name, and the search text in Xyldara Files; mouse drags on the Settings titlebar (move, and to the left/right edges and top-left corner to snap, and to the top edge to maximize) and on the right edge and the bottom-right and top-left corners (resize), a rubber-band drag across file rows, and a file row dragged onto a folder row in Xyldara Files; mouse wheel scrolling of the Settings Network pane | Keyboard (including the launcher search, F5 in Settings, Ctrl+A and typing the computer name, and F2, Enter, Delete, Ctrl+Z, the new folder name, and the search text in Xyldara Files) and those mouse clicks, drags, and wheel scrolls verified | Login and lock screen focus/password tests, Start launcher and search, Settings, Files, lock, mouse, close, titlebar, move/resize, edge/corner snapping, corner resize, Wi-Fi scan/join, audio volume/mute/output picker/input/mixer/hot-plug, computer name, top-bar clock, display mode/scale, Settings panes, Refresh, F5, Restart/reboot, and Power off shutdown tests; Xyldara Files rename, copy, move, delete, trash, undo, replace, drag, rubber-band select, drag Replace prompt, delete undo, new folder + Undo, and file search with preview and reveal tests checked on disk (including the session undo area being removed when Files closes) |
| Power management | QEMU without `-no-reboot`; dock Power → panel Lock / Restart / Power off (`systemctl reboot` / `systemctl poweroff`) | Restart verified: systemd reboot target ("Reached target System Reboot", "Finished System Reboot") and `reboot: Restarting system` on serial, QEMU stayed alive, the ISO booted again and a second mouse sign-in returned to the desktop. Power off verified: clean systemd shutdown ("Reached target System Power Off"), QEMU exit code 0 in 3.9 s, `reboot: Power down` on serial | Boot test, serial log |
| Audio device | QEMU Intel HDA (`intel-hda` + `hda-duplex`, `-audiodev none`); built-in sink and source `Built-in Audio Analog Stereo` (`alsa_output.pci-0000_00_03.0.analog-stereo`, `alsa_input.pci-0000_00_03.0.analog-stereo`); a PipeWire null sink `xyldara_lab_output` (description `Xyldara Lab Output`) added by the test with `pw-cli`; a `pw-cat` playback stream of a generated silent WAV file | Verified that PipeWire + WirePlumber run and list the sink, the source, and the stream; Xyldara Control Audio pane clicks verified with `wpctl`: output volume 0.40 → 0.35 → 0.40 (5% steps) and mute on/off; the null sink appears in the output list without a click (hot-plug watch) and disappears again 3.5 s after `pw-cli destroy`; a click on `Xyldara Lab Output` makes it the default sink (`wpctl inspect @DEFAULT_AUDIO_SINK@` → `xyldara_lab_output`, 100%), a click on `Built-in Audio Analog Stereo` makes the HDA sink the default again (40%); input volume 1.00 → 0.95 → 1.00 and mute on/off; the `pw-cat` stream is listed under APPLICATIONS and its Vol -/Vol +/Mute/Unmute buttons change that stream's `wpctl get-volume <node>`; real sound hardware, audible sound output, and recording were not tested | Boot test (`wpctl` + `xyldara-control --audio-json` + Settings Audio pane), manual `wpctl status` |
| Network device | QEMU virtio-net (`enp0s2`), NetworkManager 1.58, DHCP `10.0.2.15/24`, MAC `52:54:00:12:34:56`; simulated Wi-Fi for tests (`xyldara-wifi-sim`: `mac80211_hwsim` radios `wlan0`/`wlan1`, `hostapd` WPA2-PSK access point `Xyldara-Lab`, `dnsmasq` DHCP `192.168.60.0/24`) | Verified: DHCP, disconnect, reconnect, Wi-Fi radio off/on; Wi-Fi Scan, join form (wrong password rejected, right password joins `Xyldara-Lab` with DHCP IPv4 `192.168.60.18/24`) against the simulated access point; no real Wi-Fi radio present in QEMU | Boot test via `xyldara-control --network-json`, `--network-action`, and the Settings UI |

## QEMU hardware profile matrix (2027-01-01)

`tests/test-hw-matrix.py` boots the 0.7.0 ISO in 8 QEMU hardware profiles
and passed **8/8 profiles in 506.54 s** (QEMU 8.2.2, KVM, OVMF 2024.02):
q35 baseline (1536 MiB, 2 vCPU), 1024 MiB (945 MiB visible), 2048 MiB
(1951 MiB), 1 vCPU, i440FX `pc` (IDE CD-ROM, `ens3`), virtio-scsi CD-ROM,
std VGA + Intel `e1000` (`bochs-drm`, `e1000`), and TCG `qemu64` (boot
147.8 s, login screen 226.5 s). Each profile passed 21 checks: boot marker,
serial shell, kernel cmdline, `xyldara-hwd --json` facts (DMI product, CPU
cores, memory, GPU, storage, NIC, HDA audio, microcode, linux-firmware),
`xyldara-hwd.service`, 0 failed units, DHCP, `XYLDARA_LOGIN_READY`,
lockscreen and labwc processes, login screen screendump (1280x800, 55.9%
lit), and clean power-off. See [HARDWARE_MATRIX.md](HARDWARE_MATRIX.md) and
evidence `docs/test-evidence/hardware-qemu-matrix-0.7.0.json`.

Real hardware (Lenovo B50 notebook and other physical machines) is still
**not tested**; see [HARDWARE_TEST_KIT.md](HARDWARE_TEST_KIT.md).

## Hardware support in the 0.7.0 live image

- **Linux firmware:** the `linux-firmware` default set is installed, 402 MiB
  under `/usr/lib/firmware`, with the `.zst` firmware files used by the 7.3
  kernel. It covers Intel Wi-Fi (`iwlwifi`, 109 files), Realtek (`rtl`,
  Ethernet and Bluetooth), Broadcom (`brcm`), AMD GPUs (`amdgpu`, `radeon`),
  NVIDIA (`nvidia`), Atheros (`ath`), MediaTek (`mt76`), plus audio and other
  devices.
- **Not included:** `linux-firmware-amd` (1.5 GiB of non-GPU AMD firmware:
  audio DSP, sensor hub, ISP). The full `linux-firmware` meta package pulls it
  in; the build disk here was too small. `nouveau` has no own top-level
  directory; the NVIDIA firmware package includes the `nvidia` directory.
  `mkinitcpio` reports harmless warnings for `aic94xx` and `xhci_pci_renesas`
  firmware that are not in the included set.
- **CPU microcode:** `intel-ucode` and `amd-ucode` are installed and included
  by the initramfs `microcode` hook.
- **Networking:** `NetworkManager` 1.58 is enabled with `wpa_supplicant` for
  Wi-Fi and `systemd-resolved` for DNS (`dns=systemd-resolved` in
  `/etc/NetworkManager/NetworkManager.conf`). `iwd`, `systemd-networkd`, and
  `dhcpcd` were removed; the `systemd-networkd` units are masked to `/dev/null`
  because the Arch `systemd` preset would otherwise enable them. Wired
  Ethernet gets DHCP automatically. In QEMU the virtio NIC (`enp0s2`) came up
  as `Wired connection 1` with `10.0.2.15/24`; disconnect, reconnect, and the
  Wi-Fi radio off/on switch were verified through `xyldara-control`. Xyldara
  Settings → Network shows the managed devices, Wi-Fi state, Scan, a network
  list, and a join form (SSID and password) that call `nmcli`; the test
  clicks the pane's Disconnect, Connect, and Wi-Fi radio buttons with the
  mouse and checks the resulting state. On a console you can also run
  `nmcli device wifi connect "<SSID>" password "<password>"`. Scanning and
  joining are verified in QEMU against a **simulated** access point:
  `xyldara-wifi-sim` loads `mac80211_hwsim` (radios `wlan0` and `wlan1`), runs
  `hostapd` (WPA2-PSK, SSID `Xyldara-Lab`) on `wlan1`, and serves DHCP with
  `dnsmasq`; the test clicks Scan, selects the listed network, types a wrong
  password (rejected) and the right password, and checks the joined device
  and lease. Nothing is started at boot. Real Wi-Fi adapters, real access
  points, and `wpa_supplicant` against real hardware are **untested**.
- **Audio:** `pipewire` 1.6, `pipewire-pulse`, `pipewire-alsa`, and
  `wireplumber` 0.5 are installed. `xyldara-session` starts `pipewire` directly
  and waits for its socket before starting `wireplumber` (the Arch user units
  skip root). The labwc XF86
  volume/mute keys call `wpctl`, and the Xyldara Control Audio pane changes
  the default output (WirePlumber), volume (5% steps), and mute (`wpctl`) for
  the output, the default input, and each playback stream, with level
  meters, percentages, and device names. A 1.5 s hot-plug watch adds and
  removes devices and streams without a click; Refresh, F5, and a pane
  switch still re-read everything. The second output device in the test was
  a PipeWire null sink and the playback stream was `pw-cat` playing silence;
  real sound hardware was not tested and there is no audible sound output
  check. There is no Bluetooth service (BlueZ is not installed).
- **Login and lock screen:** tty1 shows the XYLDARA OS login screen
  (`xyldara-login` + `xyldara-lockscreen`, PAM service `xyldara-login`) with a session
  picker for the live image accounts: `root` with password `xyldara` and
  `xyldara` (uid 1000, `/home/xyldara`) with password `xyldarauser`. A mouse click on a
  chip or Left/Right selects the account; PAM checks the selected account
  (`xyldara` is rejected for `xyldara`, `xyldarauser` is accepted). The `xyldara` desktop
  runs as `xyldara` (labwc, xyldara-shell, PipeWire, WirePlumber, `/run/user/1000`,
  `HOME=/home/xyldara`, `seatd` for DRM and input); ending the xyldara session
  returns to the login screen, and `root` signs in again for the rest of the
  test. The lockscreen uses `ext-session-lock-v1`, so it works under labwc
  without extra compositor plugins. Password-field pointer focus (a click
  outside unfocuses the field and typing is ignored until it is clicked),
  rejection of a wrong password, session start, Super+L locking, unlocking,
  and locking from the Power panel's Lock button (opened by clicking Power
  in the dock) were verified in QEMU. Per-user settings: `xyldara-control` runs
  as `xyldara` in the xyldara session; the top-bar clock, keyboard layout, and
  network proxy are saved under `/home/xyldara/.config/xyldara` (owner
  `xyldara:xyldara`) and the next xyldara sign-in applies the keyboard layout (user
  labwc environment file), the proxy (session environment), and the 12-hour
  clock; system-wide controls (computer name, time zone, language, console
  keymap) answer "System-wide changes need the root account." for `xyldara`,
  and the audio and display controls work in xyldara's own session. Limits: the
  accounts and `/home/xyldara` live in RAM only; there is no user management UI,
  no password change, NetworkManager changes still expect root, and the
  hardware-kit test command was tested as `root` only.
- **Hardware detection:** `xyldara-hwd.service` writes `/run/xyldara/hardware.json`
  at boot. `xyldara-hwd --summary` prints a short text report and
  `xyldara-hwd --json` prints the full JSON report (system, CPU, memory, GPUs,
  storage, network, audio, firmware/microcode). It only reads system files; it
  never installs or loads drivers. Xyldara Control shows this report in its
  Hardware, Network, and Audio panes.
- **Real-hardware test kit:** the image ships `/usr/local/bin/xyldara-hw-report`.
  Run on tty2 (`Ctrl+Alt+F2`, text login `root` / `xyldara`) or on the serial
  console, `xyldara-hw-report --tone BASE_DIR` collects `xyldara-hwd --summary` and
  `--json`, system and DMI identity, firmware and kernel messages, `lspci`,
  `lsusb`, NetworkManager state, `ip` addresses and routes, a Wi-Fi scan, DNS
  and ping probes, ALSA cards, `wpctl status`, default sink/source volume, a
  2 s 440 Hz test tone (`--tone`), GPU and DRM connector facts, session
  processes, the `xyldara-shell` rendering environment, and journal and DRM
  messages. It writes `report.md`, `hardware.json`, and `logs/` into
  `BASE_DIR/xyldara-hw-report-<timestamp>/`. The checklist is
  [HARDWARE_TEST_KIT.md](HARDWARE_TEST_KIT.md); the evidence template is
  [test-evidence/hardware/README.md](test-evidence/hardware/README.md).
- **Graphics:** the session uses software rendering (wlroots pixman + Qt Quick
  software backend), so it does not depend on a GPU driver. Mesa is installed
  but hardware acceleration is not tested.

## Lenovo B50 notebook (target, not yet verified)

The Lenovo B50 family uses Intel or AMD x86_64 CPUs, Intel/AMD/NVIDIA
graphics, and Intel, Realtek, Broadcom, or Atheros Wi-Fi depending on the
model. The 0.7.0 live image includes firmware and microcode for those
components, plus the audio stack and the hardware report, so a test on the B50
is meaningful. It is **not verified** yet: no B50 boot report exists for the
Linux ISO. The test kit is ready; follow [HARDWARE_TEST_KIT.md](HARDWARE_TEST_KIT.md)
for the run:

1. Boot in UEFI mode with Secure Boot disabled (the ISO is unsigned).
2. Sign in on the tty1 login screen as `root` with password `xyldara` (shown
   on the login screen's live-image hint; the picker also offers `xyldara` with
   password `xyldarauser`). The desktop runs with software rendering, so a GPU
   that is not accelerated still draws the shell. Run the desktop checks:
   login and lock screen, session picker, desktop, Settings panes, Files,
   wired DHCP, Wi-Fi scan and join, and sound.
3. Plug in a FAT32 or ext4 USB stick and press `Ctrl+Alt+F2` for the text
   console on tty2 (login `root` / `xyldara`). Mount the stick at `/mnt/usb`
   and run `xyldara-hw-report --tone /mnt/usb`. The bundle
   (`report.md`, `hardware.json`, `logs/`) is written to the stick. Without a
   serial adapter this console is the way to collect the facts; ttyS0 is a
   root shell throughout if an adapter is attached.
4. Copy the bundle into `docs/test-evidence/hardware/<YYYY-MM-DD>-lenovo-b50/`,
   fill in the Tester notes, and update this section with only what you
   observed. Remove private data (Wi-Fi passwords, MAC addresses, DMI
   identifiers) before you commit.

## Target hardware classes (not yet verified with the Linux ISO)

- Desktop PCs and laptops with UEFI (BIOS/legacy boot is not supported).
- Intel and AMD x86_64 processors with microcode.
- Intel, AMD, and (where supported) NVIDIA graphics.
- Wi-Fi, Bluetooth, USB peripherals, audio devices, multiple displays.

These rely on Linux kernel drivers. The live image has no Bluetooth service
(Xyldara Installer 0.1 is a preview and is tested in QEMU only; see
[INSTALLER.md](INSTALLER.md)). Xyldara Control has display controls for the output mode,
scale, and top-bar clock format, NetworkManager controls in the Network
pane, output/input/per-stream controls in the Audio pane, and the computer
name field, time zone and language chips, keyboard layout chips, and the
network proxy field in the System pane. None of these have been exercised
on physical hardware yet.

## Previous kernel compatibility note

The old custom-kernel 0.3.0 preview had one user report that it booted on a
Lenovo B50 notebook (kept on the `main` branch documentation). That report
does not apply to the Linux-based ISO and is not carried over as a Linux
verification.

## Planned compatibility work

- Run the Lenovo B50 test kit ([HARDWARE_TEST_KIT.md](HARDWARE_TEST_KIT.md))
  and file the first physical-machine report in `docs/test-evidence/hardware/`.
- Wi-Fi scan/join verification on real wireless hardware and audio controls
  on real sound hardware; display mode/scale controls on real monitors.
- Compatibility database built from `xyldara-hwd` reports (0.8.0+).
- Driver recommendations in Xyldara Setup with explicit user approval only.
- Physical-machine test reports with serial logs and photos before any
  hardware row is marked verified.
