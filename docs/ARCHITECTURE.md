# XYLDARA OS architecture

XYLDARA OS is a Linux-based desktop operating system developed by
YeeYeeDevelopment. Linux provides the kernel and drivers; YeeYeeDevelopment
builds the experience, services, runtime, and ecosystem.

## Foundation (0.5.0)

| Layer | Choice | State |
| --- | --- | --- |
| Base distribution | Arch Linux (rolling) | Live rootfs built from official Arch packages |
| Kernel | Linux (x86_64) | In the live ISO; boots under UEFI/OVMF |
| Init | systemd | PID 1 in the live ISO; release marker service and serial/getty autologin |
| Boot | UEFI, systemd-boot; XYLDARA OS console boot splash | El Torito UEFI boot with an attached FAT EFI system partition image; systemd-boot entry `XYLDARA OS 0.7.0 Developer Preview`; enabled oneshot `xyldara-splash.service` draws the X emblem, wordmark, and tagline on the console |
| Live root | squashfs (zstd), archiso initramfs hooks | Built by `linux/scripts/build-iso.sh` |
| Userland | Arch base + networking/disk tools + firmware/microcode | In the live ISO; tty1 desktop session, ttyS0 console shell |

## Desktop stack (0.7.0)

| Layer | Choice | State |
| --- | --- | --- |
| Display protocol | Wayland | Active on tty1 |
| Compositor / window management | `labwc` 0.20.3 (wlroots stacking compositor) | Runs on tty1 with SSD titlebars, default labwc key/mouse bindings, 4 virtual desktops; Xyldara theme in `/usr/share/themes/Xyldara/openbox-3/`. Drag-to-edge snapping (left/right half of the usable area), corner snapping (a quarter), top-edge maximize, and corner resizing (width and height together) are exercised by the boot test with the mouse |
| Desktop technology | Qt 6 and QML | `xyldara-shell` (Qt Quick software rendering, Qt LayerShellQt) draws the desktop, top bar, and dock as layer-shell surfaces |
| Applications | Qt 6 / QML | `xyldara-control`, `xyldara-files`, `xyldara-hwd` (Qt 6 Core), `xyldara-store` (Xyldara Store 0.1 preview), `xyldara-browser` (Xyldara Browser 0.1 preview, Qt WebEngine), `xyldara-defender` (Xyldara Defender 0.1 preview), `xyldara-xyr` (Xyldara Runtime 0.1 preview), and the Qt Quick sample `xyldara-xyr-sample` installed in `/usr/local/bin` (see `docs/XYR.md`, `docs/STORE.md`, `docs/BROWSER.md`, and `docs/DEFENDER.md`) |
| Graphics | virtio-gpu/DRM with wlroots pixman renderer and Mesa included; hardware GL/Vulkan not exercised | Software rendering only in tests |
| CPU microcode / firmware | `intel-ucode`, `amd-ucode`, `linux-firmware` default set without `linux-firmware-amd` (1.5 GiB non-GPU AMD) | Installed in the live root (402 MiB of firmware) |
| Hardware detection | `xyldara-hwd` + enabled oneshot `xyldara-hwd.service`; `/usr/local/bin/xyldara-hw-report` | Writes `/run/xyldara/hardware.json` at boot; `--json` and `--summary` for tools and consoles. `xyldara-hw-report` writes a hardware test bundle (`report.md`, `hardware.json`, `logs/`) for physical-machine runs; `getty@tty2.service` gives a text console next to the tty1 desktop |
| Wi-Fi / network stack | `NetworkManager` 1.58 + `wpa_supplicant` + `systemd-resolved` (`dns=systemd-resolved`) | `NetworkManager` and `systemd-resolved` enabled; `iwd`, `systemd-networkd` (masked against the Arch preset), and `dhcpcd` removed. Wired DHCP, Wi-Fi radio control, and Wi-Fi scan/join verified in QEMU (scan and join against a simulated AP from `xyldara-wifi-sim`: `mac80211_hwsim` + `hostapd` + `dnsmasq`); real Wi-Fi hardware untested |
| Audio | PipeWire 1.6 + WirePlumber 0.5 (`pipewire`, `pipewire-pulse`, `pipewire-alsa`, `wireplumber`) | Started by `xyldara-session`, which waits for the PipeWire socket before starting WirePlumber; XF86 volume/mute keys call `wpctl`; the Xyldara Control Audio pane lists the output sinks, the default input source, and the playback streams (`pw-dump`, with `wpctl status` as fallback) and changes the default output (WirePlumber `wpctl set-default`), volume (5% steps), and mute (`wpctl`) for the output, the input, and each stream, with a 1.5 s hot-plug watch; `--audio-json` includes `outputs`, `input`, and `streams`, and `--audio-action` accepts `set-default <id>`, `input-volume-up`, `input-volume-down`, `toggle-input-mute`, `stream-volume-up <id>`, `stream-volume-down <id>`, `toggle-stream-mute <id>` |
| Login manager / lock screen | Xyldara own: `xyldara-login` + `xyldara-lockscreen` | `xyldara-login` (tty1) runs labwc with `/etc/xyldara-login/labwc/rc.xml` and `xyldara-lockscreen --login`; PAM service `xyldara-login` (`pam_unix`) checks the account selected in the login screen's session picker (`root` and normal users from `/etc/passwd`; the live image has `root` and `xyldara`). `xyldara-login` starts `xyldara-session` as that account: `root` in the tty1 logind session, other accounts through `runuser -l` with their own `/run/user/<uid>` and the `seatd` seat backend (`seatd.service` enabled, group `seat`). Lock screen uses `ext-session-lock-v1` (Super+L / Power panel Lock) and stays bound to the user that runs it. Qt offscreen + wl_shm drawing, xkbcommon keyboard, wl_pointer focus for the password field and the user chips |
| Settings | `xyldara-control` | Panes over live data (System, Hardware, Network, Audio, Display); Network pane has NetworkManager controls (Disconnect/Connect of managed Ethernet/Wi-Fi devices, Wi-Fi radio, Scan, network list, join form; result message in a fixed bar above the scrolling list, join form, scrolled into view when a network is selected); the Audio pane has WirePlumber controls (output-device list with a green Default badge where a click makes that sink the default output, Volume down, Volume up, Mute/Unmute, level meter, live percentage, input volume and mute, per-stream Vol -/Vol +/Mute, hot-plug watch); the System pane has a COMPUTER NAME field with Apply (`hostnamectl set-hostname`, live session only) and a REGIONAL card with TIME ZONE chips (UTC, Europe/Berlin, America/New_York, America/Chicago, Asia/Tokyo) and LANGUAGE chips (C.UTF-8, English (US), Deutsch) that call `timedatectl set-timezone` and `localectl set-locale LANG=<locale>` (with fallbacks that write `/etc/localtime` and `/etc/locale.conf`), a KEYBOARD card with English (US) and Deutsch chips (`localectl set-keymap <layout>`, fallback writes `/etc/vconsole.conf`, plus `XKB_DEFAULT_LAYOUT=<layout>` in `/etc/xdg/labwc/environment` for new labwc sessions), and a NETWORK PROXY card with a proxy field and Apply/Clear buttons (`/etc/xyldara/proxy.conf` holds `http_proxy=`/`https_proxy=` and `/etc/profile.d/xyldara-proxy.sh` exports them for new login shells; only `http://` and `https://` URLs are accepted, with an optional port 1-65535, and a typed value without a scheme gets `http://`; Clear removes both files); `--system-json` reports `timezone`, `locale`, `zones`, `locales`, `keyboard`, `keyboards`, `proxy`, and `--system-action` accepts `set-hostname`, `set-timezone`, `set-locale`, `set-keymap`, `set-proxy`, and `clear-proxy`); the Display pane has a SCREEN card (active labwc output, its modes, and the scale from `wlr-randr`; a click runs `wlr-randr --mode` or `--scale` for the live session only) and TOP BAR CLOCK buttons that write `/etc/xyldara/display.conf` (24-hour clock, seconds; `--display-json`/`--display-action` covers `set-clock24`, `set-seconds`, `set-mode`, and `set-scale`) and the shell clock reads that file every second (a normal user's settings are saved under `~/.config/xyldara` and override `/etc` for that user; see below); Hardware and the other Display facts are read-only. Clicks on the sidebar rows switch panes, and Refresh re-reads hardware, runtime, NetworkManager, and WirePlumber data |

## 0.7.0 desktop session

- Sources: `linux/shell/` (`src/main.cpp`, `qml/main.qml`, `qml/XyldaraButton.qml`,
  `qml/XyldaraChip.qml`), `linux/settings/`, `linux/files/`, `linux/store/`,
  `linux/browser/`, `linux/defender/`,
  `linux/hwd/`, and `linux/login/` (`xyldara-lockscreen`). `build-iso.sh`
  compiles each component with CMake in the Arch build environment and
  installs
  `/usr/local/bin/xyldara-shell|xyldara-control|xyldara-files|xyldara-store|xyldara-browser|xyldara-defender|xyldara-hwd|xyldara-lockscreen`
  (plus `xyldara-xyr` and `xyldara-xyr-sample`) and QML files under
  `/usr/share/xyldara/{shell,settings,files,store,browser,defender}/`
  (including the shared `XyldaraEmblem.qml` brand component) and the
  `xyldara-login` shell script. Original SVG brand assets are installed in
  `/usr/share/xyldara/branding/` and as `/usr/share/icons/hicolor/scalable/apps/xyldara-app-icon.svg`.
- Login manager: `/root/.bash_profile` runs `/usr/local/bin/xyldara-login` on
  `/dev/tty1`. `xyldara-login` creates a result file path in `XDG_RUNTIME_DIR`,
  then loops: it starts `labwc -C /etc/xyldara-login/labwc -S "xyldara-lockscreen
  --login --result <path>"` (private config dir with no autostart; labwc
  exits when its primary client exits), reads `ok` and `user=<name>` from the
  result file, and starts `xyldara-session` as that account. `root` runs directly
  in the tty1 logind session (runtime dir `/run/user/0`). A normal account
  runs through `runuser -l <user>` with its own runtime directory
  `/run/user/<uid>` (created by `xyldara-login` with owner `<user>`, mode 0700,
  removed after the session), `LIBSEAT_BACKEND=seatd`, and its login
  environment (`HOME=/home/<user>`, `USER`, `LOGNAME`); `seatd.service`
  (enabled at boot, socket `/run/seatd.sock` root:seat 0660) opens the DRM and
  input devices for it because the tty1 logind session belongs to `root`.
  `xyldara-login` logs `XYLDARA_SESSION_USER user=<name> uid=<uid>` and
  `XYLDARA_SESSION_END user=<name>`. When the session ends it returns to the
  login screen; after three fast failures it falls back to a console. The
  live image creates two accounts during the build (`build-iso.sh` phase 2):
  `root` with password `xyldara`, and `xyldara` (uid 1000, `/home/xyldara`, bash,
  groups `seat,audio,video,input,render`) with password `xyldarauser`. The login
  screen lists both in the session picker and shows the passwords as a
  developer-preview hint; the lock screen does not.
- Lock screen and login screen (`xyldara-lockscreen`): one Wayland client for
  `ext-session-lock-v1` (generated with `wayland-scanner`). It runs under
  `QT_QPA_PLATFORM=offscreen`, binds `wl_compositor`, `wl_shm`, `wl_seat`
  (keyboard via xkbcommon), and each `wl_output`, then creates an
  `ext_session_lock_surface_v1` per output and paints the UI with QPainter
  into wl_shm buffers (double-buffered, redrawn on key events and timers).
  Authentication is synchronous `pam_authenticate` with `pam_start("xyldara-login",
  user, ...)` for the selected account; `/etc/pam.d/xyldara-login` uses
  `pam_unix` only (a non-root session's lock screen uses `unix_chkpwd`, which
  is setuid root in the image). On success in login mode it writes `ok` and
  `user=<name>` to the result file; in lock mode it calls
  `unlock_and_destroy` and exits. labwc's default keybinds have
  `allowWhenLocked=false`, so global shortcuts do not act while locked.
  Session picker (login mode only): the accounts come from `/etc/passwd`:
  `root` and every user with uid 1000..59999 and a login shell, root first.
  Each account is a rounded chip below the avatar (selected chip red with
  white text, others raised grey; the avatar shows the initial of the
  selected account). A left click on a chip selects that account and focuses
  the password field; Left/Right switch the account even while the field is
  unfocused; selecting another account clears the typed password and error.
  The lock screen shows the plain user name instead (no picker).
  Pointer input: the client binds `wl_pointer` and records the password field
  and user chip rectangles per output during each render. The field starts
  focused (red border); a left click inside it focuses it and resets the
  caret, a click outside unfocuses it (grey border, caret hidden). Typing,
  Backspace, and Enter are accepted only while the field is focused; Esc
  always clears the field. A failed sign-in sets the error text and tints
  the field.
- Session start: after sign-in, `xyldara-login` runs `/usr/local/bin/xyldara-session`
  as the selected account (root directly, other accounts through
  `runuser -l`). The script sets the Wayland/Qt environment, starts a private
  session `dbus-daemon` in `$XDG_RUNTIME_DIR/bus` when no bus exists (normal
  accounts have no logind-started user bus), exports `DBUS_SESSION_BUS_ADDRESS`,
  starts `pipewire`, waits up to 5 s for the `$XDG_RUNTIME_DIR/pipewire-0`
  socket,   starts `wireplumber` (the Arch user units skip root, so it runs the
  daemons directly), applies the account's per-user settings when present
  (`~/.config/xyldara/proxy.conf` exports `http_proxy`, `https_proxy`,
  `HTTP_PROXY`, `HTTPS_PROXY`, and `no_proxy` to the session;
  `~/.config/xyldara/keyboard.conf` is merged into
  `~/.config/labwc/environment` as `XKB_DEFAULT_LAYOUT=<layout>` for labwc,
  keeping the lines of `/etc/xdg/labwc/environment`), and runs `labwc`, whose
  autostart starts `xyldara-shell`.
  When `labwc` exits, `xyldara-session` stops WirePlumber, PipeWire, and the
  session bus it started so the next account starts clean. The serial
  console (`ttyS0`) remains a plain root shell.
- labwc configuration: `/etc/xdg/labwc/rc.xml` enables the labwc default
  keybinds and mouse bindings (`<keyboard><default/></keyboard>`,
  `<mouse><default/></mouse>`) and adds the Xyldara shortcuts: F10 and
  Super+Space run `pkill -USR1 -x xyldara-shell` (toggle Start), Super+Return
  opens `xyldara-control`, Super+E opens `xyldara-files`, Super+L runs
  `xyldara-lockscreen` (lock the session), Ctrl+Super+Left/Right switch virtual
  desktops, and XF86AudioLowerVolume/RaiseVolume/Mute call `wpctl`.
  `/etc/xdg/labwc/autostart` runs `xyldara-shell`. Window placement is centered.
- Rendering: `WLR_RENDERER=pixman` (wlroots software renderer) and
  `QT_QUICK_BACKEND=software` (Qt Quick software backend). No GPU driver or
  OpenGL is required for the shell or the apps to draw. Mesa is in the image
  for later hardware-accelerated work.
- Shell surfaces: `xyldara-shell` loads one QML document whose root is the
  desktop `Window` (background layer, anchored to all edges, exclusive zone
  -1). The document also owns the shell state `QtObject` (`shellState`) and two
  child windows: the top bar (top layer, 52 px exclusive zone) and the dock
  (top layer, bottom-anchored, 680 px wide, 102 px closed / 440 px open,
  exclusive zone 102). C++ reads `layerWindows` and applies the LayerShellQt
  role to each window before `show()`.
  The top bar re-reads the display settings every second: the per-user
  `~/.config/xyldara/display.conf` first, then `/etc/xyldara/display.conf`
  (24-hour or 12-hour time, optional seconds); the Start launcher's search
  box filters the rows as you type.
- Start launcher and focus: closed, the dock is `KeyboardInteractivityNone`
  so application windows keep keyboard focus. While a panel is open, the dock
  switches to `KeyboardInteractivityExclusive` and calls `requestActivate()`,
  so QML receives Esc, Up/Down, Enter, F10, and typed search text. Closing the panel returns the
  dock to `None`, and labwc focuses the topmost window again.
- Signals: labwc keybinds run `pkill -USR1 -x xyldara-shell`. A `sigaction`
  handler writes one byte to a `SOCK_DGRAM` socketpair; a `QSocketNotifier`
  reads it and calls `toggleStart()` on `shellState`. The datagram socket
  keeps the handler safe in signal context and the read never blocks.
- Applications: the Start launcher's Enter action calls `QProcess::startDetached`
  for `/usr/local/bin/xyldara-control` or `/usr/local/bin/xyldara-files`. Both are
  normal xdg-shell (Wayland) windows managed by labwc.
- Xyldara Control: `hardwareJson()` runs `xyldara-hwd --json` (falling back to
  `/run/xyldara/hardware.json`); `runtimeJson()` reports PipeWire process state,
  the Qt screen geometry, Qt platform name, and `QT_QUICK_BACKEND`.
  `networkJson()` builds a snapshot with `nmcli` terse queries (`general`
  state/connectivity, version, `radio wifi`, `device status`, per-device
  `IP4.ADDRESS` and `GENERAL.HWADDR`, and a deduplicated Wi-Fi list) and
  returns JSON to QML. `networkAction(action, arg1, arg2)` runs one `nmcli`
  command asynchronously (scan, join, connect, disconnect, wifi-on, wifi-off)
  and emits `networkFinished(ok, message)`. The same argument builder is used
  by `xyldara-control --network-json` and `--network-action ...` for scripts.
  `audioJson()` lists the output sinks, the default input source, and the
  playback streams (`pw-dump` JSON, with `wpctl status` as fallback) and reads
  the default sink/source, volumes, and mute flags. `audioAction(action, arg)`
  runs Volume down/up, Mute/Unmute, and Set default (`wpctl set-default
  <id>`) for the output, input volume/mute, and per-stream volume/mute
  through `wpctl`; the same argument builder serves `--audio-json` and
  `--audio-action`. A 1.5 s QTimer calls `refreshAudio(true)` (silent refresh)
  and updates the audio snapshot only when the output, input, or stream IDs
  change, so a hot-plug adds or removes rows without a click while a volume
  change still needs Refresh or F5.   `systemJson()` reports the hostname, time zone (from the `/etc/localtime`
  symlink, then `/etc/timezone`, then `timedatectl`), locale (the `LANG=`
  line of `/etc/locale.conf`, default `C.UTF-8`), and the zone/locale lists;
  `systemAction("set-hostname", name)` runs `hostnamectl set-hostname`, and
  `systemAction("set-timezone"|"set-locale", value)` validates the id against
  the list and runs `timedatectl set-timezone` or `localectl set-locale`
  (falling back to the `/etc/localtime` symlink plus `/etc/timezone`, or a
  rewrite of the `LANG=` line in `/etc/locale.conf`). The image installs
  `tzdata`, generates `en_US.UTF-8` and `de_DE.UTF-8` with `locale-gen`, and
  sets `LANG=C.UTF-8`; the REGIONAL card sits below the COMPUTER NAME card
  and shows a green result line or a red error line. `systemJson()` also
  reports `keyboard` (the `KEYMAP=` line of `/etc/vconsole.conf`, default
  `us`), the keyboard list, and `proxy` (the `http_proxy=` line of
  `/etc/xyldara/proxy.conf`, empty when unset); `systemAction("set-keymap",
  id)` runs `localectl set-keymap` (fallback: rewrite `/etc/vconsole.conf`)
  and writes `XKB_DEFAULT_LAYOUT=<id>` into `/etc/xdg/labwc/environment`
  (read by labwc at start, so the desktop layout applies to new sessions);
  `set-proxy` validates `http(s)://host[:port]` (a value without a scheme
  gets `http://`, port 1-65535), writes `/etc/xyldara/proxy.conf`
  (`http_proxy=`, `https_proxy=`) and `/etc/profile.d/xyldara-proxy.sh`
  (exports `http_proxy`, `https_proxy`, `HTTP_PROXY`, `HTTPS_PROXY`, and
  `no_proxy=localhost,127.0.0.1,::1`), and `clear-proxy` removes both
  files; the KEYBOARD and NETWORK PROXY cards sit below the REGIONAL card
  and each shows its own green result or red error line;
  `displayJson()` reads `$XYLDARA_DISPLAY_CONF` or `/etc/xyldara/display.conf`
  (`clock24=1|0`, `clock_seconds=1|0`, defaults 24-hour without seconds) and
  `displayAction("set-clock24"|"set-seconds", "0"|"1")` writes it;
  `--system-json`, `--system-action`, `--display-json`, and
  `--display-action` expose the same code to scripts. Per-user settings:
  when `xyldara-control` runs as a normal user (`geteuid() != 0`),
  `systemJson()`/`displayJson()` report `"perUser": true` and the personal
  settings are saved under `$XDG_CONFIG_HOME/xyldara` (default
  `~/.config/xyldara`) instead of `/etc`: the top-bar clock goes to
  `display.conf` (the shell reads it before `/etc/xyldara/display.conf`), the
  keyboard layout to `keyboard.conf` (the session script passes it to labwc
  on the next sign-in), and the network proxy to `proxy.conf` (no
  `/etc/profile.d/xyldara-proxy.sh`; `xyldara-session` exports it to new sessions of
  that user). `readKeyboard()`, `readProxy()`, and `readDisplayConf()` return
  the user file when present and fall back to the `/etc` default. The
  system-wide actions `set-hostname`, `set-timezone`, and `set-locale` return
  "System-wide changes need the root account." for a normal user and leave
  the system untouched; `root` keeps writing the `/etc` files above. Audio
  and display mode/scale actions run against the caller's own session
  (`XDG_RUNTIME_DIR`, `WAYLAND_DISPLAY`), so they also work for `xyldara` in the
  xyldara session. In QML a full-window
  `keyCatcher` item gets active focus to handle Up/Down/Left/Right pane
  switching and F5 refresh; the content item calls the same `handleKey()` for
  keys a focused child (the Wi-Fi password field or the computer name field)
  leaves unhandled, and a pane switch or a closing join form returns focus to
  `keyCatcher`. The Audio pane is a Flickable; scroll 0 shows the output
  card, the input card, the APPLICATIONS list, and the fact rows.
- Xyldara Files: `list()`, `preview()`, `places()`, `copyInto()`, `moveInto()`,
  `renameEntry()`, `removeEntry()`, `copyPaths()`, `movePaths()`,
  `trashPaths()`, `removePaths()`, `makeFolder()`, `search()`, `canUndo()`, and
  `undoLast()` return JSON strings to QML. `copyPaths()` and `movePaths()` work on files and folders
  (`copyTree()` copies folders recursively and copies symlinks as links; a
  move falls back to copy and delete when `QFile::rename` fails across file
  systems) and take an `overwrite` flag; without it an existing target name
  returns the conflict `{"error":"A file named X already exists in that
  folder.","exists":true,...}` so the QML Replace prompt can ask, and with it
  the old target is moved to the Trash first. `trashEntry()` moves an item to
  `$HOME/.local/share/Trash/files/<name>` and writes
  `info/<name>.trashinfo` (`[Trash Info]`, `Path=`, `DeletionDate=`).
  `removePaths()` (Delete) moves each item into the session holding area
  `$HOME/.local/share/xyldara-files/undo/` (unique names) and pushes a `delete`
  step, so Undo moves it back; the undo stack keeps at most 50 records and
  drops the held copies of delete records that leave the stack, and the GUI
  backend removes the holding area when the app exits (`--list` CLI
  instances never touch it). `makeFolder(dir, name)` creates a folder inside
  `dir` and pushes a `mkdir` undo step (Undo removes the new folder while it
  is empty); `search(dir, query)` walks below `dir` for names that contain
  `query` (skipping symlinked folders, `/proc`, `/sys`, `/dev`, the Trash,
  and the session undo area; at most 200 results and 4000 folders) and
  returns each match with its containing folder. `canUndo()`/`undoLast()` keep
  a stack of copy, move, rename, trash, delete, new-folder (`mkdir`), and
  replace operations. The backend
  refuses `/`, a folder copied or moved into itself, an empty name, `.`/`..`,
  names with `/`, and names longer than 255 bytes. In QML a toolbar holds
  Copy…, Move…, Rename…, Delete, Trash, Undo, and New folder plus a green/red
  status line. A single click selects a file or folder, Ctrl+click toggles items,
  Ctrl+A selects all, dragging on the empty list area draws a rubber band
  that selects every row it touches (Ctrl adds to the selection, a plain
  click on the empty area clears it), a folder opens with a double-click or
  Enter, Up/Down move the selection, F2 opens Rename, Ctrl+Z runs Undo, and
  the Delete key opens the delete confirmation (the dialog notes that Undo
  can restore the item). A modal dialog collects the new name or
  destination folder path (the default destination is the folder one level
  up) with Enter to confirm and Esc to cancel, and the same dialog shows the
  **Replace existing item?** prompt with Cancel and Replace. Dragging a row
  more than 10 px onto a folder row moves the item into that folder; a name
  conflict opens the same **Replace existing item?** prompt, and Replace
  moves the old target to the Trash first. After an operation the folder
  reloads and selects the result in the same folder. The toolbar's **New
  folder** button opens a dialog with a typed name and a **Create** button.
  The header's search box runs `search()` on Enter: the list shows the
  matches with their folder in place of size and date, a click previews a
  result, Enter (or a double-click) opens a folder result or the containing
  folder with the file selected, and Esc clears the search. `xyldara-files
  --list PATH` runs the same backend under `QCoreApplication` and prints
  the listing without a display.
- Hardware report: `xyldara-hwd` reads `/etc/os-release`, `uname`, DMI files,
  `/proc/cpuinfo`, `/proc/meminfo`, `/sys/class/drm`, `/sys/block`,
  `/sys/class/net`, `/sys/bus/pci`, `/proc/asound/cards`, and firmware
  directories, and prints JSON (schema 1). `xyldara-hwd.service` runs it once at
  boot into `/run/xyldara/hardware.json`.
- Hardware test kit: `xyldara-hw-report [--tone] [BASE_DIR]` (shell script,
  `/usr/local/bin/xyldara-hw-report`) runs `xyldara-hwd --summary`/`--json` plus
  `nmcli`, `ip`, `lspci`, `lsusb`, `wpctl`, `pw-play`, DRM sysfs, and journal
  probes, finds the PipeWire socket of the running desktop session from tty2
  or ttyS0, and writes `report.md`, `hardware.json`, and `logs/` into a
  `xyldara-hw-report-<timestamp>/` bundle (docs/HARDWARE_TEST_KIT.md). `--tone`
  plays the bundled `/usr/share/xyldara/sounds/test-tone.wav` (2 s, 440 Hz
  mono, 48 kHz) with `pw-play`. `getty@tty2.service` is enabled in the image;
  tty2 (`Ctrl+Alt+F2`) is a text login and tty1 stays the desktop.
- Ready markers: `xyldara-session` prints `XYLDARA_SESSION_START version=0.7.0
  compositor=labwc shell=xyldara-shell user=<name>` to `/dev/console` and the
  kernel log (root sessions; an unprivileged session cannot write those two
  devices, so its start shows in the process owners, `xyldara-login`'s
  `XYLDARA_SESSION_USER user=<name> uid=<uid>` journal line, and the shell
  marker). `xyldara-shell` prints `XYLDARA_SHELL_READY version=0.7.0
  compositor=labwc shell=xyldara-shell qml=loaded platform=wayland windows=3` to
  stderr and the kernel log (stderr reaches the journal through `logger -t
  xyldara-shell` for both accounts). `xyldara-lockscreen` prints
  `XYLDARA_LOGIN_READY version=0.7.0 mode=login compositor=labwc user=root
  accounts=root,xyldara image=live` (`image=installed` on an installed system,
  where the installer's user is the only account in the picker because root is
  locked; the login screen hint reads "Developer preview live image" or
  "Installed system · sign in with your account") / `XYLDARA_LOGIN_FAILED ... user=<selected>` /
  `XYLDARA_LOGIN_SUCCESS ... user=<selected>` in login mode and
  `XYLDARA_LOCK_ACTIVE version=0.7.0 mode=lock compositor=labwc user=root` /
  `XYLDARA_LOCK_FAILED` / `XYLDARA_LOCK_UNLOCKED` in lock mode (stderr and
  kernel log; failures add `XYLDARA_LOGIN_ERROR`/`XYLDARA_LOCK_ERROR ...
  reason=`). `xyldara-xyr` prints `XYR_VERIFY_OK id=... version=...
  permissions=... signature=...` for `verify`, `XYR_INFO key=value` lines for
  `info`, and `XYR_RUN_READY id=... version=... permissions=... signature=...
  sandbox=bwrap pid=...` before starting a sandboxed package (errors go to
  stderr as `xyldara-xyr: <message>` with exit codes 2 usage, 3 invalid
  package, 4 untrusted, 5 sandbox failed); the sample prints `XYR_SAMPLE_READY
  id=org.xyldara.xyr-sample version=0.1.0 platform=wayland`. `xyldara-store`
  prints `XYR_STORE_REPO`, `XYR_STORE_REFRESH`, `XYR_STORE_CATALOG`,
  `XYR_STORE_PACKAGE`, `XYR_STORE_INFO`, `XYR_STORE_INSTALLED`,
  `XYR_STORE_UPDATED`, `XYR_STORE_UPTODATE`, `XYR_STORE_UPDATE`,
  `XYR_STORE_REMOVED`, and `XYR_STORE_INDEX` markers for the catalog and
  package actions (errors go to stderr as `xyldara-store: <message>` with
  exit codes 2 usage, 3 invalid repository/index or package mismatch, 4
  untrusted signature, 5 operation failed). `xyldara-browser` prints
  `XYLDARA_BROWSER_INFO` lines for `info`, `XYLDARA_BROWSER_READY
  version=0.1.0 engine=QtWebEngine webengine=... chromium=... profile=private`,
  `XYLDARA_BROWSER_LOAD ok=<0|1> url=... title=... blocked=N`,
  `XYLDARA_BROWSER_BLOCKED host=... url=... count=N`,
  `XYLDARA_BROWSER_CLEAR ok=1`, and `XYLDARA_BROWSER_CHECK ok=<0|1> ...` for
  the headless `check` command (errors go to stderr as `xyldara-browser:
  <message>`; exit codes 2 usage or refused address, 3 load failed, 4 check
  failed). `xyldara-defender` prints `XYLDARA_DEFENDER_INFO` lines for
  `info`, `XYLDARA_DEFENDER_SIGNATURES`/`XYLDARA_DEFENDER_RULE` for
  `signatures`, `XYLDARA_DEFENDER_THREAT`/`XYLDARA_DEFENDER_SCAN` for
  `scan`, `XYLDARA_DEFENDER_QUARANTINE`/`XYLDARA_DEFENDER_QUARANTINE_LIST`
  for quarantine entries, `XYLDARA_DEFENDER_RESTORE`/`XYLDARA_DEFENDER_DELETE`,
  `XYLDARA_DEFENDER_MISMATCH`/`XYLDARA_DEFENDER_MISSING`/
  `XYLDARA_DEFENDER_INTEGRITY` for the baseline check, `XYLDARA_DEFENDER_LOG`
  for the audit log, and (window) `XYLDARA_DEFENDER_READY` (errors go to
  stderr as `xyldara-defender: <message>`; exit codes 2 usage, 3 operation
  failed or untrusted signature, 4 detection found).

## Planned layers (later releases)

| Layer | Choice | State |
| --- | --- | --- |
| More Settings change controls | Other system settings (locale, time zone, network proxy, and similar) | Done in 0.7.0: time zone, language, keyboard layout (console keymap and labwc layout for new sessions), and network proxy (saved config and profile script for new login shells) joined the resolution/scale controls with `wlr-randr`, the computer name field, clock format, network, and audio controls |
| Per-user settings | Settings saved for the signed-in account instead of system-wide | Done in 0.7.0 (QEMU): as a normal user, the top-bar clock, keyboard layout, and network proxy are saved under `~/.config/xyldara` (owner `xyldara:xyldara`) instead of `/etc`; the xyldara shell shows the user's clock, and `xyldara-session` applies the user's keyboard layout (user labwc environment file) and proxy (session environment) on the next sign-in of that account. `root` keeps writing the `/etc` system defaults; computer name, time zone, language, and console keymap stay system-wide and answer "System-wide changes need the root account." for a normal user |
| Multi-user login | PAM accounts beyond `root`, session picker | Done in 0.7.0 (QEMU): the live image has `root` (`xyldara`) and `xyldara` (`xyldarauser`, uid 1000, `/home/xyldara`); the login screen has a session picker (click a chip or Left/Right), PAM checks the selected account, and `xyldara-login` starts `xyldara-session` as that account (`root` in the tty1 logind session, `xyldara` via `runuser -l` with `/run/user/1000` and `seatd`). Per-user clock format, keyboard layout, and proxy are done (see Per-user settings); not started: a user management UI, password change, persistent accounts (the live image is RAM-only), and running system-wide controls (NetworkManager/polkit, hostname, time zone, language, console keymap) as an unprivileged account (they still need root) |

## Xyldara layers (planned)

- **XyldaraFS management layer:** lives on top of Linux file systems. It is a
  management/UX layer and package layout, not a replacement kernel file
  system. Not started; design must be documented before code.
- **Xyldara Runtime (XYR):** proprietary application runtime for `.xyldara`
  packages with manifests, signatures, permissions, and sandboxed execution.
  0.1 preview (done in QEMU): `xyldara-xyr` verifies a tar package
  (`xyldara.json`, `files.sha256`, optional Ed25519 `manifest.sig`, `app/`)
  against trusted keys in `/etc/xyldara/xyr/trusted/` and runs the entry
  point through `bubblewrap` with only the manifest's `graphics`, `network`,
  and `storage` permissions; the signed Qt Quick `xyldara-xyr-sample` and the
  console probes ship in `/usr/share/xyldara/apps/`. Packages are authored
  with `xyldara-xyr keygen` and `xyldara-xyr pack`; then `xyldara-xyr verify`
  and `run` enforce the same format, checksums, and signatures. QEMU tests
  cover root,
  the non-root `xyldara` account (uid 1000 inside the bubblewrap user
  namespace, storage under `/home/xyldara`), and the `xyldara` desktop session
  (sample window through `/run/user/1000/wayland-0`). Design, limits, and
  tests: `docs/XYR.md`. Backends: native Linux only in 0.1; Windows
  compatibility only through an optional, separately tested backend (not
  started).
- **Xyldara Setup:** first-boot wizard for network, hardware, drivers (with
  explicit approval, never silent installs), account, locale, time zone,
  privacy, and updates.
- **Xyldara AI:** optional assistant. The existing `XyldaraAI/` 0.2.0 Python
  core is preserved for later integration. The OS must work offline and
  without AI; privileged changes require explicit approval.
- **Xyldara Browser:** original Qt-based privacy browser. 0.1 preview (done
  in QEMU): `xyldara-browser` (`linux/browser/`, Qt 6/QML + Qt WebEngine
  6.140.1 / Chromium 140) runs an off-the-record `QQuickWebEngineProfile`
  (no history, cookies, or cache on disk). A custom `xyldara://` scheme
  handler serves the built-in start page, privacy dashboard, and about page;
  a `QWebEngineUrlRequestInterceptor` blocks `http`/`https`/`ws`/`wss`
  requests whose host matches the 16 tracker domains in
  `/etc/xyldara/browser/blocklist.conf` (subdomains match;
  `XYLDARA_BROWSER_BLOCKLIST` overrides the file) and counts them. The
  1000×560 Qt Quick window has header **Clear**/**Privacy** buttons and a
  `Blocked: N` counter, a toolbar with **Back**, **Forward**, **Reload**,
  **Home**, an address field, and **Go**, a `WebEngineView` page area, and a
  green/red status footer; Super+B opens it and the desktop entry
  `xyldara-browser.desktop` is installed. CLI `version`, `info [--json]`,
  `check <URL>` (headless engine load, JavaScript read, blocked count), and
  window URL arguments. QEMU tests: CLI check (version/info, built-in pages,
  data: page with JavaScript and blocked tracker domain plus subdomain,
  unlisted host not blocked, refused addresses exit 2) and window check
  (tracker page, Home, Privacy dashboard, Back/Forward, address bar typed
  `xyldara://about`, Clear, Alt+F4 back to the desktop). Limits: one window
  and one page (no tabs, bookmarks, history, or downloads), always
  off-the-record, static domain blocklist only (no filter lists, URL rules,
  element hiding, or per-site exceptions), no proxy UI, extensions, or DRM,
  Chromium sandbox disabled in the root session, no Start launcher row. See
  `docs/BROWSER.md`.
- **Xyldara Defender:** integrity, signature, scanning, quarantine, logs, and
  update verification inside established Linux security mechanisms. 0.1
  preview (done in QEMU): `xyldara-defender` (`linux/defender/`, Qt 6/QML)
  verifies a signed Ed25519 signature database
  (`/etc/xyldara/defender/signatures.json` + `.sig`, 3 test rules: one ASCII
  pattern and two SHA-256 hashes) and a signed integrity baseline
  (`/usr/share/xyldara/defender/integrity.sha256` + `.sig`, 29 key XYLDARA OS
  files) against `/etc/xyldara/defender/trusted/*.pem` with `openssl`. `scan
  [--json] [--quarantine] <path>...` hashes regular files and reads files up
  to 4 MiB for pattern rules; `--quarantine` moves detected files to
  `/var/lib/xyldara/defender/quarantine` (folder 0700, `<id>.bin` and
  `<id>.json` mode 0600). `quarantine list|restore|delete`, `integrity
  [--json]`, `signatures [--json]`, `info [--json]`, and `log [--json]
  [count]` (JSON Lines audit log). The 1000×560 Qt Quick window has
  **Integrity check** and **Scan** buttons, a Detections list with
  **Quarantine** buttons, a Quarantine list with **Restore** buttons, and a
  green/red status footer; the desktop entry `xyldara-defender.desktop` is
  installed and `yee-defender` is an alias. The build script signs the test
  signature database and the baseline with a per-build key discarded after
  the build. QEMU tests: CLI check (version/info/signatures, clean scan as
  root and as `xyldara`, two-threat scan text and JSON, non-root quarantine
  refusal, quarantine with mode 600 files in a 0700 folder, restore, delete,
  baseline ok and tamper detection of `/usr/lib/os-release`, untrusted
  `signatures.json` refusal, audit log, usage errors) and window check (Scan,
  Quarantine row 0, Restore, Integrity check, Alt+F4). Limits: 3-rule test
  signature database (no malware feed or update service), ASCII pattern
  matching in files up to 4 MiB, 29-file baseline, RAM-only state, no
  firewall UI, real-time protection, scheduled scan, delete button in the
  window, or Start launcher row. See `docs/DEFENDER.md`.
- **Xyldara AI (OS integration):** 0.1 preview (done in QEMU): `xyldara-ai`
  (`linux/ai/`, Qt 6/QML) and the Xyldara AI 0.2.0 Python backend
  (standard library only, `/usr/share/xyldara/ai`). `os_integration.py`
  reads read-only OS facts (`/etc/os-release`, kernel, hostname, CPU, memory,
  root disk, uptime, session, and a `xyldara-hwd` report summary) and adds a
  fifth read-only tool, `get_os_status`, to the OS registry (the four core
  tools stay unchanged). `xyldara-ai info|status [--json]` and `ask [--json]
  <question>` (also `xyai os status|ask`) answer OS facts, time, arithmetic,
  text counts, capability limits, capabilities, identity, and greetings
  offline; free-form input uses a local model only when installed and
  otherwise gives an honest no-model reply. The integration runs
  `local-only` and never uses cloud. No model is bundled. The 1000×560 window
  shows read-only OS facts, quick prompts, an input field, **Ask**, and a
  green/red status footer; desktop entry `xyldara-ai.desktop`; alias
  `yee-ai`. QEMU tests: CLI check and window check. Limits: offline
  deterministic answers only (no bundled model), read-only facts (no user
  files, commands, or settings), RAM-only conversation, no Start launcher
  row or keybind. See `docs/AI.md`.
- **Xyldara Performance (performance testing):** 0.2 preview (done in QEMU):
  `xyldara-perf` (`linux/perf/`, Qt 6/QML window and CLI) measures a boot
  breakdown from `systemd-analyze` (kernel, userspace, total, graphical
  target, slowest services), a read-only system snapshot (CPU, memory, load,
  uptime, root disk), and eight local benchmarks (CPU integer, CPU float,
  memory copy, tmpfs write, tmpfs read, ISO image read, process spawn, app
  start) against low sanity thresholds. Every `bench` run and window **Run
  benchmarks** click appends one line to
  `/var/lib/xyldara/performance/history.jsonl` (last 200 runs). `info`,
  `bench [--no-save]`, `report`, and `history [--limit N] [--clear]` with
  `--json`; exit 0 ok, 2 usage, 3 history clear failed, 4 threshold failure.
  The 1000×560 window shows boot, system, and history rows (HISTORY, LAST
  RUN), eight benchmark rows with OK/FAIL badges, **Run benchmarks**, and a
  green/red footer; desktop entry `xyldara-perf.desktop`; alias `yee-perf`.
  QEMU tests: CLI check, window check, and history check. Limits: QEMU
  sanity thresholds only (history is in RAM, no real-storage or
  real-hardware benchmarks), one window action, no Start launcher row. See
  `docs/PERFORMANCE.md`.
- **Xyldara Security (security testing):** 0.2 preview (done in QEMU):
  `xyldara-security` (`linux/security/`, Qt 6/QML window and CLI) runs 14
  checks in five groups: accounts (root password hash, empty passwords, UID 0
  accounts, `/etc/shadow` permissions, `xyldara` group memberships), files
  (world-writable files in system paths, SUID/SGID binaries, `/home/xyldara`
  permissions), trusted signing keys (root-owned, read-only, public-only),
  kernel hardening (ASLR, `dmesg_restrict`, `kptr_restrict`), and network
  exposure (unexpected TCP listeners, SSH server). Every audit run (CLI
  `audit`, window **Run audit**, or the daily `xyldara-security-audit.timer`
  → oneshot `xyldara-security-audit.service` with `--source scheduled`)
  appends one JSON line to `/var/lib/xyldara/security/history.jsonl` (last
  200 runs, `source` cli/window/scheduled); `history [--json] [--limit N]
  [--clear]` lists, limits, or clears it; `audit --no-save` skips the entry.
  `info`, `audit`, and `report` with `--json`; exit 0 ok, 2 usage, 3 history
  clear failed, 4 check failure. The 1000×560 window shows system facts, the
  audit summary, SCHEDULE / HISTORY / LAST AUDIT rows, 14 check rows with
  PASS/FAIL badges, **Run audit**, and a green/red footer; desktop entry
  `xyldara-security.desktop`; alias `yee-security`; sysctl baseline
  `/etc/sysctl.d/80-xyldara-security.conf` sets `kernel.kptr_restrict=1`.
  QEMU tests: CLI check (root and non-root), window check, and scheduled
  audit + history check. Limits: audit of 14 fixed checks only (no
  vulnerability, firewall, or malware scan), non-root runs fail two shadow
  checks and cannot write history, history has no tamper protection and is
  in RAM on the live image, no Start launcher row. See `docs/SECURITY.md`.
- **Xyldara Recovery (recovery environment):** 0.1 preview (done in QEMU):
  `xyldara-recovery` (`linux/recovery/`, Qt 6 Core CLI and tty1 text
  console). The ISO has a second systemd-boot entry `XYLDARA OS Recovery 0.1
  (UEFI)` (`02-xyldara-recovery.conf`, kernel parameter `xyldara.recovery=1`);
  `/root/.bash_profile` runs `xyldara-recovery console` on tty1 in recovery
  mode instead of `xyldara-login`, so the login manager and desktop do not
  start. Ten read-only checks (boot mode, live root overlay, available
  memory, 13 components, 4 desktop/login config files, trusted keys,
  Defender database, Defender integrity baseline of 29 files, security
  sysctl baseline, 3 enabled network units). `info`, `diagnose`, and
  `report` with `--json`, `export <dir>` (JSON and text report), and
  `console`; exit 0 ok, 2 usage, 3 operation failed, 4 check failure; alias
  `yee-recovery`. QEMU tests: CLI check and recovery boot check (one-shot
  entry, cmdline, tty1 console screendumps, power off). Limits: read-only
  diagnostics only (no installer, disk repair, backup, or restore), no
  graphical window, no Start launcher row. See `docs/RECOVERY.md`.
- **Xyldara Installer (graphical installer):** 0.1 preview (done in QEMU):
  `xyldara-installer` (`linux/installer/`, Qt 6/QML window and CLI) installs
  the running live system to a blank whole disk of at least 8 GiB. Safety:
  root needed; mounted disks, the live boot medium, partitions, read-only
  disks, virtual/loop devices, and disks under 8 GiB are refused before any
  write; `--confirm-erase DEV` must equal `--disk DEV`; `--user NAME
  --password PASS` are required. Thirteen steps: validate, wipe (`wipefs`),
  GPT (`sfdisk`: 512 MiB EFI System + ext4 root), `mkfs.fat -F 32`
  `XYLDARA_ESP`, `mkfs.ext4` `xyldara-root`, mount under
  `/run/xyldara-installer/target` (+ `/efi`), `cp -a /run/archiso/airootfs`,
  configure (hostname `xyldara`, remove `archiso.conf` and old
  `/etc/machine-id`, `/etc/fstab` by UUID, `/etc/os-release` symlink,
  installed `/etc/motd`), user (remove preview account `xyldara` and
  `/home/xyldara`, `useradd -m -G wheel,seat,audio,video,input,render NAME`,
  `chmod 700` home, `passwd -l root`, `/etc/sudoers.d/10-xyldara-wheel`
  `%wheel ALL=(ALL:ALL) ALL`, password through `chpasswd` on stdin),
  `arch-chroot` `systemd-machine-id-setup && mkinitcpio -k <kver> -S autodetect
  -g /boot/initramfs-linux.img`, systemd-boot on the ESP
  (`/EFI/BOOT/BOOTX64.EFI`, `/EFI/systemd/systemd-bootx64.efi`, kernel and
  initramfs under `/xyldara/`, `loader.conf`, entry `xyldara.conf` with
  `root=UUID=<root> rw console=tty0 console=ttyS0,115200 quiet loglevel=3`),
  write `/etc/xyldara/install.json`, sync and unmount. The 1000×560 window
  shows live facts, the plan, up to 3 disks, and the 13 steps;
  **Install XYLDARA OS** opens the account confirmation overlay (user name,
  password, confirm password; **Cancel** writes nothing; **Erase and
  install** runs the install). CLI `version`, `help`, `info [--json]`,
  `disks [--json]`, `plan [--disk DEV] [--json]`, `install --disk DEV
  --confirm-erase DEV --user NAME --password PASS [--json]`; exit 0 ok, 2
  usage, 3 operation failed. `yee-installer` alias, desktop entry
  `xyldara-installer.desktop`, report JSON
  `/run/xyldara/installer-report.json`. The installed system's login screen
  hint reads "Installed system · sign in with your account" (from
  `/etc/xyldara/install.json`) and `XYLDARA_LOGIN_READY` logs
  `image=installed` with only the created user in `accounts=`. QEMU tests:
  CLI check (including invalid credential refusals), window check (typed
  account in the dialog), and installed boot check (target disk alone, fresh
  OVMF variables, `root=UUID` ext4 root, vfat `/efi`, created user with sudo,
  root locked, preview account gone, login picker shows only the new user,
  clean power-off). Limits: erases the whole disk, live rootfs only (no
  encryption, dual boot, swap, or custom hostname; one chosen user account,
  root locked), UEFI only, no Start launcher row, not in the Defender
  baseline, QEMU only. See `docs/INSTALLER.md`.
- **Xyldara Store:** signed repositories, discovery, install/update/remove.
  0.1 preview (done in QEMU): `xyldara-store` (`linux/store/`) reads local
  repository directories from `/etc/xyldara/store/sources.conf`, accepts only
  indexes signed with Ed25519 (`index.json.sig`) by a key in
  `/etc/xyldara/store/trusted/*.pem`, and checks each package's size and
  SHA-256 against the signed index plus `xyldara-xyr verify` before copying
  it to `/var/lib/xyldara/store/apps/<id>.xyldara` and recording it in
  `/var/lib/xyldara/store/installed.json`. Install, update, and remove need
  root; catalog reads and `run` work as a normal user. The ISO build packs a
  signed repository (`XYLDARA OS Live Repository`: `XYR Sample`, `XYR Sandbox
  Probe`, signed `XYR Open Probe`) and installs `xyldara-live.pem` as the
  trusted index key. CLI `refresh`, `list`, `info`, `install`, `update`,
  `remove`, `run`, and `build-index --sign`; Qt Quick window with catalog
  rows, state badges, Install/Update/Remove buttons, Refresh, and a status
  line. QEMU tests: CLI check (text/JSON catalog, non-root refusal, install,
  update, remove, sandboxed run, tampered index, unsigned index, same-size
  package tamper, unsigned package in `build-index`, untrusted package signer,
  cleanup) and window check (open, row 0 Install of
  `org.xyldara.xyr-probe`, `xyldara-store run` in the sandbox, Refresh, row 0
  Remove, Alt+F4 back to the desktop). Limits: local repository directories
  only (no remote transport or download UI), RAM-only installs on the live
  ISO, no Start launcher row or dock button yet, no dependencies or rollback,
  no key rotation or revocation list, and no permission prompt UI. Design,
  markers, and tests: `docs/STORE.md`.

## Module boundaries

- Every component is a separate directory/package with its own build and
  tests, so parts can be upgraded independently.
- Proprietary Xyldara code stays under `LicenseRef-XyldaraOS-Proprietary`.
  Arch packages and third-party components keep their own licenses; see
  [LICENSING.md](LICENSING.md).
- The live ISO profile is isolated in `linux/archiso/profile/`; the build
  tooling is in `linux/scripts/`.

## Data flow at boot (current live ISO)

1. OVMF firmware starts `EFI/BOOT/BOOTX64.EFI` (systemd-boot) from the
   attached FAT EFI system partition.
2. systemd-boot loads `xyldara/boot/x86_64/vmlinuz-linux` and
   `initramfs-linux.img` with `archisobasedir=xyldara archisosearchuuid=...`.
3. The archiso initramfs hooks find the ISO by UUID, mount
   `xyldara/x86_64/airootfs.sfs` as the live root, and switch to it.
4. systemd starts the base system; `xyldara-release.service` prints
   `XYLDARA_LINUX_BOOT_OK ...` on the console and kernel log;
   `xyldara-splash.service` draws the XYLDARA OS console boot splash (emblem,
   wordmark, tagline) and clears the screen; `xyldara-hwd.service` writes
   `/run/xyldara/hardware.json`.
5. agetty auto-logs in `root` on tty1 and ttyS0, and `getty@tty2.service`
   shows a text login on tty2 (`Ctrl+Alt+F2`); `/etc/profile.d` runs
   `xyldara-welcome` to show the XYLDARA OS banner.
6. On tty1, `/root/.bash_profile` runs `xyldara-login`, which starts labwc with
   `/etc/xyldara-login/labwc/rc.xml` and `xyldara-lockscreen --login`. The login
   screen shows the session picker (`root` and `xyldara`); the password of the
   selected account (`root` / `xyldara` or `xyldara` / `xyldarauser`) is checked with
   PAM and the chosen name goes into the result file.
7. After sign-in, `xyldara-session` runs as the selected account: it starts
   `pipewire`, waits for its socket, then starts `wireplumber`; it applies the
   account's per-user settings when present (`~/.config/xyldara/proxy.conf`
   exports the proxy, `keyboard.conf` becomes the user labwc environment
   file), then starts `labwc`; labwc's autostart starts `xyldara-shell`, which
   loads the QML shell over layer-shell, reads the user clock file first, and
   writes the `XYLDARA_SHELL_READY ...` marker. Non-root sessions use
   `runuser -l`, `/run/user/<uid>`, a private session bus, and `seatd` for
   DRM/input. ttyS0 stays a root shell.
8. `NetworkManager` (with `wpa_supplicant`) and `systemd-resolved` run in the
   background. `systemd-networkd` is masked so the Arch preset cannot enable
   it; `iwd` and `dhcpcd` are not installed.
