# XYLDARA OS

**XYLDARA OS** is a Linux-based desktop operating system developed by
YeeYeeDevelopment. Arch Linux is the foundation: the Linux kernel handles
hardware, memory, scheduling, and device drivers. YeeYeeDevelopment builds the
operating system experience, desktop, applications, runtime, services, and
ecosystem on top.

**Beyond the Expected.**

![XYLDARA OS primary logo](branding/xyldara-logo-primary-dark.svg)

Brand assets (original SVG): primary horizontal logo for dark and light
backgrounds, standalone geometric X emblem, monochrome logo variants, app
icon, boot splash, and wallpaper artwork in [`branding/`](branding/README.md).
The 0.7.0 image was renamed from YeeYeeOS to XYLDARA OS; old `yee-*`
commands, PAM service, config paths, and environment variables remain as
compatibility aliases (see [docs/MIGRATION.md](docs/MIGRATION.md)).

- Version: **1.0.3 Stable Release**
- Architecture: x86_64, UEFI
- Base: Arch Linux, systemd, Linux kernel 7.3
- Status: live stable ISO boots in QEMU/OVMF to an XYLDARA OS login screen
  (PAM sign-in over labwc + ext-session-lock with a session picker for the
  `root` and `xyldara` accounts), then a labwc Wayland desktop
  with the layer-shell XYLDARA OS Qt 6/QML shell, window management, a Super+L
  lock screen, a Start launcher that opens Xyldara Control and Xyldara Files
  plus Quick apps tiles for Xyldara Installer, Xyldara Browser, Terminal
  (`foot`), and Xyldara Updater,
  NetworkManager with network controls, time zone, language, keyboard
  layout, and network proxy controls in Xyldara Control, the `xyldara-hwd`
  hardware report, PipeWire audio, Xyldara Runtime (XYR) sandboxed `.xyldara`
  packages, Xyldara Store (signed repositories, install/update/remove),
  Xyldara Browser (a private Qt WebEngine browser with tracker blocking),
  Xyldara Defender (signature scan, integrity check, quarantine, and
  audit log), Xyldara AI (a local read-only OS assistant; no language
  model is bundled), Xyldara Performance (boot time, system snapshot, and
  local benchmarks), Xyldara Security (a local, read-only security audit),
  Xyldara Recovery (a recovery boot entry with a text recovery console
  and read-only recovery diagnostics), and Xyldara Installer (a 0.1 preview
  that installs the live system to a blank whole disk, with a Qt Quick
  window and a CLI).

![XYLDARA OS 1.0.0 login screen](docs/screenshots/xyldara-login-1.0.0.png)

![XYLDARA OS login screen with the xyldara account selected](docs/screenshots/xyldara-login-xyldara-1.0.0.png)

![XYLDARA OS 1.0.0 desktop](docs/screenshots/xyldara-desktop-1.0.0.png)

![XYLDARA OS Start launcher](docs/screenshots/xyldara-start-panel-1.0.0.png)

![Xyldara Control window over labwc](docs/screenshots/xyldara-control-1.0.0.png)

![Xyldara Control Network pane with NetworkManager](docs/screenshots/xyldara-control-network-1.0.0.png)

![XYLDARA OS lock screen](docs/screenshots/xyldara-lockscreen-1.0.0.png)

![Xyldara Files window over labwc](docs/screenshots/xyldara-files-1.0.0.png)

![Xyldara Store window with the signed catalog](docs/screenshots/xyldara-store-1.0.0.png)

![Xyldara Browser private start page](docs/screenshots/xyldara-browser-1.0.0.png)

![Xyldara Defender window after a scan](docs/screenshots/xyldara-defender-scan-1.0.0.png)

![Xyldara AI window with read-only OS facts and offline answers](docs/screenshots/xyldara-ai-system-1.0.0.png)

![Xyldara Performance window after running the benchmarks](docs/screenshots/xyldara-perf-run-1.0.0.png)

![Xyldara Security window after an audit](docs/screenshots/xyldara-security-run-1.0.0.png)

![Xyldara Recovery console on tty1](docs/screenshots/xyldara-recovery-console-1.0.0.png)

![Xyldara Recovery console diagnostics](docs/screenshots/xyldara-recovery-diagnostics-1.0.0.png)

![Xyldara Installer window with the target disk](docs/screenshots/xyldara-installer-1.0.0.png)

![Xyldara Installer confirmation dialog](docs/screenshots/xyldara-installer-confirm-1.0.0.png)

![Xyldara Installer window after the install](docs/screenshots/xyldara-installer-done-1.0.0.png)

![XYLDARA OS installed login screen booted from the target disk](docs/screenshots/xyldara-installed-login-1.0.0.png)

![XYR Sample app running in the Xyldara Runtime sandbox](docs/screenshots/xyldara-xyr-sample-1.0.0.png)

![XYR Sample app running in the sandbox on the xyldara desktop](docs/screenshots/xyldara-xyr-sample-xyldara-1.0.0.png)

## What works today (1.0.3)

- **Login manager and lock screen (`xyldara-login`, `xyldara-lockscreen`)**:
  - `/usr/local/bin/xyldara-login` runs on tty1 from `/root/.bash_profile`. It
    starts a private labwc compositor with `/etc/xyldara-login/labwc/rc.xml` (no
    autostart, so no desktop process starts before sign-in) and runs
    `xyldara-lockscreen --login` as its primary client.
  - `xyldara-lockscreen` is a Wayland client for `ext-session-lock-v1`. It draws
    the login/lock UI with QPainter into wl_shm buffers (Qt offscreen
    platform) and reads the keyboard through xkbcommon. It works in two modes:
    the login greeter, and the session lock screen (no arguments).
  - **Session picker** (login mode): the login screen lists the accounts
    from `/etc/passwd` - `root` and normal users with a login shell - as
    rounded chips below the avatar (`root` selected by default). A mouse
    click on a chip selects that account and focuses the password field;
    Left/Right also switch the account. The avatar shows the initial of the
    selected account. After the xyldara session is ended (tested from the serial
    console), the login screen comes back with root selected. The lock screen
    shows the plain user name and has no picker.
  - Sign-in is checked with PAM using the service `xyldara-login`
    (`/etc/pam.d/xyldara-login`, `pam_unix`) for the selected account: a wrong
    password keeps the screen up and shows "Incorrect password. Try again.";
    the right password writes `ok` and `user=<name>` to the result file, the
    greeter exits, labwc exits, and `xyldara-login` starts `xyldara-session` as that
    account. When the session ends, tty1 returns to the login screen.
  - Live image accounts: `root` with password `xyldara`, and `xyldara` (uid 1000,
    home `/home/xyldara`, bash, groups `seat`, `audio`, `video`, `input`,
    `render`) with password `xyldarauser`. The passwords differ, so the test
    proves PAM checks the selected account: `xyldara` is rejected for `xyldara`.
    The login screen shows both as a "Stable live image" hint on
    the live ISO (the lock screen does not); an installed system shows
    "Installed system · sign in with your account" because the installer
    creates a real user and locks root (the installed login picker hides a
    locked root). The accounts live in RAM only on the live ISO; there is no
    user management UI and no password change.
  - Session per account: `root` runs `xyldara-session` in the tty1 logind
    session. `xyldara` runs through `runuser -l xyldara` with its own runtime
    directory `/run/user/1000` (mode 0700), a private session D-Bus started by
    `xyldara-session`, and `seatd` (`seatd.service` enabled at boot, socket
    `/run/seatd.sock` root:seat) to open the DRM and input devices, because
    the tty1 logind session belongs to root. The xyldara desktop renders the same
    shell and wallpaper as root. Settings as `xyldara` saves the top-bar clock,
    keyboard layout, and proxy under `~/.config/xyldara` (they apply to new
    sessions of that user); audio and display controls act on xyldara's own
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
  renderer. Applications open as normal windows with Xyldara titlebars (theme
  in `/usr/share/themes/Xyldara/openbox-3`). labwc defaults give drag, resize,
  minimize, maximize, **Alt+Tab**, **Alt+F4**, **Super+A**, snap-to-edge, and
  four virtual desktops. Dragging a window by its titlebar to the left or
  right edge snaps it to that half of the desktop area between the top bar
  and the dock, dragging it to a corner snaps it to that quarter, and
  dragging it to the top edge maximizes it; dragging a window corner resizes
  width and height together. The automated test checks these with the mouse.
  The serial console ttyS0 stays a root shell.
- **XYLDARA OS shell (`xyldara-shell`)**: a Qt 6 / QML shell from `linux/shell/`
  built on Qt LayerShellQt. It uses three wlr-layer-shell surfaces:
  - **desktop** (background layer): grid backdrop, red accent glow, greeting;
  - **top bar** (top layer, 52 px): brand, version, Wayland chip, live clock
    and date. The clock re-reads `/etc/xyldara/display.conf` every second:
    24-hour (default) or 12-hour time, with optional seconds;
  - **dock** (bottom layer surface, 680 px wide): **Start**, Settings, Files,
    and Power buttons. It expands upward while a panel is open.
  - **Start launcher**: F10 or **Super+Space** toggles it; the dock takes
    keyboard focus while it is open. Up/Down selects, **Enter** opens Xyldara
    Settings or Xyldara Files, **Esc** closes. A search box below the rows
    filters them as you type: **Enter** opens the match and **Esc** clears
    the text first, then closes the launcher. Mouse clicks on the launcher
    rows and on the dock Start, Settings, and Files buttons open the apps
    and are exercised by the test.
  - **Power panel**: Restart and Power off call `systemctl reboot` /
    `systemctl poweroff`; **Lock** starts `xyldara-lockscreen`. The automated test
    clicks Power in the dock and, with the mouse, **Lock**, **Restart**, and
    **Power off** in the panel. After **Restart** the guest reboots, boots
    the live ISO again, and a second sign-in through the login screen returns
    to the desktop. After **Power off** the VM shuts down cleanly in 3.9 s
    (QEMU exit code 0, serial shows the systemd power-off sequence and
    `reboot: Power down`).
- **labwc shortcuts** (`/etc/xdg/labwc/rc.xml`): F10 / Super+Space toggle the
  Start launcher; **Super+Return** opens Xyldara Control; **Super+E** opens
  Xyldara Files; **Super+L** locks the session; **Ctrl+Super+Left/Right** switch
  virtual desktops; the XF86 audio keys call `wpctl` for volume and mute.
- **Xyldara Control (`xyldara-control`)**: a 1000x560 window with System,
  Hardware, Network, Audio, and Display panes. Up/Down (or Left/Right) switch
  panes; F5 or **Refresh** re-reads live data. Every value comes from the live
  system: the `xyldara-hwd --json` report, running processes, the Qt screen and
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
  **Apply**/**Clear** buttons (saves `/etc/xyldara/proxy.conf` and exports
  `http_proxy`/`https_proxy` for new login shells through
  `/etc/profile.d/xyldara-proxy.sh`); the other System and Hardware values are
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
  `/etc/xyldara/display.conf` (`24-hour clock: On/Off`, `Seconds: On/Off`).
  The same backend also exposes
  `xyldara-control --network-json`, `xyldara-control --network-action
  <scan|join|connect|disconnect|wifi-on|wifi-off> [args]`, `xyldara-control
  --audio-json` (with the output devices, the input, and the playback
  streams), `xyldara-control --audio-action
  <volume-up|volume-down|toggle-mute|set-default|input-volume-up|input-volume-down|toggle-input-mute|stream-volume-up|stream-volume-down|toggle-stream-mute> [arg]`,
  `xyldara-control --system-json`, `xyldara-control --system-action
  <set-hostname|set-timezone|set-locale> [arg]`, `xyldara-control
  --display-json`, and `xyldara-control --display-action
  <set-clock24|set-seconds|set-mode|set-scale> [arg]` on the command line
  (the CLI needs the session environment for `wlr-randr`). The test clicks
  the Network pane's Disconnect, Connect, and Wi-Fi radio buttons with the
  mouse, and also checks the same actions through the CLI. Against a
  simulated Wi-Fi access point (`xyldara-wifi-sim`: `mac80211_hwsim` radios +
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
  it the default output, checked with `wpctl` and `xyldara-control
  --audio-json`), clicks the built-in output row to switch back, removes the
  null sink and checks that its row disappears without a click. It starts
  `pw-cat` playing a generated silent WAV file: the stream appears under
  **APPLICATIONS** as `pw-cat`, and clicks on **Vol -**, **Vol +**, **Mute**,
  and **Unmute** change that stream's volume and mute flag (`wpctl
  get-volume <node>`); after `pkill` the list is empty again. It then clicks
  the sidebar **System**, **Hardware**, and **Display** rows (the pane
  redraws and the red selection bar moves to the clicked row), types
  `xyldara-lab` in the **COMPUTER NAME** field, clicks **Apply** and checks the
  kernel hostname and `--system-json` (then restores `xyldara-live` through the
  CLI), clicks the **Europe/Berlin**, **America/Chicago**, and **Deutsch**
  chips in the **REGIONAL** card and checks the time zones (`timedatectl`,
  `/etc/localtime`, `date +%Z` CET and CST), the locale (`/etc/locale.conf`,
  `locale -a`), and the green messages, checks that the CLI rejects unknown
  zone and language ids, and restores UTC and C.UTF-8 through the CLI; clicks
  **Deutsch** in the **KEYBOARD** card and checks `/etc/vconsole.conf`
  (`KEYMAP=de`) and `XKB_DEFAULT_LAYOUT=de` for labwc, checks that the CLI
  rejects unknown layouts, and restores `us`; scrolls the System pane down,
  types `proxy.lab:8080` in the **NETWORK PROXY** field, clicks **Apply**
  and checks `/etc/xyldara/proxy.conf`, `/etc/profile.d/xyldara-proxy.sh`, and
  `http_proxy` in a new login shell, checks that the CLI rejects bad proxy
  values, then clicks **Clear** and checks that the files are gone and a new
  login shell has no proxy; clicks
  **Seconds** and **24-hour clock** in the Display pane,
  checking `/etc/xyldara/display.conf` and the clock pixels in the top bar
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
  `xyldara-control --network-json`, and the disconnect, reconnect, and Wi-Fi
  radio off/on actions through `xyldara-control --network-action`. For QEMU
  tests, `xyldara-wifi-sim` (only when run, never at boot) loads `mac80211_hwsim`
  with two radios, runs a WPA2-PSK access point `Xyldara-Lab` on `wlan1` with
  `hostapd`, and hands out DHCP leases with `dnsmasq`; `wlan0` stays managed
  by NetworkManager. The Settings Network pane lists only managed Ethernet
  and Wi-Fi devices.
- **Xyldara Files (`xyldara-files`)**: a 1000x560 file browser with a Places
  sidebar (Home, Root, System config, Shared data, Xyldara, Temporary), folder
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
  keeps the item in a session undo area (`~/.local/share/xyldara-files/undo`) so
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
  `xyldara-files --list PATH` prints the folder listing as JSON for scripts and
  tests.
- **Xyldara Store (`xyldara-store`)**: a 0.1 preview of the signed application
  store. It reads repository directories from
  `/etc/xyldara/store/sources.conf` (the live ISO ships
  `/usr/share/xyldara/store/repo`) and accepts an index only when its Ed25519
  signature (`index.json.sig`) verifies with a key in
  `/etc/xyldara/store/trusted/`. Before install or update it checks the
  package size and SHA-256 against the signed index and then verifies the
  package with `xyldara-xyr verify`. The live repository lists `XYR Sample`,
  `XYR Sandbox Probe`, and a signed copy of `XYR Open Probe`. CLI: `refresh`,
  `list [--json]`, `info <id> [--json]`, `install <id>`, `update [<id>]`,
  `remove <id>`, `run <id>` (through the XYR sandbox), and `build-index
  --sign` for repository authors. Installs copy the package to
  `/var/lib/xyldara/store/apps/<id>.xyldara` and record it in
  `/var/lib/xyldara/store/installed.json`; install, update, and remove need
  root. The **Xyldara Store** window (Qt Quick, 1000×560) shows the catalog
  with state badges (`Available`, `Installed`, `Update`), **Install**,
  **Update**, and **Remove** row buttons, a **Refresh** button, a green/red
  status line, and a summary bar. See [docs/STORE.md](docs/STORE.md).
- **Xyldara Browser (`xyldara-browser`)**: a 0.1 preview of a private web
  browser built on Qt WebEngine (Chromium 140). It runs an off-the-record
  profile (no history, cookies, or cache on disk), serves the built-in
  `xyldara://start`, `xyldara://privacy`, and `xyldara://about` pages, and
  blocks `http`, `https`, `ws`, and `wss` requests to tracker domains in
  `/etc/xyldara/browser/blocklist.conf` (16 domains; subdomains match). The
  window (Qt Quick, 1000×560) has **Back**, **Forward**, **Reload**, **Home**,
  an address field, **Go**, **Clear** (cookies and HTTP cache), and
  **Privacy**; Super+B opens it. CLI: `version`, `info [--json]`, and
  `check <URL>` (a headless engine check that loads a page, runs JavaScript,
  and reports blocked requests). See [docs/BROWSER.md](docs/BROWSER.md).
- **Xyldara Defender (`xyldara-defender`)**: a 0.1 preview of a local
  security tool. It verifies a signed signature database (Ed25519, 3 test
  rules: one ASCII pattern and two SHA-256 hashes) and a signed integrity
  baseline (26 key XYLDARA OS files), scans files and folders for threats,
  moves detected files into a root-only quarantine (mode 0700 folder, 0600
  stored bytes and metadata), restores or deletes quarantine entries, and
  writes an audit log (JSON Lines). The window (Qt Quick, 1000×560) has
  **Integrity check** and **Scan** buttons, a Detections list with
  **Quarantine** buttons, a Quarantine list with **Restore** buttons, and a
  green/red status line. CLI: `version`, `info [--json]`,
  `signatures [--json]`, `integrity [--json]`, `scan [--json]
  [--quarantine] <path>...`, `quarantine list|restore|delete`, and `log
  [--json] [count]`. See [docs/DEFENDER.md](docs/DEFENDER.md).
- **Xyldara AI (`xyldara-ai`)**: a 0.1 preview of the Xyldara AI OS
  integration. The ISO ships the Xyldara AI 0.2.0 Python backend (standard
  library only) at `/usr/share/xyldara/ai` with a read-only OS bridge: OS
  release, kernel, hostname, CPU, memory, root disk, uptime, session, and the
  `xyldara-hwd` hardware report summary. `xyai os status [--json]` and
  `xyai os ask [--json] <question>` answer OS facts, time, arithmetic, text
  counts, and capability questions offline with read-only tools
  (`calculate`, `count_text`, `get_current_time`, `get_os_status`,
  `get_system_info`); the integration always runs local-only and never uses
  the cloud. No language model is bundled: free-form questions get an honest
  "No local language model is installed" reply, and a local GGUF model plus
  `llama-server` under `/var/lib/xyldara/ai` (or `XYLDARA_AI_CACHE_DIR`)
  enables free-form answers. The **Xyldara AI** window (Qt Quick, 1000×560)
  shows read-only OS facts, quick prompts (`System info`, `What time is it?`,
  `17 * 23`, `What can you do?`), an input field, and **Ask**, with a
  green/red status line. CLI: `xyldara-ai version`, `info [--json]`,
  `status [--json]`, `ask [--json] <question>`. See [docs/AI.md](docs/AI.md).
- **Xyldara Performance (`xyldara-perf`)**: a 0.2 preview of the performance
  testing item. It reads the boot breakdown from `systemd-analyze` (kernel,
  userspace, total, graphical target, slowest services), a system snapshot
  (CPU, cores, load, memory, uptime), and runs eight local benchmarks (CPU
  integer and float, memory copy, tmpfs write and read, ISO image read,
  process spawn, app start) against low QEMU sanity thresholds. Every
  benchmark run (`bench` or the window **Run benchmarks**) appends one line
  to the benchmark history `/var/lib/xyldara/performance/history.jsonl`
  (last 200 runs). The window (Qt Quick, 1000×560) shows boot, system, and
  history rows (HISTORY `N recorded`, LAST RUN), benchmark rows with
  OK/FAIL badges, and a **Run benchmarks** button, with a green/red status
  line. CLI: `xyldara-perf version`, `info [--json]`, `bench [--json]
  [--no-save]`, `report [--json]`, `history [--json] [--limit N]
  [--clear]`. See [docs/PERFORMANCE.md](docs/PERFORMANCE.md).
- **Xyldara Security (`xyldara-security`)**: a 0.2 preview of the security
  testing item. It is a local audit of 14 read-only checks in five groups:
  accounts (root password hash, empty passwords, UID 0 accounts,
  `/etc/shadow` permissions, `xyldara` group memberships), files (no
  world-writable files in system paths, safe SUID/SGID binaries, private
  `/home/xyldara`), trusted signing keys (root-owned, read-only,
  public-only), kernel hardening (ASLR, `dmesg_restrict`, `kptr_restrict`),
  and network exposure (no unexpected TCP listeners, no SSH server). On an
  installed system the audit reads `/etc/xyldara/install.json` and checks the
  locked root, the chosen user in `wheel`, and the chosen user's private
  home directory instead of the live preview policy. A daily
  systemd timer (`xyldara-security-audit.timer`, oneshot service
  `xyldara-security-audit.service`) runs the audit with `--source scheduled`,
  and every audit run (CLI, window, or timer) appends one line to the audit
  history `/var/lib/xyldara/security/history.jsonl` (last 200 runs). The
  window (Qt Quick, 1000×560) shows system facts, the audit summary, the
  schedule and history (SCHEDULE, HISTORY, LAST AUDIT), 14 check rows with
  PASS/FAIL badges, and a **Run audit** button, with a green/red status
  line. CLI: `xyldara-security version`, `info [--json]`, `audit [--json]
  [--no-save] [--source cli|scheduled]`, `report [--json]`, `history
  [--json] [--limit N] [--clear]`. See [docs/SECURITY.md](docs/SECURITY.md).
- **Xyldara Installer (`xyldara-installer`)**: a 0.1 preview of the graphical
  installer. It installs the running live system to a blank whole disk of at
  least 8 GiB and erases that disk. Thirteen steps: validate, wipe, write a
  GPT (512 MiB EFI System partition `XYLDARA_ESP` as FAT32, the rest as ext4
  `xyldara-root`), format, mount under `/run/xyldara-installer/target`, copy
  `/run/archiso/airootfs`, configure (hostname `xyldara`, new machine-id,
  `/etc/fstab` by UUID, installed motd, archiso hook config removed), create
  the real user account (chosen name and password, uid 1000, groups `wheel`,
  `seat`, `audio`, `video`, `input`, `render`, `sudo` through wheel, preview
  account `xyldara` removed, root locked), build a new initramfs in the
  target with `mkinitcpio`, install systemd-boot with the kernel, initramfs,
  and the `XYLDARA OS 1.0.0 (installed)` entry, write
  `/etc/xyldara/install.json`, sync and unmount. The Qt Quick window
  (1000×560) shows the live system facts, the install plan, up to 3 disks,
  and the 13 steps; **Install XYLDARA OS** opens a confirmation overlay with
  user name, password, and confirm password fields (**Cancel** writes nothing,
  **Erase and install** runs the install). CLI:
  `xyldara-installer version`, `help`, `info [--json]`, `disks [--json]`,
  `plan [--disk DEV] [--json]`, `install --disk DEV --confirm-erase DEV
  --user NAME --password PASS [--json]`; exit codes 0 ok, 2 usage, 3
  operation failed. Mounted disks, the live boot medium, partitions, small
  disks, invalid credentials, and non-root installs are refused before any
  write. The installed system boots from the disk alone with systemd-boot
  and the ext4 root by UUID. See [docs/INSTALLER.md](docs/INSTALLER.md).
- **Xyldara Updater (`xyldara-updater`)**: a 0.1 preview of the whole-OS
  updater for installed systems. It reads a signed update index
  (`index.json` + Ed25519 `index.json.sig`, default from the GitHub `updates`
  branch), checks it with the trusted key
  `/etc/xyldara/updater/trusted/xyldara-updates.pem`, downloads the release
  ISO, checks its size and SHA-256 against the signed index, unpacks the new
  root filesystem, copies it over `/` while keeping accounts, home, fstab,
  machine-id, and user settings, regenerates the initramfs, and updates
  systemd-boot, the kernel, and the boot entry on the ESP. The window
  (Qt Quick, 1000×560) shows this system, the newest release, **Check for
  updates**, and **Install update**. CLI: `xyldara-updater version`, `help`,
  `status [--json]`, `check`, `download`, `install --confirm [--reinstall]
  [--iso FILE]`; `install` needs root and an installed system (refused on the
  live ISO). See [docs/UPDATER.md](docs/UPDATER.md).
- **Xyldara Recovery (`xyldara-recovery`)**: a 0.1 preview of the recovery
  environment. The ISO has a second systemd-boot entry `XYLDARA OS Recovery
  0.1 (UEFI)` (`02-xyldara-recovery.conf`, boot parameter
  `xyldara.recovery=1`). In recovery mode tty1 runs a text recovery console
  (`xyldara-recovery console`) instead of the login manager and desktop;
  the serial console stays a root shell. The read-only diagnostics cover
  10 checks in four groups: system (boot mode, live root overlay,
  available memory), files (13 components, 4 desktop/login config files,
  trusted keys), integrity (Defender database, Defender 29-file baseline
  verified), and config (security sysctl baseline, 3 enabled network
  units). CLI: `xyldara-recovery version`, `info [--json]`,
  `diagnose [--json]`, `report [--json]`, `export <dir>`, `console`.
  See [docs/RECOVERY.md](docs/RECOVERY.md).
- **Hardware detection (`xyldara-hwd`)**: a Qt 6 Core tool and enabled oneshot
  service (`xyldara-hwd.service`) that writes `/run/xyldara/hardware.json`. It
  reports system identity, CPU, memory, GPUs, storage, network PCI devices and
  interfaces, audio PCI devices and ALSA cards, and firmware/microcode state.
  It does not install or load drivers. A real-hardware test kit is included:
  on tty2 (`Ctrl+Alt+F2`) or the serial console, `xyldara-hw-report --tone
  /mnt/usb` collects `xyldara-hwd`, network, audio, and rendering facts into a
  report bundle (`report.md`, `hardware.json`, `logs/`) and plays a 2 s test
  tone. See [docs/HARDWARE_TEST_KIT.md](docs/HARDWARE_TEST_KIT.md).
- **Audio (PipeWire)**: `pipewire` 1.6, `pipewire-pulse`, `pipewire-alsa`, and
  `wireplumber` 0.5 are in the image. `xyldara-session` starts `pipewire` directly
  and waits for its socket before starting `wireplumber` (the Arch user units
  skip root; starting both at once made WirePlumber exit early). In a manual
  session `wpctl status` listed the emulated HDA sink (`Built-in Audio Analog
  Stereo`) and its default source. The Xyldara Control **Audio** pane lists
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
    described above. Wi-Fi can be joined from Xyldara Control → Network or
    from a console with `nmcli device wifi connect "<SSID>" password "..."`.
- **Linux foundation**: Linux 7.3.11, UEFI systemd-boot, squashfs live root
  (zstd), `/etc/os-release` 1.0.0, hostname `xyldara-live`,
  `xyldara-release.service`, `xyldara-welcome` banner, `xyldara-session`; tty1 runs
  `xyldara-login` (login screen → desktop session), ttyS0 auto-logs in root, and
  tty2 (`Ctrl+Alt+F2`) has a text login for the hardware test kit command.
- **QEMU/OVMF boot and desktop test**: `tests/test-iso-boot.py` passes **97/97**
  checks in 1546.3 s with KVM: boot + serial shell, os-release/kernel/tools,
  firmware/microcode/NetworkManager/resolved/login tools, `xyldara-hwd --json`,
  `xyldara-files --list`, XYR 0.1 package verification (signed, unsigned,
  tampered payload and manifest), XYR sandbox isolation and permissions, the
  sandboxed Qt Quick sample window, XYR as the non-root `xyldara` user (uid
  1000 in the sandbox, storage directory owned by `xyldara`), the sandboxed
  sample window on the `xyldara` desktop session, XYR package authoring with
  `keygen` and `pack` (signed and unsigned packages, rejected unsafe source
  trees, trusted-key check), Xyldara Store 0.1 (signed live repository plus a
  temporary signed repository, text and JSON catalog, non-root refusal,
  install/update/remove with sandboxed runs, tampered index and package
  rejection, untrusted package signature rejection, and root cleanup; the
  Store window lists the catalog and installs, refreshes, and removes the
  probe package with mouse clicks, then Alt+F4 returns to the desktop),
  Xyldara Browser 0.1 (headless `check` of the built-in pages, page
  JavaScript, and tracker blocking; the browser window loads a tracker page,
  opens the start, privacy, and about pages, navigates with Home, Back,
  Forward, the address bar, and Clear, and closes with Alt+F4),
  Xyldara Defender 0.1 (signed signature database and integrity baseline,
  clean and bad scans, non-root quarantine refusal, quarantine/restore/delete
  with file modes, tamper detection, audit log, and the window scan,
  quarantine, restore, and integrity check with mouse clicks), Xyldara AI OS
  integration 0.1 (offline CLI answers for math, time, OS facts, text
  counts, capability limits, and honest no-model fallback, plus non-root
  answers; the AI window shows read-only OS facts, answers quick prompts,
  gives the no-model reply to typed free-form input, and closes with Alt+F4),
  Xyldara Performance 0.2 (CLI: boot breakdown, system snapshot, 8 local
  benchmarks within thresholds, non-root report, clean /tmp, usage errors;
  window: boot, system, and history rows, **Run benchmarks** fills the rows
  with OK badges, Alt+F4; history: window and CLI bench save entries,
  history lists newest first, `--limit 1`, text listing, `bench --no-save`,
  non-root bench not saved, `info` history fields, `history --clear`, usage
  errors), Xyldara Security 0.2 (CLI: version, JSON info, 14
  security checks all pass, text report, non-root report with 2 shadow
  failures, usage errors; scheduled audit: timer enabled and active, oneshot
  service start logs REPORT and HISTORY_SAVED, history save/list/limit/clear,
  `audit --no-save`, non-root audit not saved, `info` schedule fields; window:
  system facts, schedule and history rows, 14 check rows, **Run audit** fills
  PASS badges and updates the history rows, Alt+F4), Xyldara Recovery 0.1 (CLI: version, JSON info,
  10 checks pass in normal mode, text report, export, non-root diagnose,
  usage errors; recovery boot: systemd-boot one-shot entry, xyldara.recovery=1,
  tty1 recovery console, no desktop, choice 2 + Enter, power off), Xyldara
  Installer 0.1 (CLI: info/disks/plan, GPT plan, read-only and credential
  refusals; window: target disk list, Install → account dialog → Cancel /
  typed user and password / Erase and install, 13/13 steps, report and
  on-disk checks, Alt+F4; installed boot: the target disk alone with fresh
  OVMF variables, ext4 root by UUID, systemd-boot, created user with sudo and
  root locked, preview account gone, 14/14 security checks with the installed
  account policy, login screen with only the new account,
  services, clean power-off), login screen
  (labwc + ext-session-lock, PAM, session
  picker with `root` and `xyldara`), typing ignored while the field is unfocused,
  wrong password rejected, clicking the `xyldara` chip and xyldara's password starting
  the desktop as `xyldara` (root's password rejected for xyldara; labwc, xyldara-shell,
  PipeWire and WirePlumber owned by `xyldara`), per-user Settings as `xyldara` (clock
  format, keyboard layout, and proxy saved under `/home/xyldara/.config/xyldara`
  with `/etc` unchanged; the xyldara shell shows the 12-hour clock; audio and
  display from xyldara's own session; system-wide changes refused), a second xyldara
  sign-in applying the per-user proxy environment, user labwc keyboard
  layout, and 12-hour clock (ending the xyldara session returns to the login
  screen each time), clicking the `root` chip and signing in as `root` starts
  `xyldara-session`, labwc + layer-shell `xyldara-shell` on Wayland, PipeWire + WirePlumber, NetworkManager wired DHCP,
  disconnect/reconnect + Wi-Fi radio actions, rendered 1280x800 desktop, F10
  Start launcher, typing `fil` in the launcher search box (the rows filter to
  Xyldara Files) and Enter opening it, Enter in the launcher opening Xyldara
  Settings, switching to the Network pane, mouse clicks on Disconnect/Connect
  and the Wi-Fi radio button, Alt+F4 closing it back to the desktop, Super+E
  opening Xyldara Files, Super+L lock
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
  width and height together, dock Files, Xyldara Files operations on a lab folder under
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
  `/etc/xyldara/display.conf` and in the top-bar clock pixels), the Display
  **SCREEN** card's **1024 × 768** chip, **1280 × 800** chip, **75%**, and
  **100%** buttons (checked with `wlr-randr`, the screendump sizes, and the
  green messages), a mouse click
  on **Refresh** (an out-of-band `wpctl` volume change appears in the Audio pane after the
  click and the "Updated" time changes), the **F5** key doing the same
  refresh in Settings (the pane matches the Refresh-button result except the
  time text), the hardware test kit (`getty@tty2.service` active;
  `xyldara-hw-report --tone` writes `report.md`, `hardware.json`, and `logs/`,
  read back and checked from the serial shell), a mouse click on the Power
  panel's **Restart** button (the VM reboots, boots the ISO again, and a
  second mouse sign-in returns to the desktop), and finally a mouse click on
  the Power panel's
  Power off button, after which the VM shuts down cleanly (QEMU exit code 0,
  `reboot: Power down`).
  Evidence: [results JSON](docs/test-evidence/linux-iso-boot-1.0.0.json),
  [serial log](docs/test-evidence/linux-iso-boot-1.0.0-serial.log).
- **QEMU hardware profile matrix**: `tests/test-hw-matrix.py` boots the ISO
  in 8 QEMU hardware profiles and passes **8/8** in 480.98 s with QEMU
  8.2.2: q35 and i440FX (`pc`) chipsets, 1024/1536/2048 MiB memory, 1 and 2
  vCPUs, SATA and virtio-scsi CD-ROM, virtio and std VGA (`bochs-drm`),
  virtio-net and Intel e1000 NICs, and TCG software emulation without KVM.
  Each profile checks the boot marker, serial shell, `xyldara-hwd --json`
  facts (DMI product, CPU cores, memory, GPU, storage, network, audio,
  microcode), DHCP, the login screen on tty1 (screendump), no failed units,
  and a clean power-off. Evidence:
  [hardware matrix JSON](docs/test-evidence/hardware-qemu-matrix-1.0.0.json).
  See [docs/HARDWARE_MATRIX.md](docs/HARDWARE_MATRIX.md).
- **Xyldara Runtime (XYR) 0.1 preview** ([docs/XYR.md](docs/XYR.md)):
  - `xyldara-xyr` verifies `.xyldara` packages (tar with `xyldara.json`,
    `files.sha256`, optional Ed25519 `manifest.sig`, and `app/`) and runs
    them in a `bubblewrap` sandbox. `info` and `verify` show or check a
    package; `run` starts the entry point with `--unshare-all`, a cleared
    environment, read-only `/usr`, a read-only payload at `/app`, private
    `/proc`, `/dev`, `/tmp`, and `/home/app`, and only the permissions the
    manifest lists: `graphics` (Wayland socket at `/run/xyr/wayland-0`),
    `network` (`--share-net`), and `storage` (persistent
    `~/.local/share/xyldara/data/<id>` bound as `$HOME`, mode 0700).
  - Signatures are checked with `openssl pkeyutl` against
    `/etc/xyldara/xyr/trusted/*.pem`; the ISO build signs the sample
    packages with a per-build ephemeral Ed25519 key (`xyldara-live.pem` is
    the only key in the image). Unsigned packages need `--allow-unsigned`;
    tampered payloads (exit 3) and tampered or bad signatures (exit 4) are
    always rejected.
  - The ISO ships `/usr/share/xyldara/apps/xyldara-xyr-sample.xyldara`
    (signed Qt Quick sample, `graphics`), `xyldara-xyr-probe.xyldara`
    (signed console probe, no permissions), and `xyldara-xyr-probe-open.xyldara`
    (unsigned console probe, `network` and `storage`). The QEMU test verifies
    the packages, the no-permission isolation (blocked `/etc/shadow`,
    hostname, host home, `/usr` and `/app` writes, `lo` only, no host
    processes or Wayland socket), the granted network and storage
    permissions, and runs the sample as a labwc window on the desktop.
  - Runs without root too: the same checks run as the non-root `xyldara`
    account (uid 1000 inside the bubblewrap user namespace). Its storage
    directory is `/home/xyldara/.local/share/xyldara/data/<id>` (owned
    `xyldara:xyldara`, mode 0700), and the sample runs on the `xyldara`
    desktop session as a xyldara-owned window through the
    `/run/user/1000/wayland-0` socket.
  - Authoring: `xyldara-xyr keygen <private.pem>` makes an Ed25519 key pair
    for local signing, and `xyldara-xyr pack --id ID --name NAME --version V
    --entry app/... [--permissions graphics,network,storage] [--sign
    key.pem] [--out FILE] <source-dir>` builds a package from
    `<source-dir>/app` with the same checks as `verify`. A package signed
    with a key whose public half is copied to `/etc/xyldara/xyr/trusted/`
    verifies as trusted. Both commands work as root and as `xyldara`.
  - Limits: preview only; no permission prompt UI, no revocation or key
    rotation, no fine-grained filesystem/network filtering, and no Windows
    compatibility layer. The Store is a separate 0.1 preview (below).
- **Xyldara Store 0.1 preview** ([docs/STORE.md](docs/STORE.md)):
  - `xyldara-store` reads repository directories from
    `/etc/xyldara/store/sources.conf` (default
    `/usr/share/xyldara/store/repo`) and verifies each `index.json` with
    Ed25519 `index.json.sig` against public keys in
    `/etc/xyldara/store/trusted/`. Before install or update it checks the
    package size and SHA-256 against the signed index and then verifies the
    package itself with `xyldara-xyr verify`. Installed packages are copied
    to `/var/lib/xyldara/store/apps/<id>.xyldara` and recorded in
    `/var/lib/xyldara/store/installed.json`. Installs, updates, and removals
    need root; `refresh`/`list`/`info`/`run`/`build-index` work as a normal
    user.
  - CLI: `version`, `refresh`, `list [--json]`, `info <id> [--json]`,
    `install <id>`, `update [<id>]`, `remove <id>`, `run <id> [-- args]`, and
    `build-index [--sign KEY.pem] [--name NAME] <repo-dir>` (verifies every
    `.xyldara` package, keeps the highest version per id, writes `index.json`,
    and signs it). Markers `XYR_STORE_*`; exit codes 2 usage, 3 invalid
    repository/index or package mismatch, 4 untrusted signature, 5 operation
    failed.
  - The ISO's live repository (`XYLDARA OS Live Repository`, index signed by
    the build's ephemeral key, trusted as `xyldara-live.pem`) ships `XYR
    Sample` (`graphics`), `XYR Sandbox Probe` (no permissions), and a signed
    copy of `XYR Open Probe` (`network`, `storage`); `build-xyr-packages.sh`
    builds the packages, index, trusted key, and `sources.conf`.
  - The Store window (Qt Quick, 1000×560, labwc) shows the catalog with
    state badges and Install/Update/Remove buttons, a Refresh button, a
    status line, and a summary bar. Tested in QEMU: the window opens on the
    root desktop, row 0 Install installs `org.xyldara.xyr-probe` (checked
    with `xyldara-store list` and a sandboxed `xyldara-store run`), Refresh
    reloads the catalog, row 0 Remove removes it, and Alt+F4 returns to the
    desktop. Screenshots: `docs/screenshots/xyldara-store-1.0.0.png`,
    `xyldara-store-installed-1.0.0.png`,
    `xyldara-store-refreshed-1.0.0.png`, `xyldara-store-removed-1.0.0.png`.
  - Limits: local repository directories only (no remote transport or
    download UI), RAM-only installs on the live ISO, no launcher row yet, no
    dependencies or rollback, no key rotation or revocation list, and no
    permission prompt UI; see [docs/STORE.md](docs/STORE.md).

## Repository layout

```
linux/archiso/profile/   archiso profile: packages, branding, boot config, live overlay
linux/shell/             xyldara-shell: layer-shell desktop, top bar, dock, Start launcher
linux/settings/          xyldara-control: Xyldara Control window, NetworkManager backend, CLI
linux/files/             xyldara-files: Xyldara Files browser, file operations, and --list backend
linux/store/             xyldara-store: Xyldara Store (signed repositories, catalog, install/update/remove, window)
linux/browser/           xyldara-browser: Xyldara Browser (Qt WebEngine private browser, tracker blocklist, window)
linux/defender/          xyldara-defender: Xyldara Defender (signature scan, integrity check, quarantine, audit log, window)
linux/ai/                xyldara-ai: Xyldara AI OS integration (Qt Quick window; CLI wrapper for the Python backend)
linux/perf/              xyldara-perf: Xyldara Performance (boot breakdown, system snapshot, local benchmarks, window)
linux/security/          xyldara-security: Xyldara Security (read-only audit: accounts, files, keys, kernel, network, window)
linux/recovery/          xyldara-recovery: Xyldara Recovery (recovery boot entry, tty1 text console, read-only diagnostics)
linux/installer/         xyldara-installer: Xyldara Installer (Qt Quick window, CLI, 12-step install to a blank disk)
linux/updater/           xyldara-updater: Xyldara Updater (whole-OS updates from a signed GitHub update repository)
linux/hwd/               xyldara-hwd: hardware detection tool and --json report
linux/login/             xyldara-lockscreen: login greeter and session lock screen (Wayland client)
linux/xyr/               xyldara-xyr: Xyldara Runtime (XYR) package verifier and bubblewrap sandbox
linux/xyr-sample/        xyldara-xyr-sample: Qt Quick sample .xyldara application
linux/scripts/           setup-arch-env.sh (Arch + Qt 6 toolchain), build-iso.sh (ISO builder),
                         build-xyr-packages.sh (packs and signs the sample .xyldara packages),
                         publish-update-index.py (builds and signs the whole-OS update index)
tests/test-iso-boot.py   QEMU/OVMF boot + desktop test for the ISO
docs/                    architecture, migration, roadmap, build, branding, licensing, hardware, evidence
XyldaraAI/                Xyldara AI 0.2.0 backend (installed at /usr/share/xyldara/ai; os_integration.py is the OS 0.1 preview)
```

## Quick start

```sh
# 1. Prepare the Arch build environment (network required the first time)
linux/scripts/setup-arch-env.sh

# 2. Build the live stable ISO (about 5-7 minutes with a warm package cache)
linux/scripts/build-iso.sh
# -> build/iso-out/xyldaraos-1.0.3-x86_64.iso (+ .sha256)

# 3. Boot and desktop-test it in QEMU/OVMF
source ~/toolchain/env.sh   # provides qemu-system-x86_64 and OVMF_DIR here
python3 tests/test-iso-boot.py --iso build/iso-out/xyldaraos-1.0.3-x86_64.iso
```

The same commands work on a normal Linux host with `qemu-system-x86_64`, OVMF,
`curl`, `tar`, `zstd`, and `python3`; root is not required.

## Live image at a glance

- UEFI El Torito ISO (about 1.27 GiB) with an attached FAT EFI system
  partition, systemd-boot, Linux 7.3.11, squashfs live root.
- tty1 starts `xyldara-login`: labwc + the `xyldara-lockscreen` login screen with
  the session picker (`root` and `xyldara`). Sign in as `root` / `xyldara` or
  `xyldara` / `xyldarauser` (PAM service `xyldara-login`); then `xyldara-session` starts
  PipeWire/WirePlumber and `labwc` → `xyldara-shell` (1280x800 in QEMU) as that
  account. ttyS0 gives a root shell with the `xyldara-welcome` banner.
- Kernel command line: `archisobasedir=xyldara archisosearchuuid=... console=tty0 console=ttyS0,115200 systemd.firstboot=0`.
- Markers: `XYLDARA_LINUX_BOOT_OK version=1.0.0 ... desktop=wayland-qt6`
  from `xyldara-release.service`; `XYLDARA_LOGIN_READY version=1.0.0 mode=login
  compositor=labwc user=root accounts=root,xyldara image=live` (`image=installed`
  on an installed system), `XYLDARA_LOGIN_FAILED
  ... user=<selected>`, and `XYLDARA_LOGIN_SUCCESS ... user=<selected>` from
  `xyldara-lockscreen` in login mode; `XYLDARA_SESSION_USER user=<name>
  uid=<uid>` and `XYLDARA_SESSION_END user=<name>` from `xyldara-login`;
  `XYLDARA_SESSION_START version=1.0.0 compositor=labwc shell=xyldara-shell
  user=<name>` from `xyldara-session` (root sessions write it to the console and
  kernel log; the unprivileged `xyldara` session cannot write those devices, so
  its start is shown by the process owners and the `xyldara-shell` marker);
  `XYLDARA_SHELL_READY version=1.0.0 compositor=labwc shell=xyldara-shell
  qml=loaded platform=wayland windows=3` from `xyldara-shell`; and
  `XYLDARA_LOCK_ACTIVE version=1.0.0 mode=lock compositor=labwc user=root`,
  `XYLDARA_LOCK_FAILED`, and `XYLDARA_LOCK_UNLOCKED` from the lock screen
  (written to stderr and the kernel log; errors add
  `XYLDARA_LOGIN_ERROR`/`XYLDARA_LOCK_ERROR ... reason=`).

## Trying the ISO on a Lenovo B50

1. Write `xyldaraos-1.0.0-x86_64.iso` to a USB stick or CD/DVD, or attach
   it as a CD-ROM. Boot in UEFI mode with Secure Boot off (the ISO is
   unsigned).
2. Sign in on the tty1 login screen as `root` with password `xyldara` (the
   session picker also offers `xyldara` with password `xyldarauser`). The desktop
   runs with software rendering, so a GPU that is not accelerated still
   draws the shell. The live image includes Xyldara Installer 0.1
   ([docs/INSTALLER.md](docs/INSTALLER.md)); without an install it runs from
   RAM only.
3. Run the desktop checks in
   [docs/HARDWARE_TEST_KIT.md](docs/HARDWARE_TEST_KIT.md): login and lock
   screen, session picker, desktop, Settings panes, Files, wired DHCP,
   Wi-Fi scan and join, and sound.
4. Plug in a FAT32 or ext4 USB stick, press `Ctrl+Alt+F2` for the text
   console on tty2, sign in as `root` / `xyldara`, mount the stick at
   `/mnt/usb`, and run `xyldara-hw-report --tone /mnt/usb`. The bundle
   (`report.md`, `hardware.json`, `logs/`) is written to the stick. The
   serial console on ttyS0 (or a USB-serial adapter) works the same way.
5. Copy the bundle into `docs/test-evidence/hardware/<date>-lenovo-b50/` and
   update [docs/HARDWARE_COMPATIBILITY.md](docs/HARDWARE_COMPATIBILITY.md)
   with what you saw.

The Lenovo B50 test is still **unverified**: no physical-machine report exists
for this ISO yet. The kit and the evidence template are ready.

## Not built yet

- Xyldara Control limits: change controls exist for networking, audio
  (default output, default input, per-application playback streams,
  output-device picker) with a hot-plug watch, the computer name (live
  session only, root only), the time zone and language
  (`timedatectl`/`localectl`, live session only, root only; the language
  applies to new sessions), the keyboard layout (`localectl set-keymap` for
  the console keymap and `XKB_DEFAULT_LAYOUT` for labwc as root; for a
  normal user a per-user desktop layout in `~/.config/xyldara/keyboard.conf`
  that applies to new sessions of that user, the live session keeps its
  layout), the network proxy (root: `/etc/xyldara/proxy.conf` and
  `/etc/profile.d/xyldara-proxy.sh` for new login shells; normal user:
  `~/.config/xyldara/proxy.conf`, exported by `xyldara-session` to new sessions
  of that user), the top-bar clock format (root:
  `/etc/xyldara/display.conf`; normal user: `~/.config/xyldara/display.conf`,
  which the xyldara shell reads before `/etc`), and the display mode and scale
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
  accounts `root` and `xyldara`.
- Xyldara Files limits: a drag moves rows onto a folder row in the same
  folder only (no drag between windows or drag copy); the search box looks
  below the open folder by name only (no content search or filters), and
  changes last for the live session.
- Wi-Fi on real wireless hardware: Scan, the join form, and joining a WPA2
  network are tested against a simulated access point (`xyldara-wifi-sim`) in
  QEMU, but no real Wi-Fi adapter or access point has been tested.
- XYR 0.1 limits: no permission prompt UI, no revocation store or key
  rotation (the ISO build key is ephemeral per build, so packages signed by
  an older build do not verify in a newer ISO), and no fine-grained
  filesystem or network filtering. XYR sandbox
  runs are tested as root (serial console and root desktop) and as the
  non-root `xyldara` account (serial console and xyldara desktop session).
  There is no Windows compatibility backend ([docs/XYR.md](docs/XYR.md)).
- Xyldara Store 0.1 limits: repositories are local directories only (no
  HTTP transport or download UI), installs and the installed state are
  RAM-only on the live ISO, there is no Start launcher row or dock button
  yet, no dependency resolution or rollback, no key rotation or revocation
  list, and the GUI catalog does not scroll (three live packages). The CLI
  install/update/remove and trust checks are tested; the window is tested
  for install, refresh, and remove of the probe package. See
  [docs/STORE.md](docs/STORE.md).
- Xyldara Browser 0.1 limits: one window and one page at a time (no tabs,
  bookmarks, history, downloads manager, find-in-page, or password manager);
  always off-the-record (Clear removes cookies and the HTTP cache only); a
  static domain blocklist (no filter lists, URL rules, element hiding,
  per-site exceptions, or fingerprinting protection); no custom user agent,
  proxy UI, extensions, DRM, or Start launcher row (start it from a shell,
  the desktop entry, or Super+B); the Chromium sandbox is disabled in the
  root session. See [docs/BROWSER.md](docs/BROWSER.md).
- Xyldara Defender 0.1 limits: the live signature database is a 3-rule test
  set (not a malware feed) with no update service; pattern rules are plain
  ASCII substrings in files up to 4 MiB; the integrity baseline covers 26
  files, not the whole system; quarantine, log, and state live in RAM for the
  live session; quarantine changes need root; there is no firewall UI,
  real-time or scheduled scan, delete button in the window, or Start launcher
  row. See [docs/DEFENDER.md](docs/DEFENDER.md).
- Xyldara AI OS integration 0.1 limits: no language model is bundled, so
  free-form answers work only after a local GGUF model and `llama-server` are
  installed; the offline answers cover OS facts, time, arithmetic, text
  counts, capability questions, and greetings only; OS access is read-only
  (no files, app launching, commands, or settings changes); the window blocks
  while the backend runs and has no conversation history; no cloud, voice,
  memory, or Start launcher row (start it from a shell or the desktop entry).
  See [docs/AI.md](docs/AI.md).
- Xyldara Performance 0.2 limits: the thresholds are low QEMU sanity limits,
  not performance targets; the benchmark history is in RAM on the live image
  (last 200 runs, no signature or tamper protection, no trend or comparison
  output); `bench` and the window save history, `report` does not, and a
  non-root run cannot save; the boot breakdown relies on `systemd-analyze`
  and reports only kernel and userspace in the live ISO; `iso_read` reads
  at most 32 MiB of one file and the tmpfs benchmarks use RAM only; no
  real-storage or real-hardware benchmark; the window shows only the
  history total and the last result; no Start launcher row. See
  [docs/PERFORMANCE.md](docs/PERFORMANCE.md).
- Xyldara Security 0.2 limits: 14 read-only checks only (no vulnerability,
  malware, firewall, port, password-strength, or compliance scan); the checks
  report findings and do not fix them; a non-root run cannot read
  `/etc/shadow`, so two account checks fail and the audit exits 4, and it
  cannot write the history file; the file scans cover the main system paths
  only; `listening_sockets` allows systemd-resolved on ports 53 and 5355 and
  reads TCP listeners only; installed-system checks depend on the manifest
  `/etc/xyldara/install.json` written by the installer; the daily timer runs
  once a day with no catch-up
  run (`Persistent=false`), the history is in RAM on the live image, has no
  tamper protection, and keeps 200 runs; the window shows only the total, the
  last result, and the timer state; no Start launcher row. See
  [docs/SECURITY.md](docs/SECURITY.md).
- Xyldara Installer 0.1 limits: it erases the selected whole disk and writes
  only the live image's contents (no partition UI, encryption, dual boot,
  swap, or custom hostname; it creates one real user account with a chosen
  name and password, locks root, and removes the preview `xyldara` account);
  UEFI only (systemd-boot on GPT); the
  window lists up to 3 disks and blocks while the install runs; ext4 root
  and FAT32 ESP only; the Defender integrity baseline is unchanged at 29
  files (the installer is not in it); no Start launcher row; tested only in
  QEMU/OVMF with an 8 GiB virtio target disk (the installed system is
  checked for boot, services, login screen, and power-off; the full desktop
  interaction test runs on the live ISO only); real disks and real firmware
  are not tested. See [docs/INSTALLER.md](docs/INSTALLER.md).
- Xyldara Recovery 0.1 limits: read-only diagnostics and a text recovery
  console only (no installer, disk repair, backup, or restore); 10 fixed
  checks; the recovery boot entry is selected in QEMU with the systemd-boot
  one-shot mechanism; manual boot-menu selection on real hardware and a
  non-root console are not tested; no graphical window or Start launcher
  row. See [docs/RECOVERY.md](docs/RECOVERY.md).
- Hardware compatibility limits: the QEMU hardware profile matrix covers
  boot, login screen, and clean power-off for 8 emulated QEMU profiles
  only; real hardware (Lenovo B50 and other laptops) is **not tested**;
  legacy BIOS boot, physical GPUs, Wi-Fi, and sound hardware are not
  tested; the full desktop interaction test runs only on the baseline
  q35/1536 MiB/2 vCPU profile. See
  [docs/HARDWARE_MATRIX.md](docs/HARDWARE_MATRIX.md).
- Xyldara Setup is not started.
- Bluetooth (no BlueZ service) and a user management UI: the live image has
  two fixed accounts, `root` and `xyldara`, chosen in the login screen's session
  picker; accounts, passwords, and `/home/xyldara` (owned by `xyldara`) live in RAM
  only, and there is no account creation or password change UI.
- Persistence on the live image and the XyldaraFS management layer. Disk
  installation is a 0.1 preview (Xyldara Installer, see above).
- Windows compatibility (no Wine/Proton backend yet; no compatibility claims).
- `linux-firmware-amd` (non-GPU AMD firmware, 1.5 GiB) is omitted to fit the
  build disk; add `linux-firmware` instead of the vendor list on a larger disk.
- Real hardware is untested; only QEMU/OVMF has run this ISO (KVM and TCG,
  8 hardware profiles; see [docs/HARDWARE_MATRIX.md](docs/HARDWARE_MATRIX.md)).
  The hardware test kit ([docs/HARDWARE_TEST_KIT.md](docs/HARDWARE_TEST_KIT.md))
  is ready for the Lenovo B50 run. Boot is UEFI-only. The ISO is not yet verified to build byte-for-byte
  identically across runs.

## Roadmap

See [docs/ROADMAP.md](docs/ROADMAP.md):

- **0.5.0 Linux Foundation** — done: build environment, bootable console ISO.
- **0.6.0 Desktop Foundation** — done in QEMU: Wayland session, first Qt 6/QML
  shell screen, Start overview, Power panel, firmware/microcode/network tools.
- **0.7.0 System Integration** — done in QEMU: labwc window management,
  layer-shell desktop shell, Start launcher, Xyldara Control, Xyldara Files,
  hardware detection service, PipeWire audio, login manager and lock screen,
  multi-user login with a session picker (`root` and `xyldara`), per-user
  settings, NetworkManager with a network UI in Xyldara Control. Real hardware validation of the ISO is still open.
- **0.8.0 Xyldara Ecosystem** — XYR and `.xyldara` packages done as a preview
  in QEMU (signed packages, bubblewrap sandbox with graphics/network/storage
  permissions, Qt Quick sample app); Xyldara Store 0.1 preview done in QEMU
  (signed repositories, catalog, CLI and window install/update/remove);
  Xyldara Browser 0.1 preview done in QEMU (Qt WebEngine window, private
  profile, built-in pages, tracker blocking); Xyldara Defender 0.1 preview
  done in QEMU (signed signature database and integrity baseline, scan,
  quarantine, restore, delete, audit log, window); Xyldara AI OS integration
  0.1 preview done in QEMU (read-only OS facts and `get_os_status` tool,
  offline answers, honest no-model fallback, local-only routing, window and
  CLI; no model bundled).
- **0.9.0 Installation and Testing** — performance testing 0.2 preview,
  security testing 0.2 preview, recovery environment 0.1 preview, the
  graphical installer 0.1 preview, and the QEMU hardware profile matrix done
  in QEMU (boot breakdown, system snapshot, 8 local benchmarks with history,
  CLI and window; 14 read-only security checks with daily scheduled audit
  and history, CLI and window; recovery boot entry, tty1 recovery console,
  10 read-only recovery checks; installer CLI and window, 13 install steps
  including a real user account with sudo, and an installed system booted
  from the target disk; 8/8 QEMU hardware
  profiles); real-hardware validation is still open.
- **1.0.0 Initial Public Release** — stable ISO `xyldaraos-1.0.0-x86_64.iso`
  built and tested in QEMU (97/97 checks), with the desktop, applications,
  docs, installation guide, and release packaging. Real hardware validation
  of the 1.0.0 ISO is still open.
- **1.0.2** — version labels updated to 1.0.2 (`VERSION`, `/etc/os-release`,
  boot entries, splash, shell, login, apps, ISO name
  `xyldaraos-1.0.2-x86_64.iso`); Start launcher Quick apps tiles for
  Installer, Browser, Terminal, and Updater; `foot` terminal on the live ISO;
  signed whole-OS update index (GitHub `updates` branch). No QEMU or
  real-hardware test run for this build yet.
- **1.0.3** — fixes Installer and Xyldara Updater window freezes: installs run
  in a worker thread with live step status. The Updater checks and installs
  asynchronously and asks for the administrator password when it runs as a
  normal user. Published through the signed update repository. No QEMU or
  real-hardware test run for this build yet.

## Previous custom-kernel project

The earlier from-scratch kernel work (0.3.0/0.4.0, under the former YeeYeeOS
name) is preserved in the original `TTvDaggerFN/YeeYeeOS` repository: `main`
(commit `99d51f3`), tag `kernel-0.4.0-preview`, and branch `kernel-vfs-wip`
(paused RAM VFS work). This repository continues the Linux-based XYLDARA OS
from 0.5.0 onward. See [docs/MIGRATION.md](docs/MIGRATION.md).

## Documentation

- [Architecture](docs/ARCHITECTURE.md)
- [Migration plan](docs/MIGRATION.md)
- [Roadmap](docs/ROADMAP.md)
- [Build and test](docs/BUILD.md)
- [Branding](docs/BRANDING.md)
- [Release notes](docs/RELEASE_NOTES.md)
- [Xyldara Runtime (XYR) and `.xyldara` packages](docs/XYR.md)
- [Xyldara Store 0.1](docs/STORE.md)
- [Xyldara Browser 0.1](docs/BROWSER.md)
- [Xyldara Defender 0.1](docs/DEFENDER.md)
- [Xyldara AI OS integration 0.1](docs/AI.md)
- [Xyldara Performance 0.2](docs/PERFORMANCE.md)
- [Xyldara Security 0.2](docs/SECURITY.md)
- [Xyldara Recovery 0.1](docs/RECOVERY.md)
- [Xyldara Installer 0.1](docs/INSTALLER.md)
- [Xyldara Updater 0.1](docs/UPDATER.md)
- [Hardware compatibility](docs/HARDWARE_COMPATIBILITY.md)
- [QEMU hardware profile matrix](docs/HARDWARE_MATRIX.md)
- [Licensing](docs/LICENSING.md)
- [Xyldara AI 0.2.0](XyldaraAI/README.md)

## License

Proprietary: `LicenseRef-XyldaraOS-Proprietary`. Arch Linux and third-party
components keep their own licenses; see [docs/LICENSING.md](docs/LICENSING.md)
and [LICENSE](LICENSE).
