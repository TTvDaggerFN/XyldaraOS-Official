# Building and testing YeeYeeOS Linux

The repository builds from any Linux host that has `bash`, `curl`, `tar`,
`zstd`, `python3`, and `qemu-system-x86_64` with OVMF firmware. It does not
need root: the Arch build environment runs under proot.

## 1. Prepare the Arch build environment

```sh
linux/scripts/setup-arch-env.sh
```

This downloads the official Arch bootstrap tarball and a static `proot`
binary into `build/` (ignored by git), extracts the bootstrap into
`build/arch/root.x86_64`, initializes the pacman keyring, and installs from
the official Arch repositories:

- `archiso`, `mkinitcpio` (rootfs packaging and initramfs),
- `gcc`, `cmake`, `make`, `pkgconf` (compiling the YeeYee components),
- `qt6-base`, `qt6-declarative`, `qt6-wayland`, `layer-shell-qt` (Qt 6 / QML
  and layer-shell build headers and libraries),
- `wayland`, `wayland-protocols`, `libxkbcommon`, `pam` (Wayland client and
  `ext-session-lock-v1` protocol, keyboard handling, and PAM headers for
  `yee-lockscreen`).

Network access is required the first time. Everything stays inside `build/`.
The script also installs missing tools into an older environment.

## 2. Build the development ISO

```sh
linux/scripts/build-iso.sh
```

The script runs these phases in `build/iso-work`:

1. Installs the packages listed in `linux/archiso/profile/packages.x86_64`
   into the live root filesystem (`pacman --noscriptlet`, downloaded into
   `build/pacman-cache`). Cached `linux-firmware-*.pkg.tar.zst` archives are
   removed afterwards to keep the build disk small.
2. Copies the profile overlay and runs post-install steps inside a proot
   rooted at that root filesystem: `ldconfig`, `systemd-sysusers`, `depmod`
   for the installed kernel, `mkinitcpio -g /boot/initramfs-linux.img -k
   /boot/vmlinuz-linux` with the archiso hook, `fc-cache -f`, and sets the
   live preview passwords with `chpasswd`: `root` / `yeeyee`, and `yee` /
   `yeeuser` for the second account `yee` (uid 1000, `/home/yee`, bash,
   groups `seat,audio,video,input,render`), created with `useradd -m`.
3. Compiles the YeeYee components with CMake into `yee-shell`, `yee-hwd`,
   `yee-settings`, `yee-files`, and `yee-lockscreen` (from `linux/login/`,
   linking Qt 6 Gui, Wayland client, xkbcommon, and PAM), and installs them
   as `/usr/local/bin/yee-*` with the QML files under
   `/usr/share/yeeyee/{shell,settings,files}/`. `/usr/local/bin/yee-login`
   and the `/etc/yee-login`, `/etc/pam.d/yee-login`, and
   `/etc/NetworkManager` configuration come from the overlay.
4. Normalizes all rootfs directory modes to `0755` (some extracted/created
   directories default to `0700`, which blocks non-root services such as
   `dbus-broker` and `systemd-networkd` from executing binaries or loading
   libraries), then packs `airootfs.sfs` (squashfs, zstd), builds the FAT EFI
   system partition with systemd-boot and the kernel/initramfs, and writes the
   UEFI El Torito ISO with xorriso. The live root directory is deleted right
   after the EFI partition is built so the disk holds only the squashfs and
   the growing ISO. Intermediate work directories are removed unless
   `YEE_KEEP_WORK=1` is set.

The sandbox has no real root, mount namespaces, or `chroot`, so the script
cannot call `mkarchiso` directly (it needs mounts/chroots). Instead it drives
the same Arch components (`pacman`, `mkinitcpio`, `mksquashfs`, `mkfs.fat`,
`mtools`, `xorriso`) in proot and reproduces the archiso layout: install dir
`yee`, ISO UUID and `archisosearchuuid` derived from `SOURCE_DATE_EPOCH`,
attached FAT EFI system partition, `EFI/boot.cat`, and an `airootfs.sfs`
root filesystem.

Output: `build/iso-out/yeeyeeos-0.7.0-dev-x86_64.iso` with a `.sha256` file.
`SOURCE_DATE_EPOCH` (default `1767225600`) fixes timestamps and the ISO UUID
used by the archiso initramfs hook.

The live profile is in `linux/archiso/profile/`:

- `profiledef.sh`: ISO naming, label, squashfs options, file permissions.
- `packages.x86_64`: live packages — Arch base, Linux kernel, archiso hooks,
  firmware and microcode, `networkmanager` (which pulls `wpa_supplicant`),
  `dbus`, `labwc`, `seatd` (seat management for the non-root `yee` labwc
  session), `layer-shell-qt`, Wayland, Mesa, fonts,
  PipeWire/WirePlumber (`pipewire`, `pipewire-pulse`, `pipewire-alsa`,
  `wireplumber`), Qt 6 runtime/QML modules, and Wi-Fi test support (`hostapd`,
  `iw`, `dnsmasq`; `mac80211_hwsim` is part of the `linux` package). `cage`
  was removed in 0.7.0; `iwd` and `dhcpcd` were removed when NetworkManager
  replaced them. `hostapd`, `iw`, and `dnsmasq` are only used when
  `yee-wifi-sim` is run; nothing is started at boot.
- `pacman.conf`: package repositories used while installing the live rootfs.
- `efiboot/`: systemd-boot loader configuration and 0.7.0 boot entry.
- `airootfs/`: overlay with `/etc/os-release`, hostname `yee-live`, motd,
  issue, autologin drop-ins, `yee-release.service`, `yee-hwd.service` and its
  `multi-user.target.wants` symlink, `yee-welcome`, `yee-login`,
  `yee-session`, `yee-wifi-sim` (on-demand simulated Wi-Fi access point for
  QEMU tests), `yee-hw-report` (hardware test kit collector),
  `/usr/share/yeeyee/sounds/test-tone.wav` (2 s 440 Hz test tone),
  `/root/.bash_profile` (runs `yee-login` on tty1),
  `yee-release`, `/etc/yee-login/labwc/rc.xml`, `/etc/pam.d/yee-login`,
  `/etc/NetworkManager/NetworkManager.conf` (`dns=systemd-resolved`), enabled
  symlinks for `NetworkManager`, `systemd-resolved`, `yee-hwd`, `yee-release`,
  and `seatd.service` (seat management for the unprivileged `yee` session),
  `getty.target.wants/getty@tty2.service` (text console on
  tty2 with `Ctrl+Alt+F2`), masked `systemd-networkd` units (`.service`, `.socket`,
  wait-online and helper sockets linked to `/dev/null`, because the Arch
  `systemd` preset enables networkd), `/etc/xdg/labwc/{rc.xml,autostart}`,
  and the YeeYee labwc theme in `/usr/share/themes/YeeYee/openbox-3/`.

## 3. Test the ISO in QEMU

```sh
source ~/toolchain/env.sh   # provides qemu-system-x86_64 and OVMF_DIR here
python3 tests/test-iso-boot.py --iso build/iso-out/yeeyeeos-0.7.0-dev-x86_64.iso
```

The test boots the ISO with OVMF (UEFI, KVM when available, `-m 1536`,
`-smp 2`, virtio-gpu, virtio-net, virtio keyboard/tablet, and an emulated
Intel HDA audio device with `-audiodev none`) and checks 71 items. Mouse
clicks go through QMP `input-send-event` to the virtio tablet as separate
calls (absolute motion, button press, button release); a drag sends motion
in six steps between the press and the release, and mouse wheel notches
(`wheel-down`) scroll the Settings Network pane. Clicks on the Audio pane's
volume and mute buttons change the default output and input sinks through
`wpctl`, the input and application controls change the default source, the
playback streams, and their mute flags, and a click on an output-device row
makes that device the default output through WirePlumber (`wpctl
set-default`). A PipeWire null sink and a `pw-cat` playback stream appear in
the pane without a click (hot-plug watch); the System pane's computer name
field sets the hostname through `hostnamectl`, its **REGIONAL** card's
time zone and language chips change the live system through `timedatectl` and
`localectl` (with fallbacks that write `/etc/localtime` and
`/etc/locale.conf`), its **KEYBOARD** card writes the console keymap through
`localectl set-keymap` and `XKB_DEFAULT_LAYOUT` into
`/etc/xdg/labwc/environment` for new sessions, and its **NETWORK PROXY**
card saves `/etc/yeeyee/proxy.conf` and `/etc/profile.d/yee-proxy.sh` for new
login shells (**Apply**/**Clear**); the Display pane's **SCREEN**
card lists the labwc output modes and changes the mode or scale with
`wlr-randr`, and its **TOP BAR CLOCK** buttons write
`/etc/yeeyee/display.conf` and the shell clock follows.
Clicks on the sidebar rows switch panes, and a click on **Refresh** and the
**F5** key re-read the volume. In YeeYee Files the test uses mouse clicks,
Ctrl+click, a rubber-band drag on the empty list area, F2, Enter, Ctrl+Z, the
Delete key, drag and drop (including a drop that hits an existing name), the
Trash, Undo, New folder, and dialog buttons, the header search box (typed
`inner` + Enter, a click on the result row, Enter to reveal it), and typed
names, folder names, search text, and destination folder paths to rename,
copy, move, delete, trash, restore, create a folder, search, and replace
files in a folder under `/root`, and checks each result on disk from the
serial shell. Closing
Files removes the session undo folder that holds deleted files. The
hardware test kit check runs `yee-hw-report --tone` from the serial shell,
reads the bundle it writes (`report.md`, `hardware.json`, `logs/`) back over
the serial console, and requires the `getty@tty2.service` text console to be
active.
The coordinates are
measured on the 1280x800 frames. QEMU runs without `-no-reboot` so the
Restart check can reset the guest; a guest power-off still exits QEMU with
code 0. The Wi-Fi checks start a simulated access point inside the guest
with `/usr/local/bin/yee-wifi-sim` (`mac80211_hwsim` radios + `hostapd` +
`dnsmasq`); nothing wireless is loaded at boot and real Wi-Fi hardware is
not used:

1. boot under UEFI/OVMF to systemd with the YeeYeeOS 0.7.0 release marker;
2. serial autologin root shell and `yee-welcome` banner;
3. `/etc/os-release` identifies YeeYeeOS Linux 0.7.0 (Arch base);
4. Linux kernel + x86_64 userland;
5. hostname `yee-live`, live kernel command line, and the YeeYee tools
   (`yee-welcome`, `yee-release`, `yee-login`, `yee-session`, `yee-shell`,
   `yee-hwd`, `yee-hw-report`, `yee-settings`, `yee-files`, `yee-lockscreen`);
6. firmware vendors (402 MiB, at least 7 of 9 sets), Intel/AMD microcode,
   `NetworkManager`/`systemd-resolved`/`yee-hwd` enabled,
   `systemd-networkd`/`iwd` retired, no old networkd profiles, labwc, `nmcli`,
   `wpa_supplicant`, PipeWire tools, `libLayerShellQtInterface`, `libpam`,
   `/etc/pam.d/yee-login`, and `/etc/yee-login/labwc/rc.xml`;
7. `yee-hwd.service` is active, `/run/yeeyee/hardware.json` exists, and
   `yee-hwd --json` reports CPU cores, memory, a GPU, a network interface with
   a driver, a disk/rom, an audio card, both microcodes, and `linux_firmware`;
8. `yee-files --list /usr/share/yeeyee` lists `shell`, `settings`, and `files`;
9. login screen: `yee-lockscreen --login` runs under the greeter's labwc,
   `YEEYEEOS_LOGIN_READY` is in the journal with `user=root` and
   `accounts=root,yee` (the session picker lists `root` and `yee`),
   `yee-shell` is not running, and the 1280x800 screendump shows the login
   UI with the `root` chip selected, the `yee` chip next to it, and the
   password field focused (red ring, lit=55.43%, accent=0.44%, saved as
   `yee-login.png`);
10. a mouse click outside the password field unfocuses it (grey ring, diff
    0.17%, saved as `yee-login-unfocused.png`), typing "wrong" plus Enter is
    ignored (no `YEEYEEOS_LOGIN_FAILED`), a mouse click on the field focuses
    it again (red ring, diff 0.17%, saved as `yee-login-focused.png`), and a
    wrong password is then rejected through PAM (`YEEYEEOS_LOGIN_FAILED`, the
    screen stays up, error text and tinted field appear, diff 1.97%; saved
    as `yee-login-error.png`);
11. the session picker selects `yee`: a mouse click on the `yee` chip
    selects yee and focuses the password field (avatar initial R→Y, diff
    2.43% vs the root login screen, saved as `yee-login-yee.png`). PAM is
    asked for `yee`: root's password `yeeyee` is rejected
    (`YEEYEEOS_LOGIN_FAILED ... mode=login user=yee`, error diff 1.97% vs
    the yee login screen, saved as `yee-login-yee-error.png`), and yee's
    own password `yeeuser` is accepted (`YEEYEEOS_LOGIN_SUCCESS ...
    user=yee`); `yee-login` logs `YEEYEEOS_SESSION_USER user=yee uid=1000`,
    the greeter exits, and `yee-session` runs as `yee`;
12. the yee desktop runs as the selected account: `labwc`, `yee-shell`,
    `pipewire`, and `wireplumber` are owned by `yee`; `yee-shell` has
    `HOME=/home/yee`, `USER=yee`, `LOGNAME=yee`, and
    `XDG_RUNTIME_DIR=/run/user/1000` (owned by `yee`, mode 700; the
    session D-Bus is `unix:path=/run/user/1000/bus` and
    `LIBSEAT_BACKEND=seatd`; `seatd.service` is active); the yee desktop
    renders (1280x800, lit=26.29%, saved as `yee-desktop-yee.png`) and the
    `YEEYEEOS_SHELL_READY version=0.7.0` marker is in the `yee-shell`
    journal;
13. per-user Settings in the yee session: `yee-settings --system-json` as
    `yee` reports `"perUser": true` (keyboard `us`, proxy empty, time zone
    `UTC`), and `set-hostname yee-nope`, `set-timezone Europe/Berlin`, and
    `set-locale de_DE.UTF-8` are refused with `System-wide changes need the
    root account.` (hostname stays `yee-live`, time zone `UTC`, no
    `LANG=de_DE` line, no `KEYMAP=de` line). F10 then Enter opens YeeYee
    Settings as `yee` (window diff 30.93% vs the yee desktop, owner `yee`).
    A mouse click on the **Deutsch** chip writes
    `/home/yee/.config/yeeyee/keyboard.conf` (`layout=de`, owner
    `yee:yee`), leaves `/etc/vconsole.conf` without `KEYMAP=de`, and shows
    the green message "Keyboard layout set to Deutsch. It applies to new
    sessions of this user." (769 green pixels, UI diff 0.48%, saved as
    `yee-settings-yee-keyboard.png`; JSON keyboard `de`). The mouse wheel
    scrolls to **NETWORK PROXY**, a click on the field plus typed
    `proxy.lab:8080` and a click on **Apply** write
    `/home/yee/.config/yeeyee/proxy.conf` (`http_proxy`/`https_proxy` =
    `http://proxy.lab:8080`, owner `yee:yee`), do not write
    `/etc/yeeyee/proxy.conf` or `/etc/profile.d/yee-proxy.sh`, and show the
    green message "Proxy set to http://proxy.lab:8080. It applies to new
    sessions of this user." (781 green pixels, UI diff 11.55%, saved as
    `yee-settings-yee-proxy.png`; JSON proxy `http://proxy.lab:8080`; the
    CLI rejects `ftp://proxy.lab:8080` and an empty proxy). A click on the
    **Display** row and on the **24-hour clock** button write
    `/home/yee/.config/yeeyee/display.conf` (`clock24=0`, `clock_seconds=0`,
    owner `yee:yee`), leave `/etc/yeeyee/display.conf` without
    `clock24=0`, and the yee-shell top bar clock switches to 12-hour format
    (224 → 296 bright pixels in the clock box, the "Wayland · labwc" pill
    moves from x 981 to 959, saved as `yee-settings-yee-clock.png`; JSON
    `clock24=false`, `perUser=true`, path
    `/home/yee/.config/yeeyee/display.conf`). Audio and display as `yee`
    from the yee session read yee's own PipeWire session (`available=true`,
    one output, input available) and yee's labwc output (`wlr-randr`,
    1280x800, scale 1). Alt+F4 closes Settings and the desktop returns
    (diff 0.23% vs the yee desktop, saved as
    `yee-desktop-yee-after-settings.png`);
14. second yee sign-in applies the per-user settings: the yee session ends
    from the serial console (`pkill -TERM -u yee`), `YEEYEEOS_SESSION_END
    user=yee` is logged, the login screen returns (diff 0.11% vs the first
    login screen, saved as `yee-login-returned.png`), no `yee` process is
    left and `yee-shell` is not running. A mouse click on the `yee` chip
    (saved as `yee-login-yee-second.png`), a click on the password field
    plus `yeeuser` signs in again: `yee-shell` runs as `yee` with
    `http_proxy`, `https_proxy`, `HTTP_PROXY`, and `HTTPS_PROXY` all
    `http://proxy.lab:8080` (from `/home/yee/.config/yeeyee/proxy.conf`,
    applied by `yee-session`), `/home/yee/.config/labwc/environment`
    contains `XKB_DEFAULT_LAYOUT=de` (merged from
    `/home/yee/.config/yeeyee/keyboard.conf`), and the yee desktop
    (1280x800, saved as `yee-desktop-yee-peruser.png`) shows the 12-hour
    clock (224 → 321 bright pixels). Ending the second yee session returns
    to the login screen with no yee process left;
15. the session picker signs in as root after the yee sessions: a mouse
    click on the `root` chip selects root and focuses the password field,
    a click on the field plus `root`/`yeeyee` succeeds
    (`YEEYEEOS_LOGIN_SUCCESS ... user=root`), `yee-session` starts as root
    (`YEEYEEOS_SESSION_START version=0.7.0 compositor=labwc shell=yee-shell
    user=root`), the greeter exits, and `yee-shell` runs as `root`;
16. `labwc` and `yee-shell` are running with `WAYLAND_DISPLAY`,
    `XDG_SESSION_TYPE=wayland`, `QT_QPA_PLATFORM=wayland`,
    `QT_QUICK_BACKEND=software`, and the `YEEYEEOS_SHELL_READY version=0.7.0`
    journal marker;
17. `pipewire` and `wireplumber` processes are running (`yee-session` waits
    for the PipeWire socket before starting WirePlumber);
18. NetworkManager: service active, `yee-settings --network-json` reports
    `enp0s2` connected with IPv4 `10.0.2.15/24`, MAC `52:54:00:12:34:56`,
    connection `Wired connection 1`, and the nmcli version;
19. network actions through `yee-settings --network-action`: disconnect
    (device down, no IPv4), connect (DHCP back), Wi-Fi radio off and on;
20. a 1280x800 QMP screendump of the rendered desktop (lit/accent/bright pixel
    thresholds), saved as `yee-desktop.png`;
21. F10 opens the Start launcher (lit pixels 26.29% → 42.00%), saved as
    `yee-start-panel.png`;
22. Enter in the launcher starts `yee-settings`; the window renders over
    labwc with the Wayland env and a screen diff of 30.9% vs the desktop,
    saved as `yee-settings.png`;
23. Down, Down switches Settings to the Network pane (screen diff 17.8% vs
    the System pane, NetworkManager data and Wi-Fi controls shown), saved as
    `yee-settings-network.png`;
24. a mouse click on **Disconnect** disconnects `enp0s2` and redraws the
    pane with a result message and a Connect button (UI diff 16.6%, saved as
    `yee-settings-network-disconnected.png`); a mouse click on **Connect**
    brings DHCP back (UI diff 0.8%, saved as
    `yee-settings-network-reconnected.png`). The result message is a fixed
    bar above the scrolling pane; while it is shown the pane moves down
    45 px, so the shifted button coordinates are used;
25. a mouse click on **Turn Wi-Fi off** turns the radio off (UI diff 0.8%,
    saved as `yee-settings-network-wifi-off.png`) and a second click on
    **Turn Wi-Fi on** turns it back on (UI diff 0.05%, saved as
    `yee-settings-network-wifi-on.png`);
26. Alt+F4 closes the Settings window and the desktop returns (screen diff
    0.0%), saved as `yee-settings-closed.ppm`;
27. the Start launcher search box: F10 opens the launcher with the search
    field focused (box 342..937, 628..659). Typing `fil` replaces the two
    rows with the single matching YeeYee Files row in the first slot (row 1
    box bright pixels 1189 → 997, row 2 box 745 → 0; filtered launcher diff
    4.3% vs the full launcher, saved as `yee-start-panel-search.png`).
    **Enter** opens YeeYee Files (diff 11.4% vs desktop, saved as
    `yee-files-from-search.png`), and Alt+F4 returns to the desktop (diff
    0.0%);
28. Super+E starts `yee-files` and its window renders (screen diff 11.4% vs
    the desktop, the window is mostly dark), saved as `yee-files.png`;
29. Super+L starts `yee-lockscreen`; it locks the session
    (`YEEYEEOS_LOCK_ACTIVE`), labwc keybinds (F10) do not act while locked,
    and the screen is redrawn (diff 49.7% vs desktop, saved as
    `yee-lockscreen.png`);
30. a mouse click outside the lock password field unfocuses it (diff 0.17%,
    saved as `yee-lockscreen-unfocused.png`) and typing plus Enter is ignored
    (no `YEEYEEOS_LOCK_FAILED`); a mouse click on the field followed by a
    wrong password is rejected (`YEEYEEOS_LOCK_FAILED`, error shown, still
    locked; saved as `yee-lockscreen-error.png`), and a mouse click on the
    field followed by the correct password unlocks it
    (`YEEYEEOS_LOCK_UNLOCKED`); the Files window is gone and the desktop is
    restored (screen diff 0.0%, saved as `yee-desktop-unlocked.png`);
31. a mouse click on **Power** in the dock opens the Power panel (screen diff
    4.4% vs desktop, saved as `yee-power-panel.png`), a mouse click on
    **Lock** starts `yee-lockscreen` (`YEEYEEOS_LOCK_ACTIVE`, diff 49.7% vs
    desktop, saved as `yee-lockscreen-power.png`), and a mouse click on the
    password field plus the password unlocks it back to the desktop (diff
    0.0%, saved as `yee-desktop-power-unlocked.png`);
32. a mouse click on **Start** in the dock opens the Start launcher (diff
    16.6% vs desktop, saved as `yee-start-panel-mouse.png`), and a mouse
    click on the **Settings** row in the launcher starts `yee-settings` and
    its window renders (diff 30.9% vs desktop, saved as
    `yee-settings-row-click.png`); Alt+F4 closes it;
33. a mouse click on **Settings** in the dock starts `yee-settings` and its
    window renders (diff 31.4% vs desktop, saved as
    `yee-settings-dock-click.png`); the window stays open for the titlebar
    checks;
34. mouse clicks on the titlebar buttons of the Settings window. The test
    finds the focused window frame from the red 1 px border of the YeeYee
    theme: `(139, 82, 1140, 667)`. The button centers are `x1-75` (iconify),
    `x1-45` (maximize), and `x1-15` (close) at `y0+13`, which matches the
    measured button glyphs. A click on **maximize** fills the usable area
    between the top bar and the dock; a maximized window has no red border,
    so the check uses the screen diff (33.0% vs the window) and light glyph
    pixels in three 16x16 boxes at the top right (14, 42, 13; saved as
    `yee-settings-maximized.png`). A second click on **maximize** (now at
    the top right) restores the frame `(139, 82, 1140, 667)` (diff 0.41%
    vs the window). A click on **iconify** hides the window (diff 0.03% vs
    the desktop, `yee-settings` still running; saved as
    `yee-settings-minimized.png`), and **Alt+Tab** (labwc window switcher)
    brings it back to the same frame (diff 0.49%);
35. mouse drags on the Settings window: a drag on the titlebar from its
    center (press, six motion steps, release) moves it by (+60, +15) to the
    frame `(199, 96, 1200, 681)` (diff 20.1% vs before, saved as
    `yee-settings-moved.png`); a drag on the right edge (2 px outside the
    frame, inside labwc's 8 px invisible resize zone) by (-120, 0) resizes
    it to `(199, 96, 1080, 681)` with the left, top, and bottom edges
    unchanged. The 120 px strip the window gave up shows the desktop again:
    36703 pixels in the strip (x 1082..1198, y 99..678) change vs the moved
    window and 0 pixels differ from the desktop screenshot there (screen diff
    4.9%, saved as `yee-settings-resized.png`);
36. a mouse click on the **close** button of the titlebar closes the window:
    `yee-settings` exits and the desktop returns (diff 0.0%, saved as
    `yee-settings-titlebar-close.png`);
37. labwc drag-to-edge snapping and corner resizing with the mouse. The
    test reopens Settings with **Super+Return** (frame `(139, 82, 1140,
    667)`) and drags its titlebar: to the right edge of the usable area
    (between the 52 px top bar and the 102 px dock) the window snaps to the
    right half `(640, 52, 1279, 697)` (diff 19.8% vs desktop, saved as
    `yee-settings-snap-right.png`). Dragging the snapped titlebar center
    back to (458, 95) unsnaps it to `(138, 82, 1139, 667)` (diff 2.47% vs
    the reopened window from a 1 px shift; saved as
    `yee-settings-snap-unsnapped.png`). A drag to the left edge snaps it to
    the left half `(0, 52, 639, 697)` (diff 21.0%, saved as
    `yee-settings-snap-left.png`), and dragging back to (458, 95) returns
    it to `(138, 82, 1139, 667)`. A drag to the top-left corner (within
    labwc's 50 px `cornerRange`) snaps it to the top-left quarter `(0, 52,
    639, 374)` (diff 9.8%, saved as `yee-settings-snap-corner.png`);
    dragging back to (458, 85) returns it to `(138, 81, 1139, 666)`. A
    drag to the top edge (4 px below the top bar) maximizes the window
    (`topMaximize`): no red border, screen diff 46.1% vs desktop, titlebar
    glyph pixels 14, 42, 13 (saved as `yee-settings-snap-top.png`). A click
    on the maximize button at (1235, 64) restores the frame `(138, 81,
    1139, 666)` (diff 30.3% vs desktop, saved as
    `yee-settings-snap-restored.png`). A drag on the bottom-right corner
    (2 px outside the frame, inside labwc's 8 px invisible resize border)
    by (-80, -40) resizes width and height together to `(138, 81, 1059,
    626)`: 20812 pixels change in the vacated right strip (x 1061..1137,
    y 84..623) and 6717 in the vacated bottom strip (x 141..1056,
    y 628..664) vs the restored window, and 0 pixels differ from the
    desktop in both (saved as `yee-settings-corner-resized.png`). A drag
    on the top-left corner by (+40, +20) moves that corner only to
    `(178, 101, 1059, 626)`: 966 pixels change in the vacated top strip
    (x 181..1056, y 83..99) and 5318 in the vacated left strip (x 140..176,
    y 103..623), with 0 pixels vs the desktop in both (saved as
    `yee-settings-corner-resized-tl.png`). The Settings window has
    `minimumWidth: 820` and `minimumHeight: 460`, so the corner drags stay
    above the minimum size. **Alt+F4** closes the window and the desktop
    returns;
38. a mouse click on **Files** in the dock starts `yee-files` and its window
    renders (diff 11.8% vs desktop, saved as `yee-files-dock-click.png`);
    the window stays open for the Files checks;
39. **F2** rename in YeeYee Files: the test first creates the fixture
    `/root/lab` from the serial shell (`docs/inner.txt`, `notes.txt`,
    `draft.txt`, `temp.txt`, `trashme.txt`, `undo.txt`). A mouse click on
    **Home** in the Files header
    re-lists `/root`, a click on the `lab` row plus **Enter** opens the
    folder, and a click on the `notes.txt` row selects it and shows its text
    preview (`hello from yee-files`; 496 bright pixels in the preview pane,
    UI diff 4.4% vs the empty home window; saved as `yee-files-lab.png`).
    With `notes.txt` selected, F2 opens the Rename dialog with the old name
    preselected (UI diff 53.6%, 3460 red pixels on the Rename button, saved
    as `yee-files-rename-dialog.png`). The test types `renamed.txt` and
    presses **Enter**: the dialog closes, the list reloads with `renamed.txt`
    selected and its preview, and the green status reads
    `Renamed notes.txt to renamed.txt` (424 green pixels; saved as
    `yee-files-renamed.png`). From the serial shell,
    `/root/lab/renamed.txt` has the old content and `notes.txt` is gone;
40. **Copy…** in YeeYee Files (mouse and keyboard): `renamed.txt` is still
    selected. A mouse click on Copy… opens the Copy dialog with the default
    destination preselected; typing `/root/lab/docs` replaces it (dialog UI
    diff 53.6%, 3541 red button pixels, saved as `yee-files-copy-dialog.png`)
    and a mouse click on the dialog **Copy** button copies the file:
    `/root/lab/docs/renamed.txt` has the content, both files remain, and the
    green status reads `Copied renamed.txt to /root/lab/docs` (453 green
    pixels, saved as `yee-files-copied-file.png`). Then a mouse click on the
    `docs` folder row, Copy…, the typed path `/root`, and a click on **Copy**
    copy the folder recursively: `/root/docs` contains `inner.txt` and
    `renamed.txt`, `/root/lab/docs` is unchanged, and the status reads
    `Copied docs to /root` (231 green pixels, UI diff 0.12% vs after the file
    copy, saved as `yee-files-copied-folder.png`);
41. **Move…** in YeeYee Files: a mouse click selects `draft.txt` and a click
    on Move… opens the Move dialog; the test types `/root/lab/docs` (3532 red
    button pixels, saved as `yee-files-move-dialog.png`) and presses
    **Enter**: `/root/lab/docs/draft.txt` has `move me`,
    `/root/lab/draft.txt` is gone, the green status reads
    `Moved draft.txt to /root/lab/docs` (405 green pixels), and the list shows
    3 items (UI diff 2.23%, saved as `yee-files-moved.png`);
42. **Delete** in YeeYee Files: a mouse click selects `temp.txt` (row 2 after
    the move) and the **Delete** key opens the confirmation dialog
    (`Delete "temp.txt"? You can restore it with Undo.`, 3508 red button
    pixels, saved as `yee-files-delete-dialog.png`). A mouse click on the
    dialog **Delete** button removes the file: the green status reads
    `Deleted temp.txt` (236 green pixels), the list shows 2 items, the other
    entries remain on disk, and the UI diff is 0.33% (saved as
    `yee-files-deleted.png`). The deleted file waits in the Files session undo
    area (`~/.local/share/yee-files/undo`) so Undo can restore it until Files
    closes (checked in check 46); the Files window stays open for the next
    checks;
43. **Trash** and **Undo** in YeeYee Files: a mouse click selects
    `trashme.txt` (row 2) and a mouse click on **Trash** in the toolbar moves it to the
    freedesktop Trash. The check requires `/root/lab/trashme.txt` gone,
    `/root/.local/share/Trash/files/trashme.txt` with the old content, and
    `/root/.local/share/Trash/info/trashme.txt.trashinfo` with
    `Path=/root/lab/trashme.txt` and a `DeletionDate=` line; the list shows
    3 items and the green status reads `Moved trashme.txt to Trash` (336
    green pixels, saved as `yee-files-trash.png`). A mouse click on **Undo**
    restores the file: `/root/lab/trashme.txt` has `trash me` again and both
    Trash entries are gone, the green status returns (318 green pixels, UI
    diff 3.49%, saved as `yee-files-undo-trash.png`);
44. **multi-select**, the **Replace** prompt, and **Undo**: a mouse click on
    `renamed.txt` (row 1) plus a **Ctrl+click** on `undo.txt` (row 3) selects
    both (the header shows 2 selected). A click on **Copy…**, the typed
    destination `/root/lab/docs`, and a click on the dialog **Copy** button
    hit an existing name, so the dialog turns into the Replace prompt
    `Replace existing item? A file named renamed.txt already exists in that
    folder. Replace it?` with **Cancel** and a red **Replace** button (UI
    diff 54.2%, 3468 red button pixels, saved as
    `yee-files-replace-dialog.png`). A click on **Replace** copies
    `undo.txt` and replaces `docs/renamed.txt` (the old copy goes to the
    Trash: `renamed.txt` in Trash files with a `.trashinfo`; green status
    424 pixels, saved as `yee-files-replaced.png`). **Ctrl+Z** undoes the
    batch: `docs/undo.txt` is removed, the old `docs/renamed.txt` comes back
    from the Trash, the Trash entries are gone, and the green status returns
    (298 green pixels, UI diff 0.11%, saved as `yee-files-undo-replace.png`);
45. **drag and drop** in YeeYee Files: the test presses on the `undo.txt` row
    (row 3), moves the pointer onto the `docs` folder row (row 0, more than
    10 px), and releases: `undo.txt` moves into `docs`
    (`/root/lab/docs/undo.txt` has `undo me`, `/root/lab/undo.txt` is gone,
    `trashme.txt` and `renamed.txt` stay), the green status reads
    `Moved undo.txt to /root/lab/docs` (390 green pixels, UI diff 2.10%,
    saved as `yee-files-dragged.png`);
46. **rubber-band selection**, **Trash**, and **Undo** in YeeYee Files: the
    test presses the pointer on the empty list area below the rows at (380,
    470), drags to (600, 300) so the band covers `renamed.txt` (row 1) and
    `trashme.txt` (row 2), and takes a screenshot while the band is visible
    (the translucent red band with a red border; UI diff 5.54%, 37,400
    changed pixels in the band area, saved as `yee-files-rubber-band.png`).
    On release both rows are selected, and a mouse click on **Trash** moves
    both to the Trash at once: `/root/lab/renamed.txt` and
    `/root/lab/trashme.txt` are gone, `/root/.local/share/Trash/files/` holds
    both files with `Path=/root/lab/...` `.trashinfo` files, `docs/` stays,
    and the green status reads `Moved 2 items to Trash` (279 green pixels, UI
    diff 4.05%, saved as `yee-files-rubber-trash.png`). **Ctrl+Z** restores
    both files and removes both Trash entries (green status 261 pixels, UI
    diff 3.41%, saved as `yee-files-rubber-undo.png`);
47. **drag onto a folder with a name conflict** in YeeYee Files: the test
    writes `root copy` into `/root/lab/renamed.txt`, then drags the
    `renamed.txt` row (row 1) onto the `docs` folder row (row 0) while
    `/root/lab/docs/renamed.txt` still exists. The drop opens the **Replace
    existing item?** prompt (`A file named renamed.txt already exists in that
    folder. Replace it?`, UI diff 53.2%, 3464 red button pixels, saved as
    `yee-files-drag-replace-dialog.png`). A mouse click on **Replace** moves
    the dragged file over the old copy: `/root/lab/renamed.txt` is gone,
    `/root/lab/docs/renamed.txt` has `root copy`, and the old copy is in the
    Trash with `Path=/root/lab/docs/renamed.txt`; the green status reads
    `Replaced renamed.txt in /root/lab/docs` (488 green pixels, UI diff
    52.9%, saved as `yee-files-drag-replaced.png`). **Ctrl+Z** moves the file
    back and restores the old `docs/renamed.txt` from the Trash (green status
    362 pixels, UI diff 0.31%, saved as `yee-files-drag-replace-undo.png`);
48. **Undo for Delete** in YeeYee Files: a mouse click selects `trashme.txt`
    (row 2) and the **Delete** key opens the confirmation dialog, which now
    reads `Delete "trashme.txt"? You can restore it with Undo.` (UI diff
    54.4%, 3508 red button pixels, saved as
    `yee-files-delete-undo-dialog.png`). A mouse click on the dialog
    **Delete** button removes the file: it is gone from `/root/lab`, it is
    not in the Trash, and it waits in the session undo area
    `/root/.local/share/yee-files/undo/trashme.txt` with its content (`trash
    me`); the green status reads `Deleted trashme.txt` (268 green pixels,
    saved as `yee-files-delete-undo-done.png`). A mouse click on **Undo**
    restores the file (`trash me` back in `/root/lab`, held copy removed,
    green status `Undid delete of trashme.txt.`, 343 green pixels, UI diff
    3.43%, saved as `yee-files-undo-delete.png`). **Alt+F4** then closes the
    Files window, and the check requires that the session undo area
    `~/.local/share/yee-files/undo` is gone afterwards;
49. the **New folder** button and **Undo** in YeeYee Files: a mouse click on
    **New folder** in the toolbar (676, 188) opens the New folder dialog
    (`Folder name in "/root/lab"`, an empty name field, **Cancel** and a red
    **Create** button; UI diff 53.5%, 3523 red button pixels, saved as
    `yee-files-new-folder-dialog.png`). The test types `projects` and presses
    **Enter**: `/root/lab/projects` exists on disk and the other entries
    remain, the list shows 4 items with `projects` selected and its folder
    preview, and the green status reads `Created folder projects` (295 green
    pixels, UI diff 53.0%, saved as `yee-files-new-folder.png`). **Ctrl+Z**
    removes the empty folder again (`/root/lab/projects` is gone, 3 items),
    and the green status reads `Undid new folder of projects.` (342 green
    pixels, UI diff 3.48%, saved as `yee-files-new-folder-undo.png`);
50. the **search box** in YeeYee Files: a mouse click on the search box in the
    header (625, 137) plus the typed text `inner` and **Enter** searches
    below `/root/lab`. Only `/root/lab/docs/inner.txt` matches, so the list
    header reads **SEARCH RESULTS** with `1 match · Esc clears` and the one
    row shows `inner.txt` with its folder `/root/lab/docs`; the green status
    reads `Found 1 item matching "inner" in /root/lab` (467 green pixels, UI
    diff 0.85% vs the folder after the new-folder Undo, saved as
    `yee-files-search.png`). A mouse click on the result row selects it and
    previews it (`inside docs`; 387 bright pixels in the preview pane, saved
    as `yee-files-search-preview.png`). **Enter** opens the containing folder
    `/root/lab/docs` with `inner.txt` selected and clears the search box
    again (387 bright pixels in the preview pane, UI diff 5.6% vs the search
    result, saved as `yee-files-search-revealed.png`);
51. the test starts the simulated Wi-Fi access point from the serial shell
    (`/usr/local/bin/yee-wifi-sim start`: `mac80211_hwsim` radios `wlan0`
    and `wlan1`, `hostapd` WPA2-PSK access point `YeeYee-Lab` on `wlan1`,
    `dnsmasq` DHCP on `192.168.60.0/24`), opens YeeYee Settings from the
    dock, clicks the **Network** row in the sidebar (236, 292) with the
    mouse, and clicks **Scan** in the Wi-Fi card. The Network pane lists
    only managed Ethernet and Wi-Fi devices (`enp0s2`, `wlan0`). The check
    requires `wlan0` and the network in `yee-settings --network-json`
    (signal 100%, security WPA2), the green result message in the fixed bar
    (254 accent pixels), and a screen diff of 16.0% vs the pane before the
    scan (saved as `yee-settings-wifi-list.png` and
    `yee-settings-wifi-scan.png`);
52. the network row sits below the fold under the result bar, so the test
    scrolls the pane with four mouse wheel notches (saved as
    `yee-settings-wifi-scrolled.png`) and clicks the **YeeYee-Lab** row: the
    join form opens, scrolls into view, and shows the red **Connect** button
    (screen diff 13.4%, 2210 red button pixels, saved as
    `yee-settings-wifi-join.png`). A mouse click on the password field plus
    `wrongpass` and a click on **Connect** is rejected: the form stays open,
    the red message bar shows the `nmcli` error (2077 red pixels, saved as
    `yee-settings-wifi-join-failed.png`), and `wlan0` stays disconnected.
    The test clicks the field again, clears it (`End` and nine Backspace
    keys), types `yeeyee-wifi-pass`, and clicks **Connect**: `wlan0`
    connects as `YeeYee-Lab` with DHCP IPv4 `192.168.60.18/24`, the JSON
    snapshot shows the Wi-Fi entry `in_use`, and the green message reads
    `Joined Wi-Fi network "YeeYee-Lab".` (431 green pixels, screen diff
    13.5%, saved as `yee-settings-wifi-joined.png`);
53. a mouse click on the **Audio** row in the Settings sidebar (236, 340)
    opens the Audio pane: the volume card shows the default sink `Built-in
    Audio Analog Stereo`, the volume `40%`, a green level meter, the
    buttons **Volume down**, **Volume up**, and **Mute**, and the **OUTPUT
    DEVICES** list with the one sink, its node name
    `alsa_output.pci-0000_00_03.0.analog-stereo`, and a green **Default**
    badge (saved as `yee-settings-audio-pane.png`).
    `wpctl get-volume @DEFAULT_AUDIO_SINK@`
    reports 0.40: a mouse click on **Volume down** (420, 316) gives 0.35 and
    a click on **Volume up** (522, 316) gives 0.40 again (saved as
    `yee-settings-audio-volume-down.png` and
    `yee-settings-audio-volume-up.png`). The green level-meter fill drops
    from 2332 to 2044 pixels and returns to 2332; the screen diffs are 0.49%
    and 0.67%;
54. a mouse click on **Mute** (627, 314) toggles the output: `wpctl`
    reports `[MUTED]`, the meter turns grey (0 green pixels), the state text
    turns into a red "Muted" (208 red pixels), and the button becomes a red
    **Unmute** (diff 0.50%, saved as `yee-settings-audio-muted.png`). A
    second click unmutes: `wpctl` reports no mute flag, the green fill
    returns (2332 pixels), the red text and red button are gone, and the
    volume stays 0.40 (diff 0.50%, saved as
    `yee-settings-audio-unmuted.png`);
55. the output-device picker and hot-plug watch: the test adds a second real
    PipeWire sink (`yee_lab_output`, description `YeeYee Lab Output`; a null
    sink created with `pw-cli create-node` from the serial shell, node id 58
    in this run) and waits 3.6 s without clicking anything: the hot-plug
    watch (1.5 s timer) adds the row on its own. The **OUTPUT DEVICES** list
    then has two rows: `Built-in Audio Analog Stereo`
    (`alsa_output.pci-0000_00_03.0.analog-stereo`) with the green **Default**
    badge, and `YeeYee Lab Output` (`yee_lab_output`) below it (badge green
    pixels 120 on row 1, 0 on row 2; saved as
    `yee-settings-audio-outputs.png`). A mouse click on the `YeeYee Lab
    Output` row (760, 430) makes it the default output through WirePlumber:
    `wpctl inspect @DEFAULT_AUDIO_SINK@` reports `yee_lab_output`,
    `yee-settings --audio-json` lists 2 outputs with `yee_lab_output` as the
    default, the pane shows 100% volume and "Default output changed.", and
    the green **Default** badge moves to row 2 (120 green pixels on row 2, 0
    on row 1, UI diff 3.86%; saved as
    `yee-settings-audio-output-picked.png`). A mouse click on the `Built-in
    Audio Analog Stereo` row (760, 383) makes the HDA sink the default again
    (`alsa_output.pci-0000_00_03.0.analog-stereo`, 40% volume, badge back on
    row 1: 120 / 0 green pixels, UI diff 5.96%; saved as
    `yee-settings-audio-output-back.png`). `pw-cli destroy 58` removes the
    null sink; 3.5 s later, again without a click, the lab row is gone from
    the pane (its title band bright pixels drop 485 → 0, UI diff 9.15%,
    saved as `yee-settings-audio-output-gone.png`) and
    `yee-settings --audio-json` lists only the built-in sink again;
56. the input (default source) controls: the emulated HDA duplex codec has
    the default source `alsa_input.pci-0000_00_03.0.analog-stereo`
    (`Built-in Audio Analog Stereo`, `wpctl` volume 1.00). The **INPUT
    VOLUME** card sits below the output cards (buttons at (426, 497),
    (543, 497), and (631, 497); green meter fill in (360, 455)-(1110, 478)).
    A mouse click on **Volume down** gives 0.95 and a click on **Volume up**
    gives 1.00 again (meter green pixels 5844 → 5556 → 5844, UI diffs 0.37%
    and 0.58%, saved as `yee-settings-audio-input.png`,
    `yee-settings-audio-input-down.png`, `yee-settings-audio-input-up.png`).
    A click on **Mute** sets the default source mute flag: `wpctl` reports
    `[MUTED]`, the meter turns grey (0 green pixels), the state text turns
    red "Muted", and the button becomes a red **Unmute** (diff 1.13%, saved
    as `yee-settings-audio-input-muted.png`); a second click clears the flag
    (5844 green pixels, diff 0.84%, saved as
    `yee-settings-audio-input-unmuted.png`);
57. the application mixer: the test writes an 8 MiB, 48 kHz, 16-bit mono
    silent WAV file (`/tmp/yee-tone.wav`) and starts `pw-cat -p` on it for
    up to 80 s from the serial shell. Without a click, the hot-plug watch
    lists the playback stream in **APPLICATIONS**: the row shows the app
    name `pw-cat`, 100%, **Vol -**, **Vol +**, and **Mute** (row bright
    pixels 701, UI diff 2.25% vs before the stream, saved as
    `yee-settings-audio-app.png`). A mouse click on **Vol -** (921, 575)
    gives `wpctl get-volume <node>` 0.95 and **Vol +** (988, 575) returns it
    to 1.00; **Mute** (1079, 575) sets the stream mute flag and **Unmute**
    (1065, 575) clears it, with the row redrawn each time (`-app-down.png`,
    `-app-up.png`, `-app-muted.png`, `-app-unmuted.png`). After `pkill -x
    pw-cat` and 3.6 s the JSON stream list is empty again and the pane drops
    the row (UI diff 2.42% vs the listed row, saved as
    `yee-settings-audio-app-gone.png`);
58. a mouse click on the **System** row (236, 202) in the Settings sidebar
    redraws the pane (screen diff 13.5% vs the Audio pane) and moves the red
    selection accent bar to the System row (54 accent pixels on the clicked
    row, 0 on the previous row; saved as `yee-settings-system.png`). The pane
    shows the **COMPUTER NAME** card (field and red **Apply** button), the
    **REGIONAL** card (`UTC · C.UTF-8`, five TIME ZONE chips with
    America/Chicago, LANGUAGE chips), and the **KEYBOARD** card (`us`, English
    (US) and Deutsch chips) above
    the OS, kernel 7.3.11-arch1-2, hostname `yee-live`, x86_64, and the
    QEMU machine;
59. the **COMPUTER NAME** field and **Apply** button: a mouse click on the
    field (500, 300), **Ctrl+A**, the typed name `yee-lab`, and a mouse
    click on **Apply** (672, 294) set the hostname through `hostnamectl`:
    `/proc/sys/kernel/hostname` and `yee-settings --system-json` both report
    `yee-lab`, the hostname fact row updates, and the green message
    `Computer name changed.` shows below the field (289 green pixels, UI
    diff 0.23%, saved as `yee-settings-system-hostname.png`). The test then
    runs `yee-settings --system-action set-hostname yee-live` from the
    serial shell (`Computer name changed.`, rc=0) and checks that the
    kernel hostname is `yee-live` again (the change lasts for the live
    session only);
60. the **REGIONAL** card: the TIME ZONE row has five chips (UTC,
    Europe/Berlin, America/New_York, America/Chicago, Asia/Tokyo). A mouse
    click on the **Europe/Berlin** chip (458, 429) changes the live system
    through `timedatectl`: `timedatectl show -p Timezone --value` and
    `yee-settings --system-json` report `Europe/Berlin`, `date +%Z` reports
    `CET` (or `CEST` in summer), `/etc/localtime` links to
    `../usr/share/zoneinfo/Europe/Berlin`, the card summary reads
    `Europe/Berlin · C.UTF-8` with the Europe/Berlin chip highlighted in
    red, and the green message `Time zone changed to Europe/Berlin.` shows
    (414 green pixels, UI diff 0.73%, saved as
    `yee-settings-system-timezone.png`). A mouse click on the
    **America/Chicago** chip (718, 429) sets US Central time: the JSON and
    `timedatectl` report `America/Chicago`, `date +%Z` reports `CST` in
    winter (the run date is December; `CDT` in summer), `/etc/localtime`
    links to `../usr/share/zoneinfo/America/Chicago`, the summary reads
    `America/Chicago · C.UTF-8` with that chip highlighted, the green
    message `Time zone changed to America/Chicago.` shows (445 green pixels,
    UI diff 0.81%, saved as `yee-settings-system-cst.png`), and the top-bar
    clock shows the Central time. A mouse click on the **Deutsch** chip
    (614, 482) in the **LANGUAGE** row runs `localectl set-locale
    LANG=de_DE.UTF-8`: `/etc/locale.conf` has `LANG=de_DE.UTF-8`, `locale -a`
    lists `de_DE.utf8`, `--system-json` reports `de_DE.UTF-8` (time zone
    still `America/Chicago`), the card summary reads `America/Chicago ·
    de_DE.UTF-8` with the Deutsch chip highlighted, and the green message
    `Language set to Deutsch. It applies to new sessions.` shows (579 green
    pixels, UI diff 0.60%, saved as `yee-settings-system-locale.png`). The
    test then runs `yee-settings --system-action set-timezone Mars/Olympus`
    and `set-locale xx_XX.UTF-8` from the serial shell: both exit 1 (rc=1),
    print `Unknown time zone. Pick one of the listed zones.` / `Unknown
    language. Pick one of the listed languages.`, and leave the time zone
    and locale unchanged; `set-locale C.UTF-8` and `set-timezone UTC` exit 0
    and restore `/etc/locale.conf` `LANG=C.UTF-8` and the `/etc/localtime`
    link to `../usr/share/zoneinfo/UTC` (`date +%Z` UTC, `--system-json`
    `UTC` / `C.UTF-8`);
61. the **KEYBOARD** card (below REGIONAL, visible without scrolling): a
    mouse click on the **Deutsch** chip (499, 591) runs `localectl
    set-keymap de`: `/etc/vconsole.conf` has `KEYMAP=de`, `localectl status`
    reports `VC Keymap: de`, `/etc/xdg/labwc/environment` has
    `XKB_DEFAULT_LAYOUT=de` for new labwc sessions, `--system-json` reports
    `keyboard: de`, the card summary reads `de` with the Deutsch chip
    highlighted in red, and the green message `Keyboard layout set to
    Deutsch. It applies to new sessions.` shows (647 green pixels, UI diff
    1.55% vs the locale screenshot, saved as
    `yee-settings-system-keyboard.png`). The CLI rejects `set-keymap xx`
    (rc=1, `Unknown keyboard layout. Pick one of the listed layouts.`,
    keyboard stays `de`), and `set-keymap us` (rc=0) restores `KEYMAP=us`,
    `XKB_DEFAULT_LAYOUT=us`, and JSON `keyboard: us`;
62. the **NETWORK PROXY** card (below the fold): the test moves the pointer
    over the System pane (700, 450), scrolls the pane down with four mouse
    wheel notches, and takes a before screenshot. A mouse click on the proxy
    field (495, 408), Ctrl+A, typing `proxy.lab:8080` (the colon is sent as
    Shift+;), and a click on **Apply** (670, 408) writes
    `/etc/yeeyee/proxy.conf` (`http_proxy=http://proxy.lab:8080`,
    `https_proxy=http://proxy.lab:8080`) and `/etc/profile.d/yee-proxy.sh`;
    a new login shell (`bash -lc`) prints `http_proxy`, `https_proxy`,
    `HTTPS_PROXY` = `http://proxy.lab:8080` and `no_proxy` =
    `localhost,127.0.0.1,::1`; `--system-json` reports `proxy:
    http://proxy.lab:8080`, the card summary and field show that URL, and
    the green message `Proxy set to http://proxy.lab:8080. It applies to new
    login shells.` shows (697 green pixels, UI diff 0.80% vs the before
    screenshot, saved as `yee-settings-system-proxy.png`). The CLI rejects
    `ftp://proxy.lab:8080`, an empty value, and `not a url` (all rc=1,
    `Type a proxy like http://host:port.`) and keeps the saved proxy. A
    mouse click on **Clear** (742, 408) removes both files, a new login
    shell has empty `http_proxy` and `no_proxy`, `--system-json` reports
    `proxy: ""`, the field and summary read empty / `Not set`, and the green
    message `Proxy cleared. New login shells go direct.` shows (448 green
    pixels, UI diff 0.53% vs the applied screenshot, saved as
    `yee-settings-system-proxy-cleared.png`);
63. a mouse click on the **Hardware** row (236, 248) redraws the pane
    (screen diff 18.1% vs System; 54 accent pixels on the Hardware row, 0 on
    the System row; saved as `yee-settings-hardware.png`). The pane shows the
    CPU, memory, graphics, storage, and firmware rows;
64. a mouse click on the **Display** row (236, 386) redraws the pane (screen
    diff 19.1% vs Hardware; 54 accent pixels on the Display row, 0 on the
    Hardware row; saved as `yee-settings-display.png`). The pane shows the
    **SCREEN** card (`Virtual-1 · 1280 × 800 · scale 100%`, 22 mode chips
    with 1280 × 800 highlighted, and the **100%** / **75%** scale buttons),
    the **TOP BAR CLOCK** card, and the fact rows below them (1280 × 800,
    `wayland`, `software`, GPU, rendering);
65. the **TOP BAR CLOCK** buttons: the test clicks the Display row again
    (the proxy check left the window on the scrolled System pane; the pane
    switch resets the scroll position to the top), then clicks
    **Seconds** (580, 572) and waits 2.3 s. `/etc/yeeyee/display.conf` now
    has `clock_seconds=1` (`yee-settings --display-json`), the clock in the
    top bar reads `HH:MM:SS`, and the green message `Display settings
    changed.` appears (clock bright pixels in (1090, 6)-(1172, 46) 241 →
    331; the right-aligned group pushes the status pill left from x 981 to
    955; pane diff 0.63%, saved as `yee-settings-display-clock-seconds.png`).
    A second click returns to 223 pixels and pill x 981 (saved as
    `yee-settings-display-clock-off.png`). A click on **24-hour clock**
    (442, 572) switches to 12-hour time (`clock24=false`; the clock reads
    `11:05 PM`, 302 bright pixels, pill x 959; saved as
    `yee-settings-display-clock-12h.png`), and a second click switches back
    (`clock24=true`, 223 pixels, pill x 981; saved as
    `yee-settings-display-clock-24h.png`);
66. the **SCREEN** controls: `yee-settings --display-json` (with the session
    environment for `wlr-randr`) reports `Virtual-1`, 1280x800, scale 1.0,
    and 22 modes including 1024x768. A mouse click on the **1024 × 768**
    chip (588, 316) changes the labwc output mode: `--display-json` reports
    1024x768, the screendump is 1024x768, the green message `Display mode
    changed to 1024 × 768.` shows (419 green pixels; saved as
    `yee-settings-display-mode-1024.png`), and the Settings window keeps its
    screen position (its right edge is cut by the 1024-px screen). With the
    pointer mapped over the 1024x768 screen, a click on the **1280 × 800**
    chip (778, 316, the same screen position) restores the mode:
    `--display-json` reports 1280x800, the screendump is 1280x800, and the
    green message `Display mode changed to 1280 × 800.` shows (430 green
    pixels; saved as `yee-settings-display-mode-back.png`). A mouse click on
    **75%** (468, 462) sets the output scale to 0.75: the desktop and the
    Settings window redraw at 0.75 size (screen diff 36.2% vs 100%, 140
    green pixels in the 0.75-scaled message box for `Display scale changed
    to 75%.`; saved as `yee-settings-display-scale-75.png`). A click on
    **100%** at the scaled position (300, 347 = 0.75 × (400, 462)) restores
    scale 1.0: the screendump matches the restored-mode screenshot (0.20%
    diff) and the first Display pane screenshot (0.27% diff; saved as
    `yee-settings-display-scale-back.png`). The check requires every state
    from `--display-json`, the screendump sizes, and the green message
    pixels; if a click left another mode or scale, the test sets 1280x800 at
    scale 1 back through `wlr-randr` so the later checks run on the expected
    screen;
67. a mouse click on the **Audio** row again opens the Audio pane at 40%.
    `wpctl set-volume @DEFAULT_AUDIO_SINK@ 0.25` from the serial shell leaves
    the pane unchanged; a mouse click on **Refresh** (1072, 136) in the
    Settings header re-reads the sink: the pane shows 25%, the meter green
    fill drops from 2332 to 1452 pixels, 114 pixels of the "Updated" time
    change, and the screen diff is 0.34% (saved as
    `yee-settings-audio-refresh-before.png` and
    `yee-settings-audio-refresh.png`). Setting the sink back to 0.40 from the
    shell and clicking **Refresh** again restores 40% and 2332 green pixels
    (25 timestamp pixels changed, saved as
    `yee-settings-audio-refresh-restored.png`);
68. the **F5** key in the Settings window (no mouse click): with the Audio
    pane at 40%, `wpctl set-volume @DEFAULT_AUDIO_SINK@ 0.25` from the serial
    shell leaves the pane at 40% (saved as
    `yee-settings-audio-f5-before.png`); pressing **F5** re-reads the sink:
    the pane shows 25%, the meter green fill drops from 2332 to 1452 pixels,
    the red Audio selection accent stays on the Audio row (at least 30 accent
    pixels in both F5 screenshots), 61 pixels of the
    "Updated" time change, and the screen diff is 0.11% (saved as
    `yee-settings-audio-f5.png`). Compared with the Refresh-button screenshot
    at the same 25% volume, 36 pixels inside the "Updated" time box differ
    (the new time) and 0 pixels outside it differ inside the Settings window
    frame `(139, 82, 1140, 667)` (the desktop clock in the top bar is outside
    the frame and can tick between the two screenshots). Setting the sink back to
    0.40 and pressing **F5** again restores 40% and 2332 green pixels (29
    timestamp pixels changed, saved as `yee-settings-audio-f5-restored.png`).
    Alt+F4 closes Settings and `yee-wifi-sim stop` removes the simulated
    radios;
69. the hardware test kit: `systemctl is-active getty@tty2.service` reports
    `active` (the text console on tty2 for physical-machine runs). From the
    serial shell the test runs `/usr/local/bin/yee-hw-report --tone
    /tmp/yee-hw-kit` while the desktop session is up. The command exits 0 and
    writes `/tmp/yee-hw-kit/yee-hw-report-<timestamp>/report.md`,
    `hardware.json`, and `logs/`. The test reads `hardware.json` and
    `report.md` back over the serial console, saves the report as
    `hardware-kit-report.md`, and requires: `hardware.json` is valid `yee-hwd`
    JSON (schema 1, `tool` `yee-hwd`, CPU cores, a GPU, an audio card, the DMI
    vendor and product) and the product name appears in `report.md`;
    `report.md` has all 18 sections (tester notes, yee-hwd summary, system
    identity, PCI, USB, network devices/addresses/Wi-Fi scan/DNS and ping
    probe, audio ALSA/PipeWire status/default volumes/test tone, rendering
    GPU/DRM/compositor processes/DRM messages, bundle files); the report
    shows the DMI `Machine:` line, interface `enp0s2` with `10.0.2.15`, the
    `Built-in Audio Analog Stereo` sink, the `--tone` result `pw-play rc=0`
    for the 440 Hz tone, and the rendering facts `WLR_RENDERER=pixman`
    (software rendering), `/dev/dri`, and a DRM connector with
    `status=connected` and mode `1280x800` (QEMU names it `card1-Virtual-1`);
    and all 23 log files exist in `logs/` (see Recorded result for the
    measured values);
70. a mouse click on **Restart** in the Power panel (opened by clicking
    **Power** in the dock, saved as `yee-power-panel-restart.png`) calls
    `systemctl reboot`. The check requires the systemd reboot target
    ("Reached target System Reboot", "Finished System Reboot") and the
    kernel line `reboot: Restarting system` within 30 s, a running QEMU
    process, the release marker and serial shell banner on the second boot,
    the login screen again (`yee-lockscreen` running, `yee-shell` not
    running, `YEEYEEOS_LOGIN_READY` in the new boot's journal, saved as
    `yee-login-restarted.png`), a second sign-in after a mouse click on the
    password field plus `root`/`yeeyee` (`YEEYEEOS_LOGIN_SUCCESS`),
    `yee-shell` back, the greeter gone, and the desktop restored (diff 0.0%
    vs the first desktop, saved as `yee-desktop-restarted.png`);
71. as the final check, a mouse click on **Power** in the dock opens the Power
    panel (saved as `yee-power-panel-poweroff.png`), a mouse click on
    **Power off** calls `systemctl poweroff`, and the VM shuts down cleanly:
    QEMU exits with code 0 in 3.9 s, and the serial console (after terminal
    color codes are removed) shows the systemd power-off target ("Reached
    target System Power Off", "Finished System Power Off") and ends in
    `reboot: Power down`.

Artifacts go to `build/iso-test-artifacts/` (serial log, JSON results, PPM/PNG
screenshots).

### Recorded result (2026-12-30, 0.7.0)

- `tests/test-iso-boot.py`: **71/71 checks passed in 1141.74 s** with KVM and
  OVMF, Linux 7.3.11-arch1-2 x86_64, hostname `yee-live`, ISO label/UUID
  `2026-01-01-00-00-00-00`, desktop 1280x800, `compositor=labwc`,
  `shell=yee-shell`, `platform=wayland`, Qt Quick software backend.
- Login manager: `yee-login` starts labwc with `/etc/yee-login/labwc/rc.xml`
  and `yee-lockscreen --login --result /run/user/0/yee-login.result`.
  `YEEYEEOS_LOGIN_READY ... user=root accounts=root,yee` appears in the
  journal, and the login screen renders with the session-picker chips `root`
  (selected) and `yee` above the focused password field (lit=55.43%,
  accent=0.44%, saved as `yee-login.png`). A mouse click outside unfocuses
  the field (diff 0.17%) and typing "wrong" plus Enter is ignored; a mouse
  click on the field focuses it (diff 0.17%), and the wrong password then
  produces `YEEYEEOS_LOGIN_FAILED` and an error (diff 1.97% vs the login
  screen).
- Multi-user session picker: `seatd.service` is active (`/run/seatd.sock`
  root:seat) and `/etc/passwd` has `yee` (uid 1000, `/home/yee`, groups
  `seat,audio,video,input,render`). A mouse click on the `yee` chip switches
  the login screen to yee (avatar R→Y, diff 2.43% vs the root screen, saved
  as `yee-login-yee.png`). `yeeyee` (root's password) is rejected for `yee`
  (`YEEYEEOS_LOGIN_FAILED ... mode=login user=yee`, error diff 1.97%, saved
  as `yee-login-yee-error.png`), and `yeeuser` is accepted
  (`YEEYEEOS_LOGIN_SUCCESS ... user=yee`, `YEEYEEOS_SESSION_USER user=yee
  uid=1000`); the greeter exits and `yee-session` runs as yee. `labwc`,
  `yee-shell`, `pipewire`, and `wireplumber` are owned by `yee`; `yee-shell`
  has `HOME=/home/yee`, `USER=yee`, `LOGNAME=yee`,
  `XDG_RUNTIME_DIR=/run/user/1000` (owned by `yee`, mode 700), the session
  bus `unix:path=/run/user/1000/bus`, and `LIBSEAT_BACKEND=seatd`; the
  `yee-shell` journal carries `YEEYEEOS_SHELL_READY version=0.7.0`, and the
  yee desktop renders (lit=26.29%, accent=0.35%, saved as
  `yee-desktop-yee.png`).
- Per-user settings as `yee`: `yee-settings --system-json` as `yee` reports
  `"perUser": true` (keyboard `us`, proxy empty, time zone `UTC`), and
  `set-hostname yee-nope`, `set-timezone Europe/Berlin`, and
  `set-locale de_DE.UTF-8` are refused with `System-wide changes need the
  root account.` (hostname stays `yee-live`, time zone `UTC`, no `LANG=` or
  `KEYMAP=` change). F10 then Enter opens YeeYee Settings as `yee` (window
  diff 30.93%, owner `yee`). A click on the **Deutsch** chip writes
  `/home/yee/.config/yeeyee/keyboard.conf` (`layout=de`, owner `yee:yee`),
  leaves `/etc/vconsole.conf` unchanged (`KEYMAP=de` lines 0), shows the
  green message "Keyboard layout set to Deutsch. It applies to new
  sessions of this user." (769 green pixels, UI diff 0.48%, saved as
  `yee-settings-yee-keyboard.png`), and JSON reports keyboard `de`. The
  proxy field plus **Apply** writes `/home/yee/.config/yeeyee/proxy.conf`
  (`http_proxy`/`https_proxy` = `http://proxy.lab:8080`, owner `yee:yee`),
  does not write `/etc/yeeyee/proxy.conf` or `/etc/profile.d/yee-proxy.sh`,
  shows the green message "Proxy set to http://proxy.lab:8080. It applies
  to new sessions of this user." (781 green pixels, UI diff 11.55%, saved
  as `yee-settings-yee-proxy.png`), and JSON reports the URL; the CLI
  rejects `ftp://proxy.lab:8080` and an empty proxy. A click on the
  **24-hour clock** button in the Display pane writes
  `/home/yee/.config/yeeyee/display.conf` (`clock24=0`, owner `yee:yee`),
  leaves `/etc/yeeyee/display.conf` without `clock24=0`, switches the yee
  top bar clock to 12-hour format (224 → 296 bright pixels, the
  "Wayland · labwc" pill moves from x 981 to 959, saved as
  `yee-settings-yee-clock.png`), and JSON reports `clock24=false`,
  `perUser=true`, path `/home/yee/.config/yeeyee/display.conf`. As `yee`,
  the Audio pane reports the yee session's sink (available, 1 output) and
  the Display pane's `wlr-randr` shows 1280x800 at scale 1. Alt+F4 closes
  Settings back to the desktop (diff 0.23%, saved as
  `yee-desktop-yee-after-settings.png`).
- Second yee session and return to login: from the serial console the test
  runs `pkill -TERM -u yee`: `YEEYEEOS_SESSION_END user=yee` is logged, the
  login screen returns (`YEEYEEOS_LOGIN_READY` again, diff 0.11% vs the
  first login screen, saved as `yee-login-returned.png`), and no `yee`
  process remains. A mouse click on the `yee` chip and yee's password start
  a second yee session (saved as `yee-login-yee-second.png`): `yee-shell`'s
  environment has `http_proxy`, `https_proxy`, `HTTP_PROXY`, and
  `HTTPS_PROXY` = `http://proxy.lab:8080`, the user labwc environment file
  `/home/yee/.config/labwc/environment` has `XKB_DEFAULT_LAYOUT=de` on one
  line, the yee desktop renders at 1280x800, and the top bar clock shows
  the 12-hour format (224 → 321 bright pixels, saved as
  `yee-desktop-yee-peruser.png`). `pkill -TERM -u yee` ends the second
  session: the login screen returns and no `yee` process remains.
- Root sign-in after the yee sessions: a mouse click on the `root` chip and
  on the password field plus `root`/`yeeyee` gives `YEEYEEOS_LOGIN_SUCCESS
  ... user=root`; the greeter exits, `yee-session` starts as root
  (`YEEYEEOS_SESSION_START ... user=root`), and `yee-shell` runs as `root`.
- Lock screen: Super+L starts `yee-lockscreen`; `YEEYEEOS_LOCK_ACTIVE` is
  logged, F10 does not open the Start launcher, and the lock screen renders
  (diff 49.7% vs desktop, lit=54.31%, accent=0.23%). A click outside
  unfocuses the field (diff 0.17%) and typing is ignored; a click on the
  field plus a wrong password gives `YEEYEEOS_LOCK_FAILED` with an error
  (diff 2.17%) and stays locked; a click on the field plus `yeeyee` gives
  `YEEYEEOS_LOCK_UNLOCKED` and the desktop returns (diff 0.0%).
- Mouse paths: a click on dock **Power** opens the Power panel (diff 4.4%
  vs desktop); a click on **Lock** in the panel shows the lock screen (diff
  49.7%) and a click on the password field plus the password restores the
  desktop (diff 0.0%). A click on dock **Start** opens the Start launcher
  (diff 16.6%); a click on its **Settings** row opens YeeYee Settings (diff
  30.9%). A click on dock **Settings** opens Settings (diff 31.4%) and leaves
  the window open for the titlebar checks; a click on dock **Files** opens
  Files (diff 11.8%) and leaves it open for the Files checks. In the Network pane, a click on
  **Disconnect** drops `enp0s2` (UI diff 16.6%), a click on **Connect**
  brings DHCP back (UI diff 0.8%), and clicks on the Wi-Fi radio button turn
  it off (UI diff 0.8%) and on again (UI diff 0.05%). The result message is
  a fixed bar above the scrolling pane and shifts the pane down 45 px while
  it is shown; the test uses the shifted coordinates. The pane lists only
  managed Ethernet and Wi-Fi devices, so the simulated access point radio,
  the P2P companion, and the `hwsim0` monitor do not appear as cards.
- YeeYee Files operations: on a `/root/lab` fixture (`docs/inner.txt`,
  `notes.txt`, `draft.txt`, `temp.txt`, `trashme.txt`, `undo.txt`), a Home
  click and a click on the
  `lab` row plus Enter opened the folder, and a click on `notes.txt` showed
  its text preview (496 bright pixels, saved as `yee-files-lab.png`). F2
  opened the Rename dialog (diff 53.6%, 3460 red button pixels), and the
  typed name `renamed.txt` plus Enter renamed the file on disk (old name
  gone, content kept) with the green status `Renamed notes.txt to
  renamed.txt` (424 green pixels). Copy… with the typed destination
  `/root/lab/docs` and a click on the dialog Copy button copied
  `renamed.txt` into `docs` (453 green pixels); a second Copy… on the `docs`
  folder with `/root` copied the folder recursively (`/root/docs` got
  `inner.txt` and `renamed.txt`; 231 green pixels, diff 0.12%). Move… on
  `draft.txt` with `/root/lab/docs` and Enter moved it (`move me` in
  `docs/draft.txt`, source gone; 405 green pixels, diff 2.23%). The Delete
  key on `temp.txt` opened the confirmation dialog, and a click on its
  Delete button removed the file (236 green pixels, diff 0.33%). A click on
  `trashme.txt` plus the toolbar **Trash** button moved it to
  `/root/.local/share/Trash/files/trashme.txt` with a `.trashinfo`
  (`Path=/root/lab/trashme.txt`, `DeletionDate=`; 336 green pixels, saved as
  `yee-files-trash.png`), and a click on **Undo** restored it and removed
  both Trash entries (318 green pixels, diff 3.49%, saved as
  `yee-files-undo-trash.png`). A click on `renamed.txt` plus a Ctrl+click on
  `undo.txt` selected both; Copy… to `/root/lab/docs` then opened the
  Replace prompt for the existing `renamed.txt` (diff 54.2%, 3468 red button
  pixels, saved as `yee-files-replace-dialog.png`). **Replace** copied
  `undo.txt` and replaced `docs/renamed.txt`, moving the old copy to the
  Trash (424 green pixels, saved as `yee-files-replaced.png`); **Ctrl+Z**
  removed `docs/undo.txt` and restored the old `docs/renamed.txt` from the
  Trash (298 green pixels, diff 0.11%, saved as
  `yee-files-undo-replace.png`). A drag of `undo.txt` (row 3) onto the
  `docs` folder row (row 0) moved it into `docs` (390 green pixels, diff
  2.10%, saved as `yee-files-dragged.png`). A rubber band dragged from the
  empty list area across `renamed.txt` and `trashme.txt` (5.54% mid-drag
  diff, 37,400 changed pixels) selected both rows; **Trash** moved both to
  the Trash in one step (`Moved 2 items to Trash`, 279 green pixels, diff
  4.05%) and **Ctrl+Z** restored both and removed both Trash entries (261
  green pixels, diff 3.41%). Dragging `renamed.txt` onto the `docs` folder
  row while `docs/renamed.txt` existed opened the **Replace existing item?**
  prompt (diff 53.2%, 3464 red button pixels) instead of a red status;
  **Replace** put the dragged file (`root copy`) at `docs/renamed.txt` and
  moved the old copy to the Trash (488 green pixels, diff 52.9%), and
  **Ctrl+Z** restored both files and removed the Trash entry (362 green
  pixels, diff 0.31%). The Delete key on `trashme.txt` opened the dialog
  `Delete "trashme.txt"? You can restore it with Undo.` (3508 red button
  pixels); **Delete** removed the file from the folder while it waited in
  `~/.local/share/yee-files/undo/trashme.txt` (not in the Trash; 268 green
  pixels), and **Undo** restored it with its content and removed the held
  copy (343 green pixels, diff 3.43%). A mouse click on **New folder**
  opened the dialog (`Folder name in "/root/lab"`, 3523 red button pixels,
  diff 53.5%, saved as `yee-files-new-folder-dialog.png`); the typed name
  `projects` plus Enter created `/root/lab/projects` (4 items, `projects`
  selected with the folder preview, green `Created folder projects`, 295
  green pixels, diff 53.0%, saved as `yee-files-new-folder.png`), and
  **Ctrl+Z** removed the empty folder again (3 items, green `Undid new
  folder of projects.`, 342 green pixels, diff 3.48%, saved as
  `yee-files-new-folder-undo.png`). A mouse click on the header search box
  plus `inner` and Enter searched below `/root/lab`: the header read
  **SEARCH RESULTS** (`1 match · Esc clears`), the one row showed
  `inner.txt` with `/root/lab/docs`, and the green status read `Found 1
  item matching "inner" in /root/lab` (467 green pixels, diff 0.85%, saved
  as `yee-files-search.png`). A click on the result previewed `inside docs`
  (387 bright pixels, saved as `yee-files-search-preview.png`), and Enter
  opened `/root/lab/docs` with `inner.txt` selected and the search box
  cleared (387 bright pixels, diff 5.6%, saved as
  `yee-files-search-revealed.png`). Closing Files with Alt+F4 removed
  the session undo folder. All results were checked on disk from the serial
  shell.
- Titlebar buttons and mouse window management: the focused window frame is
  measured from the red 1 px border of the YeeYee theme, and the titlebar
  button centers are `x1-75` (iconify), `x1-45` (maximize), and `x1-15`
  (close) at `y0+13`. A click on **maximize** fills the usable area between
  top bar and dock (screen diff 33.0% vs the window, light glyph pixels 14,
  42, 13 in the button boxes, saved as `yee-settings-maximized.png`); a
  second click restores the frame `(139, 82, 1140, 667)` (diff 0.41%). A
  click on **iconify** hides the window (diff 0.03% vs desktop, process still
  running, saved as `yee-settings-minimized.png`); **Alt+Tab** brings it back
  to the same frame (diff 0.49%). A titlebar drag (+60, +15) moves the frame
  to `(199, 96, 1200, 681)` (diff 20.1%, saved as
  `yee-settings-moved.png`); a drag on the right edge 2 px outside the frame
  by (-120, 0) resizes it to `(199, 96, 1080, 681)`. In the 120 px strip the
  window gave up (x 1082..1198, y 99..678) 36703 pixels change vs the moved
  window and 0 pixels differ from the desktop screenshot (screen diff 4.9%,
  saved as `yee-settings-resized.png`). The titlebar **close** button exits
  `yee-settings` and the desktop returns (diff 0.0%, saved as
  `yee-settings-titlebar-close.png`).
- Window snapping and corner resizing: after the titlebar Close check the
  test reopens Settings with Super+Return (frame `(139, 82, 1140, 667)`,
  1002x586 px). A titlebar drag to x 1276 (within 10 px of the right edge,
  far from a corner) snaps the window to the right half of the usable area,
  `(640, 52, 1279, 697)` (diff 19.8% vs desktop, saved as
  `yee-settings-snap-right.png`). Dragging the snapped titlebar center to
  (458, 95) restores the centered window `(138, 82, 1139, 667)` (diff
  2.47% vs the reopened window from a 1 px shift, saved as
  `yee-settings-snap-unsnapped.png`); the unsnap drags keep the pointer
  grab offset from the old window origin. The same drag to the left edge
  snaps it to the left half `(0, 52, 639, 697)` (diff 21.0%, saved as
  `yee-settings-snap-left.png`). A drag ending at (4, 56), within 50 px
  (`cornerRange`) of the top-left corner, snaps it to a quarter of the
  usable area, `(0, 52, 639, 374)` (diff 9.8%, saved as
  `yee-settings-snap-corner.png`), and dragging the quarter's titlebar to
  (458, 85) returns it to `(138, 81, 1139, 666)`. A drag ending at the top
  edge (640, 56) maximizes the window (`topMaximize`): the red border is
  gone, the glyph pixels at the three titlebar buttons are 14, 42, 13, and
  the screen differs 46.1% from the desktop (saved as
  `yee-settings-snap-top.png`); a click on the maximize button at (1235,
  64) restores the centered frame `(138, 81, 1139, 666)` (diff 30.3% vs
  desktop, saved as `yee-settings-snap-restored.png`). A drag on the
  bottom-right corner (2 px outside the frame) by (-80, -40) resizes both
  width and height to `(138, 81, 1059, 626)`; the vacated right strip
  (x 1061..1137, y 84..623) has 20812 changed pixels vs the restored
  window and 0 vs the desktop, and the vacated bottom strip (x 141..1056,
  y 628..664) has 6717 changed pixels and 0 vs the desktop (saved as
  `yee-settings-corner-resized.png`). A drag on the top-left corner by
  (+40, +20) moves that corner only to `(178, 101, 1059, 626)`; the
  vacated top strip (x 181..1056, y 83..99) has 966 changed pixels and the
  vacated left strip (x 140..176, y 103..623) has 5318 changed pixels,
  with 0 pixels vs the desktop in both (saved as
  `yee-settings-corner-resized-tl.png`). The Settings QML sets
  `minimumWidth: 820` and `minimumHeight: 460`, so the drags stay above
  the minimum size (early probes showed a drag that would go below it
  stops at the minimum). Alt+F4 closes the window and the desktop returns
  before the Files checks.
- Simulated Wi-Fi (`yee-wifi-sim`): `mac80211_hwsim radios=2` creates
  `wlan0` (managed by NetworkManager) and `wlan1`; `hostapd` runs a WPA2-PSK
  access point `YeeYee-Lab` (`yeeyee-wifi-pass`) on `wlan1`; `dnsmasq` hands
  out `192.168.60.10-50/24`. A click on **Scan** rescans through `nmcli`
  (`--rescan yes`): the network is listed with signal 100% and security
  WPA2, and the green result message "Wi-Fi scan complete." appears in the
  fixed bar above the list (254 accent pixels, screen diff 16.0%, saved as
  `yee-settings-wifi-scan.png`). Four mouse wheel notches scroll the pane
  (`yee-settings-wifi-scrolled.png`); a click on the `YeeYee-Lab` row opens
  the join form and scrolls it into view (diff 13.4%, saved as
  `yee-settings-wifi-join.png`). Typing `wrongpass` in the password field
  and clicking **Connect** fails: `nmcli` exits with an error, `wlan0` stays
  disconnected, the form stays open, and the red message bar shows the error
  (2077 red pixels, saved as `yee-settings-wifi-join-failed.png`). Clearing
  the field (End + Backspace) and typing `yeeyee-wifi-pass` joins the
  network: `wlan0` is connected as `YeeYee-Lab` with IPv4
  `192.168.60.18/24`, the Wi-Fi entry is `in_use`, and the green message
  reads `Joined Wi-Fi network "YeeYee-Lab".` (431 green pixels, diff 13.5%,
  saved as `yee-settings-wifi-joined.png`). Alt+F4 then closes Settings and
  `yee-wifi-sim stop` unloads the simulated radios.
- Audio pane: a click on the **Audio** row in the Settings sidebar shows
  the volume card at the top of the pane (saved as
  `yee-settings-audio-pane.png`): sink `Built-in Audio Analog Stereo`,
  `40%`, a green level meter, and **Volume down**, **Volume up**, and
  **Mute** (the read-only fact rows sit below the card). A click on
  **Volume down** takes `wpctl get-volume @DEFAULT_AUDIO_SINK@` from 0.40 to
  0.35; a click on **Volume up** returns it to 0.40 (meter green fill 2332 →
  2044 → 2332 pixels, screen diffs 0.49% and 0.67%, saved as
  `yee-settings-audio-volume-down.png` and
  `yee-settings-audio-volume-up.png`). A click on **Mute** sets the mute
  flag, turns the meter grey and the state text red "Muted", and swaps the
  button to a red **Unmute** (diff 0.50%, saved as
  `yee-settings-audio-muted.png`); a second click clears the mute flag,
  restores the green fill, and leaves the volume at 0.40 (diff 0.50%, saved
  as `yee-settings-audio-unmuted.png`). The test reads `wpctl` from the
  serial shell with `XDG_RUNTIME_DIR` set to the session's PipeWire socket
  directory. No sound was played or recorded; only the sink state from
  `wpctl` was checked.
- Output-device picker and hot-plug watch: the test creates a PipeWire null
  sink (`yee_lab_output`, description `YeeYee Lab Output`, node 58) with
  `pw-cli create-node` from the serial shell and waits 3.6 s without
  clicking anything; the **OUTPUT DEVICES** list (hot-plug watch, 1.5 s
  timer) then shows the built-in HDA sink with the green **Default** badge
  (120 green pixels) and the lab sink below it (0 green pixels). A click on
  the lab row makes it the default output through WirePlumber (`wpctl
  inspect @DEFAULT_AUDIO_SINK@` → `yee_lab_output`; `yee-settings
  --audio-json` lists 2 outputs with `is_default` on the lab sink; pane at
  100%, "Default output changed."; badge moved, 0 / 120 green pixels, UI
  diff 3.86%). A click on the built-in row makes the HDA sink the default
  again (40%, badge back, 120 / 0 green pixels, UI diff 5.96%).
  `pw-cli destroy 58` removes the null sink; 3.5 s later the lab row
  disappears from the pane without a click (title band bright pixels 485 →
  0, UI diff 9.15%, saved as `yee-settings-audio-output-gone.png`) and
  `--audio-json` lists only the built-in sink. The second output was a
  PipeWire null sink, not real sound hardware.
- Input volume and application mixer: the default source
  `alsa_input.pci-0000_00_03.0.analog-stereo` starts at `wpctl` volume 1.00;
  a click on the input **Volume down** gives 0.95 and **Volume up** returns
  it to 1.00 (input meter green pixels 5844 → 5556 → 5844, UI diffs 0.37%
  and 0.58%). A click on input **Mute** sets the source mute flag (meter
  grey, 0 green pixels, red "Muted" text, red **Unmute** button, diff
  1.13%) and a second click clears it (5844 green pixels, diff 0.84%). The
  test then starts `pw-cat -p` on a generated silent WAV file from the
  serial shell: the hot-plug watch lists the stream under **APPLICATIONS**
  as `pw-cat` with 100%, **Vol -**, **Vol +**, and **Mute** (701 bright
  pixels, UI diff 2.25%); **Vol -** takes the stream to 0.95, **Vol +**
  returns it to 1.00, **Mute** sets and **Unmute** clears the stream mute
  flag (`wpctl get-volume <node>`). After `pkill -x pw-cat` the stream list
  is empty again and the row is gone (UI diff 2.42%).
- Settings panes and Refresh: clicks on the **System**, **Hardware**, and
  **Display** rows in the Settings sidebar redraw the pane and move the red
  selection accent to the clicked row (screen diffs 13.5%, 18.1%, and 19.1%
  vs the previous pane; 54 accent pixels on the clicked row and 0 on the
  previous row; saved as `yee-settings-system.png`,
  `yee-settings-hardware.png`, `yee-settings-display.png`).
- System computer name: a click on the **COMPUTER NAME** field, Ctrl+A, the
  typed name `yee-lab`, and a click on **Apply** change the hostname through
  `hostnamectl`: `/proc/sys/kernel/hostname` and `yee-settings --system-json`
  both report `yee-lab`, the green message `Computer name changed.` shows
  (289 green pixels, UI diff 0.23%, saved as
  `yee-settings-system-hostname.png`), and the CLI action restores
  `yee-live` (rc=0).
- Regional settings: a click on the Europe/Berlin chip in the System pane's
  REGIONAL card sets the time zone through `timedatectl` (`--system-json`
  `Europe/Berlin`, `date +%Z` CET/CEST, `/etc/localtime` →
  `../usr/share/zoneinfo/Europe/Berlin`, green `Time zone changed to
  Europe/Berlin.` with 414 green pixels, UI diff 0.73%, saved as
  `yee-settings-system-timezone.png`); a click on the America/Chicago chip
  sets US Central time (`--system-json` `America/Chicago`, `date +%Z` CST
  in winter or CDT in summer, `/etc/localtime` →
  `../usr/share/zoneinfo/America/Chicago`, green `Time zone changed to
  America/Chicago.` with 445 green pixels, UI diff 0.81%, saved as
  `yee-settings-system-cst.png`); a click on the Deutsch chip sets
  `LANG=de_DE.UTF-8` through `localectl` (`/etc/locale.conf`, `locale -a`
  lists `de_DE.utf8`, time zone still `America/Chicago`, green `Language set
  to Deutsch. It applies to new sessions.` with 579 green pixels, UI diff
  0.60%, saved as `yee-settings-system-locale.png`). The CLI rejects
  `Mars/Olympus` and `xx_XX.UTF-8` (exit 1) and restores `UTC` / `C.UTF-8`
  (exit 0, `/etc/localtime` → `../usr/share/zoneinfo/UTC`, `date +%Z` UTC).
- Keyboard layout and network proxy: the KEYBOARD card's Deutsch chip click
  runs `localectl set-keymap de`: `/etc/vconsole.conf` has `KEYMAP=de`,
  `localectl status` reports `VC Keymap: de`, `/etc/xdg/labwc/environment`
  has `XKB_DEFAULT_LAYOUT=de`, `--system-json` reports `keyboard: de`, the
  card summary reads `de`, and the green message `Keyboard layout set to
  Deutsch. It applies to new sessions.` shows (647 green pixels, UI diff
  1.55%, saved as `yee-settings-system-keyboard.png`). The CLI rejects
  `set-keymap xx` (exit 1, keyboard stays `de`) and restores `us` (exit 0,
  `KEYMAP=us`, `XKB_DEFAULT_LAYOUT=us`, JSON `keyboard: us`). The mouse
  wheel scrolls the System pane down to the NETWORK PROXY card; a click on
  the proxy field, Ctrl+A, the typed value `proxy.lab:8080`, and a click on
  **Apply** write `/etc/yeeyee/proxy.conf` (`http_proxy=` / `https_proxy=` =
  `http://proxy.lab:8080`) and `/etc/profile.d/yee-proxy.sh`; a new login
  shell (`bash -lc`) prints `http_proxy` / `https_proxy` / `HTTPS_PROXY` =
  `http://proxy.lab:8080` and `no_proxy=localhost,127.0.0.1,::1`;
  `--system-json` reports `proxy: http://proxy.lab:8080`, the card summary
  and field show the URL, and the green message `Proxy set to
  http://proxy.lab:8080. It applies to new login shells.` shows (697 green
  pixels, UI diff 0.80%, saved as `yee-settings-system-proxy.png`). The CLI
  rejects `ftp://proxy.lab:8080`, an empty value, and `not a url` (exit 1,
  saved proxy kept). A click on **Clear** removes both files, a new login
  shell has empty `http_proxy` and `no_proxy`, `--system-json` reports
  `proxy: ""`, the summary reads `Not set`, and the green message `Proxy
  cleared. New login shells go direct.` shows (448 green pixels, UI diff
  0.53%, saved as `yee-settings-system-proxy-cleared.png`).
- Top-bar clock: clicks on the Display pane's **Seconds** and **24-hour
  clock** buttons write `/etc/yeeyee/display.conf` and the shell clock
  follows within a second: Seconds on shows `HH:MM:SS` (clock bright pixels
  241 → 331, the right-aligned status pill moves left from x 981 to 955,
  pane diff 0.63%, saved as `yee-settings-display-clock-seconds.png`), off
  returns to 223 pixels and pill x 981, 24-hour off shows `11:05 PM` (302
  pixels, pill x 959, saved as `yee-settings-display-clock-12h.png`), and on
  again returns to 223 pixels and pill x 981.
- Display mode and scale: the Display pane's **SCREEN** card showed
  `Virtual-1 · 1280 × 800 · scale 100%` with 22 mode chips. A click on the
  1024 × 768 chip changed the labwc output to 1024x768 (screendump
  1024x768, green message 419 pixels, saved as
  `yee-settings-display-mode-1024.png`); a click on the 1280 × 800 chip
  restored 1280x800 (green message 430 pixels, saved as
  `yee-settings-display-mode-back.png`). A click on 75% set scale 0.75
  (desktop diff 36.2%, green message 140 pixels, saved as
  `yee-settings-display-scale-75.png`), and a click on 100% at the scaled
  position restored scale 1.0 (0.20% diff vs the restored-mode screenshot,
  0.27% vs the pane screenshot, saved as
  `yee-settings-display-scale-back.png`).
- Refresh and F5: from the Audio pane at 40%, `wpctl set-volume
  @DEFAULT_AUDIO_SINK@ 0.25` from the serial shell leaves the pane unchanged;
  a click on **Refresh** in the header shows 25% (meter green fill 2332 →
  1452 pixels, 114 pixels of the "Updated" time changed, screen diff 0.34%,
  saved as `yee-settings-audio-refresh-before.png` and
  `yee-settings-audio-refresh.png`). Setting the sink back to 0.40 and
  clicking **Refresh** again restores 40% (2332 green pixels, 25 timestamp
  pixels changed, saved as `yee-settings-audio-refresh-restored.png`).
- F5 refresh: with the Audio pane still at 40%, `wpctl
  set-volume @DEFAULT_AUDIO_SINK@ 0.25` from the serial shell leaves the
  pane at 40% (`yee-settings-audio-f5-before.png`). Pressing **F5** (QMP
  `send-key` `f5`, no mouse click) re-reads the sink: the pane shows 25%
  (meter green fill 2332 → 1452 pixels, 61 timestamp pixels changed, screen
  diff 0.11%, saved as `yee-settings-audio-f5.png`), the red Audio selection
  accent stays on the Audio row (at least 30 accent pixels in both F5
  screenshots), and compared with the Refresh-button screenshot at the same
  25% volume 36 pixels inside the "Updated" time box differ and 0 pixels
  outside it differ (the comparison covers the Settings window frame
  `(139, 82, 1140, 667)`; an earlier run in which the desktop clock in the
  top bar ticked to the next minute showed 92 changed pixels in the top-bar
  clock and 0 inside the window outside the time box). Setting the sink back to 0.40 and pressing
  **F5** again restores 40% (2332 green pixels, 29 timestamp pixels changed,
  saved as `yee-settings-audio-f5-restored.png`). The first run of this check
  failed: after the Wi-Fi join form typed in the password field and closed,
  the hidden field kept keyboard focus, so F5 was not delivered. The QML fix
  adds `handleKey()` on the content item (keys unhandled by a focused child
  reach it) and returns focus to `keyCatcher` when a pane switches or the
  join form closes.
- Hardware test kit: `getty@tty2.service` is active. Running
  `/usr/local/bin/yee-hw-report --tone /tmp/yee-hw-kit` from the serial shell
  with the desktop session up exits 0 and writes
  `/tmp/yee-hw-kit/yee-hw-report-20261231-013218/`: `report.md` (27,628
  characters, all 18 sections; saved in the artifacts as
  `hardware-kit-report.md`), `hardware.json`, and 23 files in `logs/`.
  `hardware.json` parses as `yee-hwd` JSON (schema 1, vendor `QEMU`, product
  `Standard PC (Q35 + ICH9, 2009)`, 2 CPU cores, 1 GPU, 1 audio card) and the
  product name appears in the report. The report shows the DMI `Machine:`
  line, `enp0s2` with `10.0.2.15`, the `Built-in Audio Analog Stereo` sink,
  the `--tone` result `pw-play rc=0` for the 440 Hz test tone, and
  `WLR_RENDERER=pixman` with a connected `1280x800` DRM connector
  (`card1-Virtual-1`). The container audio device has no output
  (`-audiodev none`), so the tone was not audible in QEMU; the command exit
  code and the report were checked. A copy of the report is in
  `docs/test-evidence/hardware/qemu-0.7.0-sample-report.md`.
- Restart: a click on **Power** in the dock opens the Power panel (saved as
  `yee-power-panel-restart.png`) and a click on **Restart** runs
  `systemctl reboot`. Within 5.1 s the serial console shows "Reached target
  System Reboot", "Finished System Reboot", and `reboot: Restarting
  system`, and QEMU stays alive (the test runs QEMU without `-no-reboot`).
  The live ISO boots a second time (release marker and serial shell banner
  again, `YEEYEEOS_LOGIN_READY` in the new boot's journal) to the login
  screen (saved as `yee-login-restarted.png`); a mouse click on the password
  field plus `root`/`yeeyee` signs in again (`YEEYEEOS_LOGIN_SUCCESS`),
  `yee-shell` starts, the greeter exits, and the desktop matches the first
  desktop (diff 0.0%, saved as `yee-desktop-restarted.png`).
- Power off: the final check clicks **Power** in the dock (Power panel open,
  saved as `yee-power-panel-poweroff.png`) and then
  **Power off** in the panel. QEMU exits with code 0 after 3.9 s. The serial
  log shows the systemd shutdown sequence (services stopped, `/tmp`
  unmounted, "Finished System Power Off", "Reached target System Power
  Off") and ends with `reboot: Power down`. systemd colors its console
  output, so the check removes terminal escape codes before it matches the
  markers. It requires exit code 0, the kernel line `reboot: Power down`,
  and at least one systemd power-off marker.
- Audio: `pipewire` and `wireplumber` running in the session. `yee-session`
  now waits for the `$XDG_RUNTIME_DIR/pipewire-0` socket before starting
  WirePlumber: one test run hit a startup race where WirePlumber exited
  while `pipewire` was running, and the wait fixed it. In a separate manual
  debug session, `wpctl status` listed the emulated HDA device as
  `Built-in Audio Analog Stereo`; the Audio pane card shows the same sink
  name and `wpctl get-volume @DEFAULT_AUDIO_SINK@` starts the test at 0.40.
- NetworkManager: `NetworkManager 1.58.1-3` active; `enp0s2` connected via
  DHCP with IPv4 `10.0.2.15/24`, MAC `52:54:00:12:34:56`, connection
  `Wired connection 1`. `yee-settings --network-action disconnect enp0s2`
  returns 0 and the device loses IPv4; `connect enp0s2` returns 0 and DHCP
  comes back; `wifi-off`/`wifi-on` flip `wifi_radio` false → true.
- `yee-hwd --json`: 2 CPU cores, 1447 MiB memory, 1 GPU (virtio), interface
  `enp0s2` (virtio_net), storage `/dev/sr0` (rom), 1 audio card (HDA Intel),
  microcode `intel` + `amd`, `linux_firmware: true`.
- `yee-files --list /usr/share/yeeyee`: `shell`, `settings`, `files`.
- Desktop: `yee-desktop.png` lit=26.29%, accent=0.35%, bright=2.05%; F10
  Start launcher lit 26.29% → 42.00%; Enter opens Settings (diff 30.9% vs
  desktop); Down, Down switches to the Network pane (diff 17.8% vs System);
  Alt+F4 restores the desktop (diff 0.0%); Super+E opens Files (diff 11.4%).
- ISO: `yeeyeeos-0.7.0-dev-x86_64.iso`, 1,147,138,048 bytes (1.07 GiB),
  SHA-256 `4e0b1e44f147a71bb5a8568a0d06bea8f34590718c7468b4c0e559a1d9164eb5`.
- Viewed screenshots: `docs/screenshots/yee-login-0.7.0.png`,
  `yee-login-unfocused-0.7.0.png` (grey field ring), `yee-login-focused-0.7.0.png`
  (red focus ring), `yee-login-error-0.7.0.png`, `yee-login-yee-0.7.0.png`
  (session picker with the `yee` chip selected and avatar Y),
  `yee-login-yee-error-0.7.0.png` (root's password rejected for yee),
  `yee-desktop-yee-0.7.0.png` (desktop rendered by the `yee` session, top
  bar clock in 24-hour format), `yee-settings-yee-system-0.7.0.png` (System
  pane opened as `yee`), `yee-settings-yee-keyboard-0.7.0.png` (KEYBOARD
  summary `de`, Deutsch chip highlighted, green `Keyboard layout set to
  Deutsch. It applies to new sessions of this user.`),
  `yee-settings-yee-proxy-0.7.0.png` (NETWORK PROXY `http://proxy.lab:8080`,
  green `Proxy set to http://proxy.lab:8080. It applies to new sessions of
  this user.`), `yee-settings-yee-clock-0.7.0.png` (Display pane TOP BAR
  CLOCK with 24-hour clock: Off, top bar at `1:17 AM`, green `Display
  settings changed.`), `yee-desktop-yee-after-settings-0.7.0.png` (yee
  desktop after Alt+F4, top bar clock `1:17 AM`),
  `yee-login-returned-0.7.0.png` (login screen back after the first yee
  session ended), `yee-login-yee-second-0.7.0.png` (login screen with the
  `yee` chip selected again for the second yee sign-in),
  `yee-desktop-yee-peruser-0.7.0.png` (second yee session desktop, top bar
  clock `1:18 AM`), `yee-desktop-0.7.0.png`,
  `yee-start-panel-0.7.0.png`, `yee-start-panel-mouse-0.7.0.png`,
  `yee-settings-0.7.0.png`, `yee-settings-network-0.7.0.png` (NetworkManager
  status, `enp0s2` card with full MAC, Disconnect, Wi-Fi radio and Scan
  controls), `yee-settings-network-disconnected-0.7.0.png` (Connect button
  and result message), `yee-settings-network-wifi-off-0.7.0.png` (Turn Wi-Fi
  on), `yee-files-0.7.0.png`,
  `yee-files-lab-0.7.0.png` (`/root/lab` with `notes.txt` selected and the
  text preview), `yee-files-rename-dialog-0.7.0.png` (Rename dialog with
  `renamed.txt` typed), `yee-files-renamed-0.7.0.png` (renamed list, green
  `Renamed notes.txt to renamed.txt`), `yee-files-copy-dialog-0.7.0.png`
  (Copy dialog with `/root/lab/docs`), `yee-files-copied-file-0.7.0.png`
  (green `Copied renamed.txt to /root/lab/docs`),
  `yee-files-copied-folder-0.7.0.png` (green `Copied docs to /root`),
  `yee-files-move-dialog-0.7.0.png` (Move dialog with `/root/lab/docs`),
  `yee-files-moved-0.7.0.png` (3 items, green `Moved draft.txt to
  /root/lab/docs`), `yee-files-delete-dialog-0.7.0.png` (confirmation for
  `temp.txt`), `yee-files-deleted-0.7.0.png` (2 items, green `Deleted
  temp.txt`), `yee-files-rubber-band-0.7.0.png` (rubber band over
  `renamed.txt` and `trashme.txt` while dragging from the empty list area),
  `yee-files-rubber-trash-0.7.0.png` (green `Moved 2 items to Trash`, only
  `docs` left), `yee-files-drag-replace-dialog-0.7.0.png` (Replace prompt
  opened by the drop on `docs`), `yee-files-drag-replaced-0.7.0.png` (green
  `Replaced renamed.txt in /root/lab/docs`),
  `yee-files-drag-replace-undo-0.7.0.png` (green `Undid replace of
  renamed.txt.`, 3 items), `yee-files-delete-undo-dialog-0.7.0.png`
  (`Delete "trashme.txt"? You can restore it with Undo.`),
  `yee-files-delete-undo-done-0.7.0.png` (green `Deleted trashme.txt`,
  2 items), `yee-files-undo-delete-0.7.0.png` (green `Undid delete of
  trashme.txt.`, 3 items with `trashme.txt` selected and its preview),
  `yee-files-new-folder-dialog-0.7.0.png` (New folder dialog with `Folder
  name in "/root/lab"`, empty name field, Cancel and red Create),
  `yee-files-new-folder-0.7.0.png` (4 items with `projects` selected, folder
  preview, green `Created folder projects`),
  `yee-files-new-folder-undo-0.7.0.png` (green `Undid new folder of
  projects.`, 3 items), `yee-files-search-0.7.0.png` (header search box with
  `inner`, SEARCH RESULTS, one row `inner.txt` with `/root/lab/docs`, green
  `Found 1 item matching "inner" in /root/lab`),
  `yee-files-search-preview-0.7.0.png` (`inner.txt` selected with the `inside
  docs` preview), `yee-files-search-revealed-0.7.0.png` (`/root/lab/docs`
  opened with `inner.txt` selected and the search box cleared),
  `yee-lockscreen-0.7.0.png`,
  `yee-lockscreen-error-0.7.0.png`, `yee-lockscreen-power-0.7.0.png`,
  `yee-lockscreen-unfocused-0.7.0.png`,
  `yee-power-panel-poweroff-0.7.0.png` (Power panel with the red Power off
  button, captured just before the click), `yee-power-panel-restart-0.7.0.png`,
  `yee-settings-maximized-0.7.0.png` (titlebar buttons at the top right of
  the filled area), `yee-settings-minimized-0.7.0.png` (desktop, window
  hidden), `yee-settings-moved-0.7.0.png`, `yee-settings-resized-0.7.0.png`,
  `yee-settings-titlebar-close-0.7.0.png` (desktop after the Close click),
  `yee-settings-snap-base-0.7.0.png` (Settings reopened with Super+Return at
  its centered frame), `yee-settings-snap-right-0.7.0.png` (snapped to the
  right half of the usable area), `yee-settings-snap-unsnapped-0.7.0.png`
  (centered again after the unsnap drag), `yee-settings-snap-left-0.7.0.png`
  (snapped to the left half), `yee-settings-snap-corner-0.7.0.png`
  (snapped to the top-left quarter), `yee-settings-snap-top-0.7.0.png`
  (maximized by the top-edge drag), `yee-settings-snap-restored-0.7.0.png`
  (restored with the maximize button, pointer on it),
  `yee-settings-corner-resized-0.7.0.png` (after the bottom-right corner
  drag), and `yee-settings-corner-resized-tl-0.7.0.png` (after the
  top-left corner drag),
  `yee-login-restarted-0.7.0.png` (login screen after Restart),
  `yee-desktop-restarted-0.7.0.png` (desktop after the second sign-in),
  `yee-settings-wifi-list-0.7.0.png` (Network pane with only the managed
  `enp0s2` and `wlan0` cards and the simulated `YeeYee-Lab` network listed),
  `yee-settings-wifi-scan-0.7.0.png` (green "Wi-Fi scan complete." bar),
  `yee-settings-wifi-scrolled-0.7.0.png` (pane scrolled with the mouse
  wheel), `yee-settings-wifi-join-0.7.0.png` (join form with password
  field, red Connect and Cancel), `yee-settings-wifi-join-failed-0.7.0.png`
  (red error bar for the wrong password), and
  `yee-settings-wifi-joined-0.7.0.png` (green joined message, `wlan0`
  connected with IPv4 `192.168.60.18/24`), `yee-settings-audio-pane-0.7.0.png`
  (Audio pane with the volume card: 40%, green meter, Volume down, Volume up,
  Mute, and the OUTPUT DEVICES list with the one built-in sink and its green
  Default badge), `yee-settings-audio-volume-down-0.7.0.png` (35%, shorter meter,
  "Volume lowered by 5%."), `yee-settings-audio-volume-up-0.7.0.png` (40%
  again), `yee-settings-audio-muted-0.7.0.png` (red "Muted", grey meter, red
  **Unmute** button), `yee-settings-audio-unmuted-0.7.0.png` (40%, green
  meter, **Mute** button again), `yee-settings-system-0.7.0.png` (System
  pane opened with the sidebar click: red selection bar, **COMPUTER NAME**,
  **REGIONAL**, and **KEYBOARD** cards (`UTC · C.UTF-8`, five TIME ZONE chips
  with America/Chicago, LANGUAGE chips, `us` with English (US) and Deutsch
  chips), OS, kernel 7.3.11, hostname `yee-live`, x86_64, QEMU machine),
  `yee-settings-hardware-0.7.0.png`
  (Hardware pane: Intel Xeon E-2386G with 2 logical cores, 1.41 GiB memory,
  virtio GPU, `/dev/sr0`, firmware and microcode), and
  `yee-settings-display-0.7.0.png` (Display pane: the **SCREEN** card with
  `Virtual-1 · 1280 × 800 · scale 100%`, 22 resolution chips with
  1280 × 800 highlighted, the 100% and 75% scale buttons, and the **TOP BAR
  CLOCK** card with 24-hour clock: On and Seconds: Off; the fact rows scroll
  below them), `yee-settings-audio-refresh-0.7.0.png` (Audio
  pane after the Refresh click: 25% and a shorter green meter),
  `yee-settings-audio-f5-before-0.7.0.png` (Audio pane at 40% while `wpctl`
  is already at 0.25, before the F5 key), `yee-settings-audio-f5-0.7.0.png`
  (Audio pane after F5: 25%, shorter green meter, new "Updated" time,
  pointer still over Refresh), and `yee-settings-audio-f5-restored-0.7.0.png`
  (40% and the full green meter after the second F5),
  `yee-settings-audio-outputs-0.7.0.png` (OUTPUT DEVICES list with two
  outputs: Built-in Audio Analog Stereo with the green Default badge and
  YeeYee Lab Output below it), `yee-settings-audio-output-picked-0.7.0.png`
  (after the click on YeeYee Lab Output: 100%, "Default output changed.",
  Default badge on the lab row), and
  `yee-settings-audio-output-back-0.7.0.png` (after the click on the built-in
  row: 40% and the Default badge back on Built-in Audio Analog Stereo),
  `yee-start-panel-search-0.7.0.png` (Start launcher with `fil` typed and
  the single YeeYee Files row), `yee-files-from-search-0.7.0.png` (YeeYee
  Files opened from the search result), `yee-files-trash-0.7.0.png` (green
  `Moved trashme.txt to Trash` and the red Trash/Undo toolbar buttons),
  `yee-files-undo-trash-0.7.0.png` (file back on disk after Undo),
  `yee-files-replace-dialog-0.7.0.png` (`Replace existing item? A file named
  renamed.txt already exists in that folder. Replace it?` with Cancel and a
  red Replace button), `yee-files-replaced-0.7.0.png` (after Replace: green
  status), `yee-files-undo-replace-0.7.0.png` (after Ctrl+Z: the old copy is
  back), `yee-files-dragged-0.7.0.png` (green `Moved undo.txt to
  /root/lab/docs` and the docs row highlighted as the drop target),
  `yee-settings-audio-input-0.7.0.png` (INPUT VOLUME card: 100%, green
  meter, Volume down, Volume up, Mute), `yee-settings-audio-input-muted-0.7.0.png`
  (red "Muted", grey meter, red **Unmute** button),
  `yee-settings-audio-app-0.7.0.png` (`pw-cat` listed under APPLICATIONS
  with 100%, Vol -, Vol +, and Mute), `yee-settings-audio-output-gone-0.7.0.png`
  (after `pw-cli destroy`: only the Built-in Audio row remains),
  `yee-settings-system-hostname-0.7.0.png` (field `yee-lab`, green
  `Computer name changed.`, Hostname row `yee-lab`),
  `yee-settings-system-timezone-0.7.0.png` (REGIONAL summary
  `Europe/Berlin · C.UTF-8`, Europe/Berlin chip highlighted in red, green
  `Time zone changed to Europe/Berlin.`, top-bar clock at Berlin time),
  `yee-settings-system-cst-0.7.0.png` (summary `America/Chicago · C.UTF-8`,
  America/Chicago chip highlighted in red, green `Time zone changed to
  America/Chicago.`, top-bar clock at Central time),
  `yee-settings-system-locale-0.7.0.png` (summary `America/Chicago ·
  de_DE.UTF-8`, Deutsch chip highlighted in red, green `Language set to
  Deutsch. It applies to new sessions.`),
  `yee-settings-system-keyboard-0.7.0.png` (KEYBOARD card summary `de`,
  Deutsch chip highlighted in red, green `Keyboard layout set to Deutsch. It
  applies to new sessions.`, REGIONAL summary back at `UTC · C.UTF-8`),
  `yee-settings-system-proxy-before-0.7.0.png` (System pane scrolled down to
  the NETWORK PROXY card: `Not set`, empty field, **Apply** and **Clear**,
  with the KEYBOARD card still showing `de` and its green message from the
  previous click), `yee-settings-system-proxy-0.7.0.png` (summary
  `http://proxy.lab:8080`, the URL in the field, green `Proxy set to
  http://proxy.lab:8080. It applies to new login shells.`), and
  `yee-settings-system-proxy-cleared-0.7.0.png` (`Not set`, empty field,
  green `Proxy cleared. New login shells go direct.`),
  `yee-settings-display-clock-seconds-0.7.0.png` (top bar `23:05:39`,
  Seconds: On, green `Display settings changed.` in the TOP BAR CLOCK
  card),
  `yee-settings-display-clock-12h-0.7.0.png` (top bar `11:05 PM`, 24-hour
  clock: Off, Seconds: Off),
  `yee-settings-display-mode-1024-0.7.0.png` (1024x768 screen after the
  **1024 × 768** chip click: `Virtual-1 · 1024 × 768 · scale 100%`, the
  1024 × 768 chip highlighted, green `Display mode changed to 1024 × 768.`,
  and the Settings window cut at the right screen edge),
  `yee-settings-display-mode-back-0.7.0.png` (1280 × 800 again:
  `Virtual-1 · 1280 × 800 · scale 100%`, 1280 × 800 highlighted, green
  `Display mode changed to 1280 × 800.`),
  `yee-settings-display-scale-75-0.7.0.png` (75% scale: the desktop and the
  window at 0.75 size, `Virtual-1 · 1280 × 800 · scale 75%`, the 75% button
  highlighted, green `Display scale changed to 75%.`), and
  `yee-settings-display-scale-back-0.7.0.png` (100% again: green `Display
  scale changed to 100%.`).
- Evidence: `docs/test-evidence/linux-iso-boot-0.7.0.json`,
  `docs/test-evidence/linux-iso-boot-0.7.0-serial.log`, and the screenshots
  above. Earlier 0.6.0 and 0.5.0 evidence remains in `docs/test-evidence/`
  and `docs/screenshots/`.

## Notes and limits

- The host must allow `ptrace` for proot (normal on Linux desktops).
- The build needs about 6 GB of free disk space for the Arch + Qt 6 build
  environment, package cache, live rootfs, work directory, and ISO.
- The image contains the `linux-firmware` default set **without**
  `linux-firmware-amd` (1.5 GiB of non-GPU AMD firmware) because the build
  disk was too small. Replace the vendor list in `packages.x86_64` with
  `linux-firmware` on a larger disk to include it. `mkinitcpio` warns about
  missing `aic94xx` and `xhci_pci_renesas` firmware; that is non-fatal.
- Not tested: physical hardware (including Lenovo B50), TCG (non-KVM) boot,
  BIOS/legacy boot (UEFI only), window wheel scrolling in labwc, snapping to
  the top-right, bottom-left, and bottom-right corners, and resizing from the
  top-right and bottom-left corners; in YeeYee Files: moving, renaming, or deleting
  folders through the GUI (folder copy was tested; the backend handles
  folder move and delete), a drag between windows or out of the open folder,
  search by content or with filters (search matches names below the open
  folder and stops after 200 results or 4000 folders), Undo of a new folder
  that is no longer empty, undo history across app restarts (closing Files
  discards earlier deletes), and file operations on real storage; the Audio pane on real sound hardware
  (the second output device in the test was a PipeWire null sink, and the
  playback stream was `pw-cat` playing silence), audible sound output or
  recording, the XF86 volume keys, and the mixer with more than one stream;
  the computer name, time zone, language, top-bar clock, and display
  mode/scale controls last for the live session only (the test restores the
  hostname, time zone UTC, locale C.UTF-8, keyboard `us`, clears the proxy,
  and restores the output, and leaves the clock at 24-hour time without
  seconds); other time zones, locales, and keyboard layouts (only
  Europe/Berlin, America/Chicago, Deutsch, and keyboard `de` are exercised;
  the five zones, three locales, and two layouts in the lists are offered);
  the keyboard layout on the live desktop (the labwc layout file applies to
  new sessions; the running session keeps its layout) and the network proxy
  in running programs and the live desktop session (the profile script
  applies to new login shells only) are not tested; per-user settings cover
  the top-bar clock, desktop keyboard layout, and network proxy for `yee`
  only (the live image has the `root` and `yee` accounts; root keeps the
  system-wide `/etc` files); the per-user proxy and keyboard layout apply on
  the next sign-in of that user, not the live session (the second yee
  sign-in checks the proxy environment, the merged labwc environment file,
  and the 12-hour clock; labwc's live layout change is not checked); the
  tty2 text console was checked only through
  `getty@tty2.service` being active (pressing `Ctrl+Alt+F2` and typing the
  login is not exercised in QEMU); display mode and scale were exercised
  only on the QEMU virtio-gpu output (1024 × 768 and 75% scale; the other
  20 modes and scales above 100% were not tested); system-wide Settings
  actions and the hardware kit as `yee` (NetworkManager/polkit, hostname,
  time zone, language, and console keymap need root; Settings as `yee` was
  tested for the clock, keyboard layout, proxy, audio, and display controls
  only), the lock screen as `yee` (Super+L was exercised as `root` only;
  `unix_chkpwd` is setuid root in the image, but locking and unlocking a yee
  session were not run), a user management UI, password change, persistent
  accounts (`/home/yee`, the passwords, and the accounts live in RAM only),
  more than one unprivileged account, and switching between two different
  non-root accounts;
  `yee-login`'s console fallback after repeated fast failures; hardware GPU
  acceleration; and a second build for byte-for-byte reproducibility. The Wi-Fi scan and join
  checks use the simulated access point from `yee-wifi-sim` (`mac80211_hwsim`
  + `hostapd` + `dnsmasq`); real Wi-Fi adapters, real access points, and
  `wpa_supplicant` against real hardware were not tested. The join form was
  only used with the simulated WPA2 network (wrong and right password); open
  and hidden networks were not tested.
- The test's QEMU NIC asks for the `efi-virtio.rom` option ROM. On a normal
  host it comes with QEMU; in this sandbox it had to be copied from the
  toolchain's `usr/lib/ipxe/qemu/` into `QEMU_DATADIR`.
- There is no installer yet. The live image signs in through PAM as `root`
  (`yeeyee`) or `yee` (`yeeuser`) from the login screen's session picker;
  the login screen shows both passwords as a developer preview hint. YeeYee
  Settings has network controls, audio controls for the
  default output, the default input, and each playback stream, the hot-plug
  device watch, a computer name field (`hostnamectl`), time zone and
  language chips (`timedatectl`/`localectl`), and top-bar clock format
  buttons; the Hardware pane and the other Display facts stay read-only. YeeYee Files can copy, move, rename, delete, trash, restore
  (Undo), replace after the Replace prompt, multi-select with Ctrl+click or a
  rubber band, drag files onto folder rows (a name conflict opens the Replace
  prompt), create folders with New folder (Undo removes an empty new folder),
  search below the open folder by name, and undo a Delete until Files closes;
  changes last for the live session. The clock defaults are
  24-hour time without seconds.
