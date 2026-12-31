# YeeYeeOS Linux

**YeeYeeOS** is a Linux-based desktop operating system developed by
YeeYeeDevelopment. Arch Linux is the foundation: the Linux kernel handles
hardware, memory, scheduling, and device drivers. YeeYeeDevelopment builds the
operating system experience, desktop, applications, runtime, services, and
ecosystem on top.

- Version: **0.7.0 Developer Preview (System Integration)**
- Architecture: x86_64, UEFI
- Base: Arch Linux, systemd, Linux kernel 7.3
- Status: live development ISO boots in QEMU/OVMF to a YeeYeeOS login screen
  (PAM sign-in over labwc + ext-session-lock with a session picker for the
  `root` and `yee` accounts), then a labwc Wayland desktop
  with the layer-shell YeeYeeOS Qt 6/QML shell, window management, a Super+L
  lock screen, a Start launcher that opens YeeYee Settings and YeeYee Files,
  NetworkManager with network controls, time zone, language, keyboard
  layout, and network proxy controls in YeeYee Settings, the `yee-hwd`
  hardware report, and PipeWire audio. No
  installer yet.

![YeeYeeOS Linux 0.7.0 login screen](docs/screenshots/yee-login-0.7.0.png)

![YeeYeeOS login screen with the yee account selected](docs/screenshots/yee-login-yee-0.7.0.png)

![YeeYeeOS Linux 0.7.0 desktop](docs/screenshots/yee-desktop-0.7.0.png)

![YeeYeeOS Start launcher](docs/screenshots/yee-start-panel-0.7.0.png)

![YeeYee Settings window over labwc](docs/screenshots/yee-settings-0.7.0.png)

![YeeYee Settings Network pane with NetworkManager](docs/screenshots/yee-settings-network-0.7.0.png)

![YeeYeeOS lock screen](docs/screenshots/yee-lockscreen-0.7.0.png)

![YeeYee Files window over labwc](docs/screenshots/yee-files-0.7.0.png)

## What works today (0.7.0)

- **Login manager and lock screen (`yee-login`, `yee-lockscreen`)**:
  - `/usr/local/bin/yee-login` runs on tty1 from `/root/.bash_profile`. It
    starts a private labwc compositor with `/etc/yee-login/labwc/rc.xml` (no
    autostart, so no desktop process starts before sign-in) and runs
    `yee-lockscreen --login` as its primary client.
  - `yee-lockscreen` is a Wayland client for `ext-session-lock-v1`. It draws
    the login/lock UI with QPainter into wl_shm buffers (Qt offscreen
    platform) and reads the keyboard through xkbcommon. It works in two modes:
    the login greeter, and the session lock screen (no arguments).
  - **Session picker** (login mode): the login screen lists the accounts
    from `/etc/passwd` - `root` and normal users with a login shell - as
    rounded chips below the avatar (`root` selected by default). A mouse
    click on a chip selects that account and focuses the password field;
    Left/Right also switch the account. The avatar shows the initial of the
    selected account. After the yee session is ended (tested from the serial
    console), the login screen comes back with root selected. The lock screen
    shows the plain user name and has no picker.
  - Sign-in is checked with PAM using the service `yee-login`
    (`/etc/pam.d/yee-login`, `pam_unix`) for the selected account: a wrong
    password keeps the screen up and shows "Incorrect password. Try again.";
    the right password writes `ok` and `user=<name>` to the result file, the
    greeter exits, labwc exits, and `yee-login` starts `yee-session` as that
    account. When the session ends, tty1 returns to the login screen.
  - Live image accounts: `root` with password `yeeyee`, and `yee` (uid 1000,
    home `/home/yee`, bash, groups `seat`, `audio`, `video`, `input`,
    `render`) with password `yeeuser`. The passwords differ, so the test
    proves PAM checks the selected account: `yeeyee` is rejected for `yee`.
    The login screen shows both as a "Developer preview live image" hint (the
    lock screen does not). The accounts live in RAM only; there is no user
    management UI and no password change.
  - Session per account: `root` runs `yee-session` in the tty1 logind
    session. `yee` runs through `runuser -l yee` with its own runtime
    directory `/run/user/1000` (mode 0700), a private session D-Bus started by
    `yee-session`, and `seatd` (`seatd.service` enabled at boot, socket
    `/run/seatd.sock` root:seat) to open the DRM and input devices, because
    the tty1 logind session belongs to root. The yee desktop renders the same
    shell and wallpaper as root. Settings as `yee` saves the top-bar clock,
    keyboard layout, and proxy under `~/.config/yeeyee` (they apply to new
    sessions of that user); audio and display controls act on yee's own
    session. System-wide actions (hostname, time zone, language, console
    keymap, and NetworkManager) still need `root`.
  - The lock screen is started with **Super+L** or the Power panel's **Lock**
    button. While locked, labwc blocks its own keybinds; Esc clears the
    password field, Enter submits.
  - The password field takes pointer focus: it starts focused (red ring), a
    mouse click outside it unfocuses it and typing or Enter is ignored until
    it is clicked again, and a click on the field focuses it and resets the
    caret. The test clicks outside and on the password field on both the login
    screen and the lock screen before typing.
- **Window management and Wayland session**: `labwc` 0.20 (wlroots stacking
  compositor) runs on tty1 with the DRM output and the pixman software
  renderer. Applications open as normal windows with YeeYee titlebars (theme
  in `/usr/share/themes/YeeYee/openbox-3`). labwc defaults give drag, resize,
  minimize, maximize, **Alt+Tab**, **Alt+F4**, **Super+A**, snap-to-edge, and
  four virtual desktops. Dragging a window by its titlebar to the left or
  right edge snaps it to that half of the desktop area between the top bar
  and the dock, dragging it to a corner snaps it to that quarter, and
  dragging it to the top edge maximizes it; dragging a window corner resizes
  width and height together. The automated test checks these with the mouse.
  The serial console ttyS0 stays a root shell.
- **YeeYeeOS shell (`yee-shell`)**: a Qt 6 / QML shell from `linux/shell/`
  built on Qt LayerShellQt. It uses three wlr-layer-shell surfaces:
  - **desktop** (background layer): grid backdrop, red accent glow, greeting;
  - **top bar** (top layer, 52 px): brand, version, Wayland chip, live clock
    and date. The clock re-reads `/etc/yeeyee/display.conf` every second:
    24-hour (default) or 12-hour time, with optional seconds;
  - **dock** (bottom layer surface, 680 px wide): **Start**, Settings, Files,
    and Power buttons. It expands upward while a panel is open.
  - **Start launcher**: F10 or **Super+Space** toggles it; the dock takes
    keyboard focus while it is open. Up/Down selects, **Enter** opens YeeYee
    Settings or YeeYee Files, **Esc** closes. A search box below the rows
    filters them as you type: **Enter** opens the match and **Esc** clears
    the text first, then closes the launcher. Mouse clicks on the launcher
    rows and on the dock Start, Settings, and Files buttons open the apps
    and are exercised by the test.
  - **Power panel**: Restart and Power off call `systemctl reboot` /
    `systemctl poweroff`; **Lock** starts `yee-lockscreen`. The automated test
    clicks Power in the dock and, with the mouse, **Lock**, **Restart**, and
    **Power off** in the panel. After **Restart** the guest reboots, boots
    the live ISO again, and a second sign-in through the login screen returns
    to the desktop. After **Power off** the VM shuts down cleanly in 3.9 s
    (QEMU exit code 0, serial shows the systemd power-off sequence and
    `reboot: Power down`).
- **labwc shortcuts** (`/etc/xdg/labwc/rc.xml`): F10 / Super+Space toggle the
  Start launcher; **Super+Return** opens YeeYee Settings; **Super+E** opens
  YeeYee Files; **Super+L** locks the session; **Ctrl+Super+Left/Right** switch
  virtual desktops; the XF86 audio keys call `wpctl` for volume and mute.
- **YeeYee Settings (`yee-settings`)**: a 1000x560 window with System,
  Hardware, Network, Audio, and Display panes. Up/Down (or Left/Right) switch
  panes; F5 or **Refresh** re-reads live data. Every value comes from the live
  system: the `yee-hwd --json` report, running processes, the Qt screen and
  platform, the session environment, NetworkManager, and WirePlumber. The
  **System** pane has a **COMPUTER NAME** field with **Apply** that sets the
  hostname through `hostnamectl`, and a **REGIONAL** card with **TIME ZONE**
  chips (UTC, Europe/Berlin, America/New_York, America/Chicago, Asia/Tokyo;
  `America/Chicago` is US Central time: CST in winter, CDT in summer) and
  **LANGUAGE** chips (C.UTF-8, English (US), Deutsch) that change the live
  system through `timedatectl` and `localectl` (the language applies to new
  sessions), a **KEYBOARD** card with English (US) and Deutsch chips
  (`localectl set-keymap` for the console keymap and `XKB_DEFAULT_LAYOUT`
  in `/etc/xdg/labwc/environment`; the desktop layout applies to new
  sessions), and a **NETWORK PROXY** card with a proxy field and
  **Apply**/**Clear** buttons (saves `/etc/yeeyee/proxy.conf` and exports
  `http_proxy`/`https_proxy` for new login shells through
  `/etc/profile.d/yee-proxy.sh`); the other System and Hardware values are
  read-only facts. The **Network** pane has real
  NetworkManager controls: connectivity summary, device cards (type, state,
  connection, IPv4, MAC) with **Disconnect**/**Connect**, a **Wi-Fi** section
  with radio **Turn Wi-Fi off/on**, **Scan**, a network list, and a join form
  (SSID and password) with result messages. The **Audio** pane has real
  WirePlumber controls for the default output: an **output-device list** (each
  sink with its node name; a click makes it the default output and the green
  **Default** badge moves to that row), **Volume down**, **Volume up** (5%
  steps), and **Mute**/**Unmute** through `wpctl`, with the live percentage, a
  level meter, and the default sink name. Below it, the **INPUT VOLUME**
  card has the same Volume down, Volume up, and Mute/Unmute controls for the
  default input source, and the **APPLICATIONS** list shows each PipeWire
  playback stream with its percentage, **Vol -**, **Vol +**, and
  **Mute**/**Unmute** buttons. A 1.5 s hot-plug watch refreshes the audio
  lists when devices or streams appear or disappear; Refresh, F5, and a pane
  switch still re-read everything. The **Display** pane's **SCREEN** card
  shows the active labwc output (`wlr-randr`: name, current mode, scale)
  with a chip for every mode the output reports and scale presets **100%**
  and **75%**; a click changes the output mode or scale at once (live
  session only). Below it the **TOP BAR CLOCK** card writes
  `/etc/yeeyee/display.conf` (`24-hour clock: On/Off`, `Seconds: On/Off`).
  The same backend also exposes
  `yee-settings --network-json`, `yee-settings --network-action
  <scan|join|connect|disconnect|wifi-on|wifi-off> [args]`, `yee-settings
  --audio-json` (with the output devices, the input, and the playback
  streams), `yee-settings --audio-action
  <volume-up|volume-down|toggle-mute|set-default|input-volume-up|input-volume-down|toggle-input-mute|stream-volume-up|stream-volume-down|toggle-stream-mute> [arg]`,
  `yee-settings --system-json`, `yee-settings --system-action
  <set-hostname|set-timezone|set-locale> [arg]`, `yee-settings
  --display-json`, and `yee-settings --display-action
  <set-clock24|set-seconds|set-mode|set-scale> [arg]` on the command line
  (the CLI needs the session environment for `wlr-randr`). The test clicks
  the Network pane's Disconnect, Connect, and Wi-Fi radio buttons with the
  mouse, and also checks the same actions through the CLI. Against a
  simulated Wi-Fi access point (`yee-wifi-sim`: `mac80211_hwsim` radios +
  `hostapd` + `dnsmasq`), the test clicks **Scan**, clicks the listed network,
  types a wrong password (rejected with an error message), then the right
  password, and the VM joins the network with DHCP. Result messages sit in a
  fixed bar above the scrolling pane; selecting a network scrolls the join
  form into view. The test also clicks the sidebar **Audio** row and the
  **Volume down**, **Volume up**, and **Mute** buttons with the mouse, and
  `wpctl` confirms the volume steps 0.40 → 0.35 → 0.40 and the mute toggle.
  It clicks the input **Volume down**, **Volume up**, and **Mute** buttons
  (`wpctl` confirms 1.00 → 0.95 → 1.00 and the mute flag), adds a second
  PipeWire sink (a null sink) from the shell and waits for it to appear
  without a click (hot-plug), clicks the new output row (WirePlumber makes
  it the default output, checked with `wpctl` and `yee-settings
  --audio-json`), clicks the built-in output row to switch back, removes the
  null sink and checks that its row disappears without a click. It starts
  `pw-cat` playing a generated silent WAV file: the stream appears under
  **APPLICATIONS** as `pw-cat`, and clicks on **Vol -**, **Vol +**, **Mute**,
  and **Unmute** change that stream's volume and mute flag (`wpctl
  get-volume <node>`); after `pkill` the list is empty again. It then clicks
  the sidebar **System**, **Hardware**, and **Display** rows (the pane
  redraws and the red selection bar moves to the clicked row), types
  `yee-lab` in the **COMPUTER NAME** field, clicks **Apply** and checks the
  kernel hostname and `--system-json` (then restores `yee-live` through the
  CLI), clicks the **Europe/Berlin**, **America/Chicago**, and **Deutsch**
  chips in the **REGIONAL** card and checks the time zones (`timedatectl`,
  `/etc/localtime`, `date +%Z` CET and CST), the locale (`/etc/locale.conf`,
  `locale -a`), and the green messages, checks that the CLI rejects unknown
  zone and language ids, and restores UTC and C.UTF-8 through the CLI; clicks
  **Deutsch** in the **KEYBOARD** card and checks `/etc/vconsole.conf`
  (`KEYMAP=de`) and `XKB_DEFAULT_LAYOUT=de` for labwc, checks that the CLI
  rejects unknown layouts, and restores `us`; scrolls the System pane down,
  types `proxy.lab:8080` in the **NETWORK PROXY** field, clicks **Apply**
  and checks `/etc/yeeyee/proxy.conf`, `/etc/profile.d/yee-proxy.sh`, and
  `http_proxy` in a new login shell, checks that the CLI rejects bad proxy
  values, then clicks **Clear** and checks that the files are gone and a new
  login shell has no proxy; clicks
  **Seconds** and **24-hour clock** in the Display pane,
  checking `/etc/yeeyee/display.conf` and the clock pixels in the top bar
  (`HH:MM:SS`, 12-hour `11:05 PM`), and clicks the **1024 × 768** chip, the
  **1280 × 800** chip, and the **75%** and **100%** buttons in the SCREEN
  card: `wlr-randr` confirms the mode and scale each time, the screendump
  becomes 1024x768 and returns to 1280x800, and the 75% desktop is compared
  with the 100% one (and restored). Back on the Audio pane it clicks
  **Refresh**: a sink volume of 0.25 set from the shell appears in the Audio
  pane only after the click, and the "Updated" time changes. Real Wi-Fi
  hardware was not tested.
- **Networking (NetworkManager)**: `NetworkManager` 1.58 replaces `iwd`,
  `systemd-networkd`, and `dhcpcd` (all removed from the image; the
  systemd-networkd units are masked so the Arch preset cannot re-enable
  them). `wpa_supplicant` is installed for Wi-Fi, and `systemd-resolved`
  handles DNS (`dns=systemd-resolved` in
  `/etc/NetworkManager/NetworkManager.conf`). Wired Ethernet gets DHCP
  automatically: in QEMU, `enp0s2` comes up connected on `10.0.2.15/24`. The
  boot test checks `nmcli`, NetworkManager's live JSON snapshot through
  `yee-settings --network-json`, and the disconnect, reconnect, and Wi-Fi
  radio off/on actions through `yee-settings --network-action`. For QEMU
  tests, `yee-wifi-sim` (only when run, never at boot) loads `mac80211_hwsim`
  with two radios, runs a WPA2-PSK access point `YeeYee-Lab` on `wlan1` with
  `hostapd`, and hands out DHCP leases with `dnsmasq`; `wlan0` stays managed
  by NetworkManager. The Settings Network pane lists only managed Ethernet
  and Wi-Fi devices.
- **YeeYee Files (`yee-files`)**: a 1000x560 file browser with a Places
  sidebar (Home, Root, System config, Shared data, YeeYee, Temporary), folder
  navigation, and text/image/binary preview. A toolbar has **Copy…**,
  **Move…**, **Rename…**, and **Delete** buttons for the selected file or
  folder: a click selects an item (a folder opens with a double-click or
  Enter), **F2** renames, the **Delete** key opens a delete confirmation, and
  the dialogs take a typed new name or destination folder path (Enter
  confirms, Esc cancels). The toolbar also has **New folder** (a dialog takes
  the folder name; **Undo** removes the new folder again while it is empty),
  **Trash** (moves the selection to `~/.local/share/Trash` with a
  `.trashinfo` file), and **Undo** (Ctrl+Z; steps back through copy, move,
  rename, trash, delete, new folder, and replace operations). **Delete**
  keeps the item in a session undo area (`~/.local/share/yee-files/undo`) so
  Undo can restore it; closing Files removes that area. Ctrl+click selects
  several items, Ctrl+A selects all, a drag on the empty list area draws a
  rubber band that selects every row it touches, and **Copy…** or **Move…**
  with several items asks **Replace existing item?** before replacing a name
  that already exists (the old copy goes to the Trash). Dragging a row onto a
  folder row moves it there, and a name conflict on that drop opens the same
  Replace prompt. The **search box** in the header searches below the open
  folder by name when you press Enter: each result row shows the folder that
  holds the match, a click previews it, and Enter opens its folder with the
  file selected (Esc clears the search). Copy and Move work recursively for
  folders and refuse to copy or move a folder into itself; a green status
  line reports the result. Changes last for the live session.
  `yee-files --list PATH` prints the folder listing as JSON for scripts and
  tests.
- **Hardware detection (`yee-hwd`)**: a Qt 6 Core tool and enabled oneshot
  service (`yee-hwd.service`) that writes `/run/yeeyee/hardware.json`. It
  reports system identity, CPU, memory, GPUs, storage, network PCI devices and
  interfaces, audio PCI devices and ALSA cards, and firmware/microcode state.
  It does not install or load drivers. A real-hardware test kit is included:
  on tty2 (`Ctrl+Alt+F2`) or the serial console, `yee-hw-report --tone
  /mnt/usb` collects `yee-hwd`, network, audio, and rendering facts into a
  report bundle (`report.md`, `hardware.json`, `logs/`) and plays a 2 s test
  tone. See [docs/HARDWARE_TEST_KIT.md](docs/HARDWARE_TEST_KIT.md).
- **Audio (PipeWire)**: `pipewire` 1.6, `pipewire-pulse`, `pipewire-alsa`, and
  `wireplumber` 0.5 are in the image. `yee-session` starts `pipewire` directly
  and waits for its socket before starting `wireplumber` (the Arch user units
  skip root; starting both at once made WirePlumber exit early). In a manual
  session `wpctl status` listed the emulated HDA sink (`Built-in Audio Analog
  Stereo`) and its default source. The YeeYee Settings **Audio** pane lists
  the output devices, changes the default output (WirePlumber), and controls
  volume (5% steps) and mute (`wpctl`) for the default output and input and
  for each playback stream; a hot-plug watch updates the lists. The boot test
  clicks the buttons, rows, and stream controls with the mouse. The second
  output in the test is a PipeWire null sink and the playback stream is
  `pw-cat` playing silence; real sound hardware was not tested and no
  audible output was played or recorded.
- **Hardware enablement for real laptops (Lenovo B50 target)**:
  - `linux-firmware` default set, 402 MiB installed (all vendor packages
    except the 1.5 GiB `linux-firmware-amd` non-GPU package): Intel Wi-Fi,
    Realtek, Broadcom, Atheros, MediaTek, AMD/NVIDIA GPUs, audio and more;
  - `intel-ucode` and `amd-ucode` CPU microcode with the initramfs microcode
    hook;
  - `NetworkManager` + `wpa_supplicant` + `systemd-resolved` enabled, as
    described above. Wi-Fi can be joined from YeeYee Settings → Network or
    from a console with `nmcli device wifi connect "<SSID>" password "..."`.
- **Linux foundation**: Linux 7.3.11, UEFI systemd-boot, squashfs live root
  (zstd), `/etc/os-release` 0.7.0, hostname `yee-live`,
  `yee-release.service`, `yee-welcome` banner, `yee-session`; tty1 runs
  `yee-login` (login screen → desktop session), ttyS0 auto-logs in root, and
  tty2 (`Ctrl+Alt+F2`) has a text login for the hardware test kit command.
- **QEMU/OVMF boot and desktop test**: `tests/test-iso-boot.py` passes **71/71**
  checks in 1142 s with KVM: boot + serial shell, os-release/kernel/tools,
  firmware/microcode/NetworkManager/resolved/login tools, `yee-hwd --json`,
  `yee-files --list`, login screen (labwc + ext-session-lock, PAM, session
  picker with `root` and `yee`), typing ignored while the field is unfocused,
  wrong password rejected, clicking the `yee` chip and yee's password starting
  the desktop as `yee` (root's password rejected for yee; labwc, yee-shell,
  PipeWire and WirePlumber owned by `yee`), per-user Settings as `yee` (clock
  format, keyboard layout, and proxy saved under `/home/yee/.config/yeeyee`
  with `/etc` unchanged; the yee shell shows the 12-hour clock; audio and
  display from yee's own session; system-wide changes refused), a second yee
  sign-in applying the per-user proxy environment, user labwc keyboard
  layout, and 12-hour clock (ending the yee session returns to the login
  screen each time), clicking the `root` chip and signing in as `root` starts
  `yee-session`, labwc + layer-shell `yee-shell` on Wayland, PipeWire + WirePlumber, NetworkManager wired DHCP,
  disconnect/reconnect + Wi-Fi radio actions, rendered 1280x800 desktop, F10
  Start launcher, typing `fil` in the launcher search box (the rows filter to
  YeeYee Files) and Enter opening it, Enter in the launcher opening YeeYee
  Settings, switching to the Network pane, mouse clicks on Disconnect/Connect
  and the Wi-Fi radio button, Alt+F4 closing it back to the desktop, Super+E
  opening YeeYee Files, Super+L lock
  screen, typing ignored until the lock password field is clicked, wrong and
  right passwords on the lock screen, mouse clicks on the dock Power button
  and the Power panel Lock button, mouse clicks on dock Start (opening the
  launcher and its Settings row) and dock Settings, mouse clicks on the
  Settings titlebar buttons (maximize, restore, minimize, Alt+Tab back,
  close), mouse drags that move the window by its titlebar and resize it from
  its right edge, titlebar drags to the left/right edges that snap the window
  to that half of the usable area, to the top-left corner that snap it to
  that quarter, and to the top edge that maximize it (restored with the
  maximize button), and bottom-right and top-left corner drags that resize
  width and height together, dock Files, YeeYee Files operations on a lab folder under
  `/root` (Home click and folder open, F2 rename dialog with a typed name and
  Enter, Copy… with a typed destination and a dialog click on Copy for a file
  and for a folder, Move… with a typed path and Enter, the Delete key and a
  dialog click on Delete, **Trash** and **Undo**, Ctrl+click multi-select
  into the **Replace existing item?** prompt with **Replace** and **Ctrl+Z**
  Undo, a drag of a file row onto a folder row, a rubber-band drag that
  selects two rows with **Trash** and **Ctrl+Z**, a drag onto a folder row
  with a name conflict opening the Replace prompt with **Replace** and
  **Ctrl+Z**, a Delete that waits in the session undo area until
  **Undo**, a **New folder** button with a typed name and **Ctrl+Z**, and a
  search for a subfolder file with preview and reveal, each result checked on
  disk from the serial shell; closing Files
  removes the session undo area), a mouse click on **Scan** and on the listed
  network in the Wi-Fi card, a wrong password in the join form being rejected
  and the right password joining the simulated WPA2 access point with DHCP
  (after mouse wheel scrolling of the pane), mouse clicks on the Audio
  pane's **Volume down**, **Volume up**, and **Mute** buttons with `wpctl`
  confirming the volume steps and the mute toggle, input **Volume down**,
  **Volume up**, and **Mute** (checked with `wpctl`), a second PipeWire sink
  (null sink) added from the shell that appears in the list without a click
  (hot-plug) and mouse clicks on its row and on the built-in row changing
  the default output sink through WirePlumber (checked with `wpctl`), the
  row disappearing again when the null sink is removed, a `pw-cat` playback
  stream listed under **APPLICATIONS** with mouse clicks on its **Vol -**,
  **Vol +**, **Mute**, and **Unmute** buttons (checked with `wpctl`), mouse
  clicks on the sidebar **System**, **Hardware**, and **Display** rows, the
  **COMPUTER NAME** field with **Apply** changing the hostname (checked
  through `/proc/sys/kernel/hostname` and `--system-json`), the Display
  **TOP BAR CLOCK** **Seconds** and **24-hour clock** buttons (checked in
  `/etc/yeeyee/display.conf` and in the top-bar clock pixels), the Display
  **SCREEN** card's **1024 × 768** chip, **1280 × 800** chip, **75%**, and
  **100%** buttons (checked with `wlr-randr`, the screendump sizes, and the
  green messages), a mouse click
  on **Refresh** (an out-of-band `wpctl` volume change appears in the Audio pane after the
  click and the "Updated" time changes), the **F5** key doing the same
  refresh in Settings (the pane matches the Refresh-button result except the
  time text), the hardware test kit (`getty@tty2.service` active;
  `yee-hw-report --tone` writes `report.md`, `hardware.json`, and `logs/`,
  read back and checked from the serial shell), a mouse click on the Power
  panel's **Restart** button (the VM reboots, boots the ISO again, and a
  second mouse sign-in returns to the desktop), and finally a mouse click on
  the Power panel's
  Power off button, after which the VM shuts down cleanly (QEMU exit code 0,
  `reboot: Power down`).
  Evidence: [results JSON](docs/test-evidence/linux-iso-boot-0.7.0.json),
  [serial log](docs/test-evidence/linux-iso-boot-0.7.0-serial.log).

## Repository layout

```
linux/archiso/profile/   archiso profile: packages, branding, boot config, live overlay
linux/shell/             yee-shell: layer-shell desktop, top bar, dock, Start launcher
linux/settings/          yee-settings: YeeYee Settings window, NetworkManager backend, CLI
linux/files/             yee-files: YeeYee Files browser, file operations, and --list backend
linux/hwd/               yee-hwd: hardware detection tool and --json report
linux/login/             yee-lockscreen: login greeter and session lock screen (Wayland client)
linux/scripts/           setup-arch-env.sh (Arch + Qt 6 toolchain), build-iso.sh (ISO builder)
tests/test-iso-boot.py   QEMU/OVMF boot + desktop test for the ISO
docs/                    architecture, migration, roadmap, build, branding, licensing, hardware, evidence
YeeYeeAI/                existing YeeYee AI 0.2.0 project (preserved for later OS integration)
```

## Quick start

```sh
# 1. Prepare the Arch build environment (network required the first time)
linux/scripts/setup-arch-env.sh

# 2. Build the live development ISO (about 5-7 minutes with a warm package cache)
linux/scripts/build-iso.sh
# -> build/iso-out/yeeyeeos-0.7.0-dev-x86_64.iso (+ .sha256)

# 3. Boot and desktop-test it in QEMU/OVMF
source ~/toolchain/env.sh   # provides qemu-system-x86_64 and OVMF_DIR here
python3 tests/test-iso-boot.py --iso build/iso-out/yeeyeeos-0.7.0-dev-x86_64.iso
```

The same commands work on a normal Linux host with `qemu-system-x86_64`, OVMF,
`curl`, `tar`, `zstd`, and `python3`; root is not required.

## Live image at a glance

- UEFI El Torito ISO (about 1.07 GiB) with an attached FAT EFI system
  partition, systemd-boot, Linux 7.3.11, squashfs live root.
- tty1 starts `yee-login`: labwc + the `yee-lockscreen` login screen with
  the session picker (`root` and `yee`). Sign in as `root` / `yeeyee` or
  `yee` / `yeeuser` (PAM service `yee-login`); then `yee-session` starts
  PipeWire/WirePlumber and `labwc` → `yee-shell` (1280x800 in QEMU) as that
  account. ttyS0 gives a root shell with the `yee-welcome` banner.
- Kernel command line: `archisobasedir=yee archisosearchuuid=... console=tty0 console=ttyS0,115200 systemd.firstboot=0`.
- Markers: `YEEYEEOS_LINUX_BOOT_OK version=0.7.0 ... desktop=wayland-qt6`
  from `yee-release.service`; `YEEYEEOS_LOGIN_READY version=0.7.0 mode=login
  compositor=labwc user=root accounts=root,yee`, `YEEYEEOS_LOGIN_FAILED
  ... user=<selected>`, and `YEEYEEOS_LOGIN_SUCCESS ... user=<selected>` from
  `yee-lockscreen` in login mode; `YEEYEEOS_SESSION_USER user=<name>
  uid=<uid>` and `YEEYEEOS_SESSION_END user=<name>` from `yee-login`;
  `YEEYEEOS_SESSION_START version=0.7.0 compositor=labwc shell=yee-shell
  user=<name>` from `yee-session` (root sessions write it to the console and
  kernel log; the unprivileged `yee` session cannot write those devices, so
  its start is shown by the process owners and the `yee-shell` marker);
  `YEEYEEOS_SHELL_READY version=0.7.0 compositor=labwc shell=yee-shell
  qml=loaded platform=wayland windows=3` from `yee-shell`; and
  `YEEYEEOS_LOCK_ACTIVE version=0.7.0 mode=lock compositor=labwc user=root`,
  `YEEYEEOS_LOCK_FAILED`, and `YEEYEEOS_LOCK_UNLOCKED` from the lock screen
  (written to stderr and the kernel log; errors add
  `YEEYEEOS_LOGIN_ERROR`/`YEEYEEOS_LOCK_ERROR ... reason=`).

## Trying the ISO on a Lenovo B50

1. Write `yeeyeeos-0.7.0-dev-x86_64.iso` to a USB stick or CD/DVD, or attach
   it as a CD-ROM. Boot in UEFI mode with Secure Boot off (the ISO is
   unsigned).
2. Sign in on the tty1 login screen as `root` with password `yeeyee` (the
   session picker also offers `yee` with password `yeeuser`). The desktop
   runs with software rendering, so a GPU that is not accelerated still
   draws the shell. The image has no installer, so it runs from RAM only.
3. Run the desktop checks in
   [docs/HARDWARE_TEST_KIT.md](docs/HARDWARE_TEST_KIT.md): login and lock
   screen, session picker, desktop, Settings panes, Files, wired DHCP,
   Wi-Fi scan and join, and sound.
4. Plug in a FAT32 or ext4 USB stick, press `Ctrl+Alt+F2` for the text
   console on tty2, sign in as `root` / `yeeyee`, mount the stick at
   `/mnt/usb`, and run `yee-hw-report --tone /mnt/usb`. The bundle
   (`report.md`, `hardware.json`, `logs/`) is written to the stick. The
   serial console on ttyS0 (or a USB-serial adapter) works the same way.
5. Copy the bundle into `docs/test-evidence/hardware/<date>-lenovo-b50/` and
   update [docs/HARDWARE_COMPATIBILITY.md](docs/HARDWARE_COMPATIBILITY.md)
   with what you saw.

The Lenovo B50 test is still **unverified**: no physical-machine report exists
for this ISO yet. The kit and the evidence template are ready.

## Not built yet

- YeeYee Settings limits: change controls exist for networking, audio
  (default output, default input, per-application playback streams,
  output-device picker) with a hot-plug watch, the computer name (live
  session only, root only), the time zone and language
  (`timedatectl`/`localectl`, live session only, root only; the language
  applies to new sessions), the keyboard layout (`localectl set-keymap` for
  the console keymap and `XKB_DEFAULT_LAYOUT` for labwc as root; for a
  normal user a per-user desktop layout in `~/.config/yeeyee/keyboard.conf`
  that applies to new sessions of that user, the live session keeps its
  layout), the network proxy (root: `/etc/yeeyee/proxy.conf` and
  `/etc/profile.d/yee-proxy.sh` for new login shells; normal user:
  `~/.config/yeeyee/proxy.conf`, exported by `yee-session` to new sessions
  of that user), the top-bar clock format (root:
  `/etc/yeeyee/display.conf`; normal user: `~/.config/yeeyee/display.conf`,
  which the yee shell reads before `/etc`), and the display mode and scale
  (mode chips and 100%/75% scale through `wlr-randr`, live session only, in
  the caller's own session). The Hardware pane and the other Display facts
  stay read-only; output changes reset at logout or reboot, and scales
  above 100% are not offered because the 1000-px Settings window does not
  fit a smaller logical screen. The computer name, time zone, language, and
  console keymap reset at reboot and answer "System-wide changes need the
  root account." for a normal user. Network (NetworkManager/polkit) changes
  still expect root. A normal user's proxy and keyboard layout apply to the
  next session of that user, not the live session; running programs and the
  live desktop session keep their environment. The live image has the two
  accounts `root` and `yee`.
- YeeYee Files limits: a drag moves rows onto a folder row in the same
  folder only (no drag between windows or drag copy); the search box looks
  below the open folder by name only (no content search or filters), and
  changes last for the live session.
- Wi-Fi on real wireless hardware: Scan, the join form, and joining a WPA2
  network are tested against a simulated access point (`yee-wifi-sim`) in
  QEMU, but no real Wi-Fi adapter or access point has been tested.
- YeeYee Setup, YeeYee Runtime (YYR), `.yee` packages, YeeYee Store, YeeYee
  Browser, YeeYee Defender, YeeYee AI integration into the OS.
- Bluetooth (no BlueZ service) and a user management UI: the live image has
  two fixed accounts, `root` and `yee`, chosen in the login screen's session
  picker; accounts, passwords, and `/home/yee` (owned by `yee`) live in RAM
  only, and there is no account creation or password change UI.
- Graphical installer, recovery environment, disk installation, persistence,
  YeeYeeFS management layer.
- Windows compatibility (no Wine/Proton backend yet; no compatibility claims).
- `linux-firmware-amd` (non-GPU AMD firmware, 1.5 GiB) is omitted to fit the
  build disk; add `linux-firmware` instead of the vendor list on a larger disk.
- Real hardware is untested; only QEMU/OVMF with KVM has run this ISO. The
  hardware test kit ([docs/HARDWARE_TEST_KIT.md](docs/HARDWARE_TEST_KIT.md))
  is ready for the Lenovo B50 run. Boot is UEFI-only. The ISO is not yet verified to build byte-for-byte
  identically across runs.

## Roadmap

See [docs/ROADMAP.md](docs/ROADMAP.md):

- **0.5.0 Linux Foundation** — done: build environment, bootable console ISO.
- **0.6.0 Desktop Foundation** — done in QEMU: Wayland session, first Qt 6/QML
  shell screen, Start overview, Power panel, firmware/microcode/network tools.
- **0.7.0 System Integration** — done in QEMU: labwc window management,
  layer-shell desktop shell, Start launcher, YeeYee Settings, YeeYee Files,
  hardware detection service, PipeWire audio, login manager and lock screen,
  multi-user login with a session picker (`root` and `yee`), per-user
  settings, NetworkManager with a network UI in YeeYee Settings. Real
  hardware validation of the 0.7.0 ISO is the only open 0.7.0 item.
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
