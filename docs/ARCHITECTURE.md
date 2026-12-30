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
| Wi-Fi / network stack | `NetworkManager` 1.58 + `wpa_supplicant` + `systemd-resolved` (`dns=systemd-resolved`) | `NetworkManager` and `systemd-resolved` enabled; `iwd`, `systemd-networkd` (masked against the Arch preset), and `dhcpcd` removed. Wired DHCP, Wi-Fi radio control, and Wi-Fi scan/join verified in QEMU (scan and join against a simulated AP from `yee-wifi-sim`: `mac80211_hwsim` + `hostapd` + `dnsmasq`); real Wi-Fi hardware untested |
| Audio | PipeWire 1.6 + WirePlumber 0.5 (`pipewire`, `pipewire-pulse`, `pipewire-alsa`, `wireplumber`) | Started by `yee-session`, which waits for the PipeWire socket before starting WirePlumber; XF86 volume/mute keys call `wpctl`; the YeeYee Settings Audio pane lists the output sinks (`pw-dump`, with `wpctl status` as fallback) and changes the default output (WirePlumber `wpctl set-default`), volume (5% steps), and mute (`wpctl`); `--audio-json` includes `outputs`, and `--audio-action` accepts `set-default <id>` |
| Login manager / lock screen | YeeYee own: `yee-login` + `yee-lockscreen` | `yee-login` (tty1) runs labwc with `/etc/yee-login/labwc/rc.xml` and `yee-lockscreen --login`; PAM service `yee-login` (`pam_unix`). Lock screen uses `ext-session-lock-v1` (Super+L / Power panel Lock). Qt offscreen + wl_shm drawing, xkbcommon keyboard, wl_pointer focus for the password field |
| Settings | `yee-settings` | Panes over live data (System, Hardware, Network, Audio, Display); Network pane has NetworkManager controls (Disconnect/Connect of managed Ethernet/Wi-Fi devices, Wi-Fi radio, Scan, network list, join form; result message in a fixed bar above the scrolling list, join form, scrolled into view when a network is selected); the Audio pane has WirePlumber controls (output-device list with a green Default badge where a click makes that sink the default output, Volume down, Volume up, Mute/Unmute, level meter, live percentage). System, Hardware, and Display have no controls; clicks on the sidebar rows switch panes, and Refresh re-reads hardware, runtime, NetworkManager, and WirePlumber data |

## 0.7.0 desktop session

- Sources: `linux/shell/` (`src/main.cpp`, `qml/main.qml`, `qml/YeeButton.qml`,
  `qml/YeeChip.qml`), `linux/settings/`, `linux/files/`, `linux/hwd/`, and
  `linux/login/` (`yee-lockscreen`). `build-iso.sh` compiles each component
  with CMake in the Arch build environment and installs
  `/usr/local/bin/yee-shell|yee-settings|yee-files|yee-hwd|yee-lockscreen`
  plus QML files under `/usr/share/yeeyee/{shell,settings,files}/` and the
  `yee-login` shell script.
- Login manager: `/root/.bash_profile` runs `/usr/local/bin/yee-login` on
  `/dev/tty1`. `yee-login` creates a result file path in `XDG_RUNTIME_DIR`,
  then loops: it starts `labwc -C /etc/yee-login/labwc -S "yee-lockscreen
  --login --result <path>"` (private config dir with no autostart; labwc
  exits when its primary client exits), reads `ok` from the result file, and
  runs `yee-session`. When the session ends it returns to the login screen;
  after three fast failures it falls back to a console. The live image sets
  `root:yeeyee` during the build (`chpasswd` in `build-iso.sh` phase 2) and
  the login screen shows that hint; the lock screen does not.
- Lock screen and login screen (`yee-lockscreen`): one Wayland client for
  `ext-session-lock-v1` (generated with `wayland-scanner`). It runs under
  `QT_QPA_PLATFORM=offscreen`, binds `wl_compositor`, `wl_shm`, `wl_seat`
  (keyboard via xkbcommon), and each `wl_output`, then creates an
  `ext_session_lock_surface_v1` per output and paints the UI with QPainter
  into wl_shm buffers (double-buffered, redrawn on key events and timers).
  Authentication is synchronous `pam_authenticate` with `pam_start("yee-login",
  user, ...)`; `/etc/pam.d/yee-login` uses `pam_unix` only. On success in
  login mode it writes `ok` to the result file; in lock mode it calls
  `unlock_and_destroy` and exits. labwc's default keybinds have
  `allowWhenLocked=false`, so global shortcuts do not act while locked.
  Pointer input: the client binds `wl_pointer` and records the password field
  rectangle per output during each render. The field starts focused (red
  border); a left click inside it focuses it and resets the caret, a click
  outside unfocuses it (grey border, caret hidden). Typing, Backspace, and
  Enter are accepted only while the field is focused; Esc always clears the
  field. A failed sign-in sets the error text and tints the field.
- Session start: after sign-in, `yee-login` runs `/usr/local/bin/yee-session`.
  The script sets the Wayland/Qt environment, starts `pipewire`, waits up to
  5 s for the `$XDG_RUNTIME_DIR/pipewire-0` socket, starts `wireplumber` (the
  Arch user units skip root, so it runs the daemons directly), and runs
  `labwc`, whose autostart starts `yee-shell`. The serial
  console (`ttyS0`) remains a plain root shell.
- labwc configuration: `/etc/xdg/labwc/rc.xml` enables the labwc default
  keybinds and mouse bindings (`<keyboard><default/></keyboard>`,
  `<mouse><default/></mouse>`) and adds the YeeYee shortcuts: F10 and
  Super+Space run `pkill -USR1 -x yee-shell` (toggle Start), Super+Return
  opens `yee-settings`, Super+E opens `yee-files`, Super+L runs
  `yee-lockscreen` (lock the session), Ctrl+Super+Left/Right switch virtual
  desktops, and XF86AudioLowerVolume/RaiseVolume/Mute call `wpctl`.
  `/etc/xdg/labwc/autostart` runs `yee-shell`. Window placement is centered.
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
  `networkJson()` builds a snapshot with `nmcli` terse queries (`general`
  state/connectivity, version, `radio wifi`, `device status`, per-device
  `IP4.ADDRESS` and `GENERAL.HWADDR`, and a deduplicated Wi-Fi list) and
  returns JSON to QML. `networkAction(action, arg1, arg2)` runs one `nmcli`
  command asynchronously (scan, join, connect, disconnect, wifi-on, wifi-off)
  and emits `networkFinished(ok, message)`. The same argument builder is used
  by `yee-settings --network-json` and `--network-action ...` for scripts.
  `audioJson()` lists the output sinks (`pw-dump` JSON, with `wpctl status`
  as fallback) and reads the default output sink and volume;
  `audioAction(action, arg)` runs Volume down, Volume up, Mute/Unmute, and
  Set default (`wpctl set-default <id>`) through `wpctl`; the same argument
  builder serves `--audio-json` and `--audio-action`. In QML a
  full-window `keyCatcher` item gets active focus to handle
  Up/Down/Left/Right pane switching and F5 refresh; the content item calls
  the same `handleKey()` for keys a focused child (the Wi-Fi password field)
  leaves unhandled, and a pane switch or a closing join form returns focus
  to `keyCatcher`.
- YeeYee Files: `list()`, `preview()`, `places()`, `copyInto()`, `moveInto()`,
  `renameEntry()`, and `removeEntry()` return JSON strings to QML. `copyInto()`
  and `moveInto()` work on files and folders (`copyTree()` copies folders
  recursively and copies symlinks as links; a move falls back to copy and
  delete when `QFile::rename` fails across file systems), `renameEntry()`
  renames inside the same folder, and `removeEntry()` deletes a file or a
  folder with its contents. The backend refuses `/`, a folder copied or moved
  into itself, an existing target name, an empty name, `.`/`..`, names with
  `/`, and names longer than 255 bytes. In QML a toolbar holds Copy…, Move…,
  Rename…, and Delete plus a green/red status line. A single click selects a
  file or folder (a folder opens with a double-click or Enter, Up/Down move
  the selection, F2 opens Rename, the Delete key opens the delete
  confirmation), and a modal dialog collects the new name or destination
  folder path (the default destination is the folder one level up) with Enter
  to confirm and Esc to cancel; after an operation the folder reloads and
  selects the result in the same folder. `yee-files --list PATH` runs the
  same backend under `QCoreApplication` and prints the listing without a
  display.
- Hardware report: `yee-hwd` reads `/etc/os-release`, `uname`, DMI files,
  `/proc/cpuinfo`, `/proc/meminfo`, `/sys/class/drm`, `/sys/block`,
  `/sys/class/net`, `/sys/bus/pci`, `/proc/asound/cards`, and firmware
  directories, and prints JSON (schema 1). `yee-hwd.service` runs it once at
  boot into `/run/yeeyee/hardware.json`.
- Ready markers: `yee-session` prints `YEEYEEOS_SESSION_START version=0.7.0
  compositor=labwc shell=yee-shell` to `/dev/console` and the kernel log;
  `yee-shell` prints `YEEYEEOS_SHELL_READY version=0.7.0 compositor=labwc
  shell=yee-shell qml=loaded platform=wayland windows=3` to stderr and the
  kernel log. `yee-lockscreen` prints `YEEYEEOS_LOGIN_READY version=0.7.0
  mode=login compositor=labwc user=root` / `YEEYEEOS_LOGIN_FAILED` /
  `YEEYEEOS_LOGIN_SUCCESS` in login mode and `YEEYEEOS_LOCK_ACTIVE
  version=0.7.0 mode=lock compositor=labwc user=root` / `YEEYEEOS_LOCK_FAILED`
  / `YEEYEEOS_LOCK_UNLOCKED` in lock mode (stderr and kernel log; failures
  add `YEEYEEOS_LOGIN_ERROR`/`YEEYEEOS_LOCK_ERROR ... reason=`).

## Planned layers (later releases)

| Layer | Choice | State |
| --- | --- | --- |
| Settings change controls | Display controls in `yee-settings` | Not started (Network and Audio controls, including the audio output-device picker, exist; System, Hardware, and Display panes are read-only) |
| Multi-user login | PAM accounts beyond `root`, session picker | Not started (login screen signs in as `root` with PAM) |
| File operations beyond single items | Multi-select, drag and drop, overwrite prompt, undo/trash in `yee-files` | Not started (single-item copy, move, rename, and delete are done in 0.7.0; changes stay in RAM) |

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
6. On tty1, `/root/.bash_profile` runs `yee-login`, which starts labwc with
   `/etc/yee-login/labwc/rc.xml` and `yee-lockscreen --login`. The login
   screen waits for the password (`root` / `yeeyee`) and checks it with PAM.
7. After sign-in, `yee-session` starts `pipewire`, waits for its socket, then
   starts `wireplumber` and `labwc`; labwc's autostart starts `yee-shell`,
   which loads the QML shell over layer-shell and writes the
   `YEEYEEOS_SHELL_READY ...` marker. ttyS0 stays a root shell.
8. `NetworkManager` (with `wpa_supplicant`) and `systemd-resolved` run in the
   background. `systemd-networkd` is masked so the Arch preset cannot enable
   it; `iwd` and `dhcpcd` are not installed.
