# Building and testing XYLDARA OS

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
- `gcc`, `cmake`, `make`, `pkgconf` (compiling the Xyldara components),
- `qt6-base`, `qt6-declarative`, `qt6-wayland`, `layer-shell-qt` (Qt 6 / QML
  and layer-shell build headers and libraries),
- `wayland`, `wayland-protocols`, `libxkbcommon`, `pam` (Wayland client and
  `ext-session-lock-v1` protocol, keyboard handling, and PAM headers for
  `xyldara-lockscreen`).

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
   live preview passwords with `chpasswd`: `root` / `xyldara`, and `xyldara` /
   `xyldarauser` for the second account `xyldara` (uid 1000, `/home/xyldara`, bash,
   groups `seat,audio,video,input,render`), created with `useradd -m`.
3. Compiles the Xyldara components with CMake into `xyldara-shell`, `xyldara-hwd`,
   `xyldara-control`, `xyldara-files`, and `xyldara-lockscreen` (from `linux/login/`,
   linking Qt 6 Gui, Wayland client, xkbcommon, and PAM), and installs them
   as `/usr/local/bin/xyldara-*` with the QML files under
   `/usr/share/xyldara/{shell,settings,files}/`. `/usr/local/bin/xyldara-login`
   and the `/etc/xyldara-login`, `/etc/pam.d/xyldara-login`, and
   `/etc/NetworkManager` configuration come from the overlay.
4. Normalizes all rootfs directory modes to `0755` (some extracted/created
   directories default to `0700`, which blocks non-root services such as
   `dbus-broker` and `systemd-networkd` from executing binaries or loading
   libraries), then packs `airootfs.sfs` (squashfs, zstd), builds the FAT EFI
   system partition with systemd-boot and the kernel/initramfs, and writes the
   UEFI El Torito ISO with xorriso. The live root directory is deleted right
   after the EFI partition is built so the disk holds only the squashfs and
   the growing ISO. Intermediate work directories are removed unless
   `XYLDARA_KEEP_WORK=1` is set.

The sandbox has no real root, mount namespaces, or `chroot`, so the script
cannot call `mkarchiso` directly (it needs mounts/chroots). Instead it drives
the same Arch components (`pacman`, `mkinitcpio`, `mksquashfs`, `mkfs.fat`,
`mtools`, `xorriso`) in proot and reproduces the archiso layout: install dir
`xyldara`, ISO UUID and `archisosearchuuid` derived from `SOURCE_DATE_EPOCH`,
attached FAT EFI system partition, `EFI/boot.cat`, and an `airootfs.sfs`
root filesystem.

Output: `build/iso-out/xyldaraos-0.7.0-dev-x86_64.iso` with a `.sha256` file.
`SOURCE_DATE_EPOCH` (default `1767225600`) fixes timestamps and the ISO UUID
used by the archiso initramfs hook.

The live profile is in `linux/archiso/profile/`:

- `profiledef.sh`: ISO naming, label, squashfs options, file permissions.
- `packages.x86_64`: live packages — Arch base, Linux kernel, archiso hooks,
  firmware and microcode, `networkmanager` (which pulls `wpa_supplicant`),
  `dbus`, `labwc`, `seatd` (seat management for the non-root `xyldara` labwc
  session), `layer-shell-qt`, Wayland, Mesa, fonts,
  PipeWire/WirePlumber (`pipewire`, `pipewire-pulse`, `pipewire-alsa`,
  `wireplumber`), Qt 6 runtime/QML modules, and Wi-Fi test support (`hostapd`,
  `iw`, `dnsmasq`; `mac80211_hwsim` is part of the `linux` package). `cage`
  was removed in 0.7.0; `iwd` and `dhcpcd` were removed when NetworkManager
  replaced them. `hostapd`, `iw`, and `dnsmasq` are only used when
  `xyldara-wifi-sim` is run; nothing is started at boot.
- `pacman.conf`: package repositories used while installing the live rootfs.
- `efiboot/`: systemd-boot loader configuration and 0.7.0 boot entry.
- `airootfs/`: overlay with `/etc/os-release`, hostname `xyldara-live`, motd,
  issue, autologin drop-ins, `xyldara-release.service`, `xyldara-hwd.service`,
  `xyldara-splash.service` and their `multi-user.target.wants` symlinks,
  `xyldara-welcome`, `xyldara-splash` (console boot splash; X emblem, wordmark,
  tagline), `xyldara-login`,
  `xyldara-session`, `xyldara-wifi-sim` (on-demand simulated Wi-Fi access point for
  QEMU tests), `xyldara-hw-report` (hardware test kit collector),
  `/usr/share/xyldara/sounds/test-tone.wav` (2 s 440 Hz test tone),
  `/root/.bash_profile` (runs `xyldara-login` on tty1),
  `xyldara-release`, `/etc/xyldara-login/labwc/rc.xml`, `/etc/pam.d/xyldara-login`,
  `/etc/NetworkManager/NetworkManager.conf` (`dns=systemd-resolved`), enabled
  symlinks for `NetworkManager`, `systemd-resolved`, `xyldara-hwd`, `xyldara-release`,
  `xyldara-splash.service`, and `seatd.service` (seat management for the
  unprivileged `xyldara` session),
  `getty.target.wants/getty@tty2.service` (text console on
  tty2 with `Ctrl+Alt+F2`), masked `systemd-networkd` units (`.service`, `.socket`,
  wait-online and helper sockets linked to `/dev/null`, because the Arch
  `systemd` preset enables networkd), `/etc/xdg/labwc/{rc.xml,autostart}`,
  and the Xyldara labwc theme in `/usr/share/themes/Xyldara/openbox-3/`.
  The build also installs the original SVG brand assets from `branding/` to
  `/usr/share/xyldara/branding/` and `xyldara-app-icon.svg` to
  `/usr/share/icons/hicolor/scalable/apps/`, the desktop entries
  `xyldara-control.desktop` and `xyldara-files.desktop`, the `XyldaraEmblem.qml`
  brand component, and the compatibility aliases `/usr/local/bin/yee-*`
  (symlinks to the `xyldara-*` binaries; `yee-settings` → `xyldara-control`)
  plus `/etc/pam.d/yee-login` (copy of `/etc/pam.d/xyldara-login`).

## 3. Test the ISO in QEMU

```sh
source ~/toolchain/env.sh   # provides qemu-system-x86_64 and OVMF_DIR here
python3 tests/test-iso-boot.py --iso build/iso-out/xyldaraos-0.7.0-dev-x86_64.iso
```

For the QEMU hardware profile matrix (8 hardware profiles, about 9 minutes):

```sh
source ~/toolchain/env.sh
python3 tests/test-hw-matrix.py --iso build/iso-out/xyldaraos-0.7.0-dev-x86_64.iso
```

`tests/test-hw-matrix.py` boots the same ISO in 8 QEMU hardware profiles
(q35 and i440FX chipsets, 1024/1536/2048 MiB memory, 1 and 2 vCPUs, SATA,
IDE, and virtio-scsi CD-ROM, virtio and std VGA, virtio-net and Intel e1000
NICs, KVM and TCG) with fresh OVMF variables per profile. Each profile checks
21 items: boot marker, serial root shell, kernel command line,
`xyldara-hwd --json` facts (DMI product, CPU cores, memory, GPU, CD-ROM, NIC
driver, HDA audio, microcode, linux-firmware), `xyldara-hwd.service`, 0
failed units, DHCP, `XYLDARA_LOGIN_READY`, lockscreen/labwc processes, login
screen screendump, and clean power-off. Results go to
`build/hw-matrix-artifacts/` (evidence JSON, per-profile serial logs, login
screen PPM/PNG) and the evidence JSON is copied to
`docs/test-evidence/hardware-qemu-matrix-0.7.0.json`. Options: `--profiles
a,b`, `--list`, `--artifacts DIR`; exit codes 0 (all passed), 1 (failed), 2
(setup error). See [HARDWARE_MATRIX.md](HARDWARE_MATRIX.md).

The test boots the ISO with OVMF (UEFI, KVM when available, `-m 1536`,
`-smp 2`, virtio-gpu, virtio-net, virtio keyboard/tablet, and an emulated
Intel HDA audio device with `-audiodev none`) and checks 94 items. Mouse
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
card saves `/etc/xyldara/proxy.conf` and `/etc/profile.d/xyldara-proxy.sh` for new
login shells (**Apply**/**Clear**); the Display pane's **SCREEN**
card lists the labwc output modes and changes the mode or scale with
`wlr-randr`, and its **TOP BAR CLOCK** buttons write
`/etc/xyldara/display.conf` and the shell clock follows.
Clicks on the sidebar rows switch panes, and a click on **Refresh** and the
**F5** key re-read the volume. In Xyldara Files the test uses mouse clicks,
Ctrl+click, a rubber-band drag on the empty list area, F2, Enter, Ctrl+Z, the
Delete key, drag and drop (including a drop that hits an existing name), the
Trash, Undo, New folder, and dialog buttons, the header search box (typed
`inner` + Enter, a click on the result row, Enter to reveal it), and typed
names, folder names, search text, and destination folder paths to rename,
copy, move, delete, trash, restore, create a folder, search, and replace
files in a folder under `/root`, and checks each result on disk from the
serial shell. Closing
Files removes the session undo folder that holds deleted files. The
hardware test kit check runs `xyldara-hw-report --tone` from the serial shell,
reads the bundle it writes (`report.md`, `hardware.json`, `logs/`) back over
the serial console, and requires the `getty@tty2.service` text console to be
active.
The coordinates are
measured on the 1280x800 frames. QEMU runs without `-no-reboot` so the
Restart check can reset the guest; a guest power-off still exits QEMU with
code 0. The Wi-Fi checks start a simulated access point inside the guest
with `/usr/local/bin/xyldara-wifi-sim` (`mac80211_hwsim` radios + `hostapd` +
`dnsmasq`); nothing wireless is loaded at boot and real Wi-Fi hardware is
not used:

1. boot under UEFI/OVMF to systemd with the XYLDARA OS 0.7.0 release marker;
2. serial autologin root shell and `xyldara-welcome` banner;
3. `/etc/os-release` identifies XYLDARA OS 0.7.0 (Arch base: `ID=xyldara`,
   `LOGO=xyldara`, `NAME="XYLDARA OS"`);
4. Linux kernel + x86_64 userland;
5. hostname `xyldara-live`, live kernel command line, and the Xyldara tools
   (`xyldara-welcome`, `xyldara-release`, `xyldara-splash`, `xyldara-login`, `xyldara-session`,
   `xyldara-shell`, `xyldara-hwd`, `xyldara-hw-report`, `xyldara-control`, `xyldara-files`,
   `xyldara-lockscreen`);
6. firmware vendors (402 MiB, at least 7 of 9 sets), Intel/AMD microcode,
   `NetworkManager`/`systemd-resolved`/`xyldara-hwd` enabled,
   `systemd-networkd`/`iwd` retired, no old networkd profiles, labwc, `nmcli`,
   `wpa_supplicant`, PipeWire tools, `libLayerShellQtInterface`, `libpam`,
   `/etc/pam.d/xyldara-login`, `/etc/xyldara-login/labwc/rc.xml`, enabled
   `xyldara-splash.service`, the legacy `/etc/pam.d/yee-login` alias and
   `/usr/local/bin/yee-{shell,settings}` symlinks, the installed SVG brand
   assets (`/usr/share/xyldara/branding/`, app icon), and the Xyldara Control
   and Xyldara Files desktop entries;
7. `xyldara-hwd.service` is active, `/run/xyldara/hardware.json` exists, and
   `xyldara-hwd --json` reports CPU cores, memory, a GPU, a network interface with
   a driver, a disk/rom, an audio card, both microcodes, and `linux_firmware`;
8. `xyldara-files --list /usr/share/xyldara` lists `shell`, `settings`, and `files`;
9. login screen: `xyldara-lockscreen --login` runs under the greeter's labwc,
   `XYLDARA_LOGIN_READY` is in the journal with `user=root`,
   `accounts=root,xyldara`, and `image=live` (the session picker lists `root`
   and `xyldara`, and the hint reads "Developer preview live image"),
   `xyldara-shell` is not running, and the 1280x800 screendump shows the login
   UI with the `root` chip selected, the `xyldara` chip next to it, and the
   password field focused (red ring, lit=55.56%, accent=0.36%, saved as
   `xyldara-login.png`);
10. a mouse click outside the password field unfocuses it (grey ring, diff
    0.17%, saved as `xyldara-login-unfocused.png`), typing "wrong" plus Enter is
    ignored (no `XYLDARA_LOGIN_FAILED`), a mouse click on the field focuses
    it again (red ring, diff 0.17%, saved as `xyldara-login-focused.png`), and a
    wrong password is then rejected through PAM (`XYLDARA_LOGIN_FAILED`, the
    screen stays up, error text and tinted field appear, diff 1.97%; saved
    as `xyldara-login-error.png`);
11. the session picker selects `xyldara`: a mouse click on the `xyldara` chip
    selects xyldara and focuses the password field (avatar initial R→X, diff
    2.52% vs the root login screen, saved as `xyldara-login-xyldara.png`). PAM is
    asked for `xyldara`: root's password `xyldara` is rejected
    (`XYLDARA_LOGIN_FAILED ... mode=login user=xyldara`, error diff 1.97% vs
    the xyldara login screen, saved as `xyldara-login-xyldara-error.png`), and xyldara's
    own password `xyldarauser` is accepted (`XYLDARA_LOGIN_SUCCESS ...
    user=xyldara`); `xyldara-login` logs `XYLDARA_SESSION_USER user=xyldara uid=1000`,
    the greeter exits, and `xyldara-session` runs as `xyldara`;
12. the xyldara desktop runs as the selected account: `labwc`, `xyldara-shell`,
    `pipewire`, and `wireplumber` are owned by `xyldara`; `xyldara-shell` has
    `HOME=/home/xyldara`, `USER=xyldara`, `LOGNAME=xyldara`, and
    `XDG_RUNTIME_DIR=/run/user/1000` (owned by `xyldara`, mode 700; the
    session D-Bus is `unix:path=/run/user/1000/bus` and
    `LIBSEAT_BACKEND=seatd`; `seatd.service` is active); the xyldara desktop
    renders (1280x800, lit=30.60%, saved as `xyldara-desktop-xyldara.png`) and the
    `XYLDARA_SHELL_READY version=0.7.0` marker is in the `xyldara-shell`
    journal;
13. per-user Settings in the xyldara session: `xyldara-control --system-json` as
    `xyldara` reports `"perUser": true` (keyboard `us`, proxy empty, time zone
    `UTC`), and `set-hostname xyldara-nope`, `set-timezone Europe/Berlin`, and
    `set-locale de_DE.UTF-8` are refused with `System-wide changes need the
    root account.` (hostname stays `xyldara-live`, time zone `UTC`, no
    `LANG=de_DE` line, no `KEYMAP=de` line). F10 then Enter opens Xyldara
    Control as `xyldara` (window diff 31.71% vs the xyldara desktop, owner `xyldara`).
    A mouse click on the **Deutsch** chip writes
    `/home/xyldara/.config/xyldara/keyboard.conf` (`layout=de`, owner
    `xyldara:xyldara`), leaves `/etc/vconsole.conf` without `KEYMAP=de`, and shows
    the green message "Keyboard layout set to Deutsch. It applies to new
    sessions of this user." (769 green pixels, UI diff 0.48%, saved as
    `xyldara-control-xyldara-keyboard.png`; JSON keyboard `de`). The mouse wheel
    scrolls to **NETWORK PROXY**, a click on the field plus typed
    `proxy.lab:8080` and a click on **Apply** write
    `/home/xyldara/.config/xyldara/proxy.conf` (`http_proxy`/`https_proxy` =
    `http://proxy.lab:8080`, owner `xyldara:xyldara`), do not write
    `/etc/xyldara/proxy.conf` or `/etc/profile.d/xyldara-proxy.sh`, and show the
    green message "Proxy set to http://proxy.lab:8080. It applies to new
    sessions of this user." (781 green pixels, UI diff 11.53%, saved as
    `xyldara-control-xyldara-proxy.png`; JSON proxy `http://proxy.lab:8080`; the
    CLI rejects `ftp://proxy.lab:8080` and an empty proxy). A click on the
    **Display** row and on the **24-hour clock** button write
    `/home/xyldara/.config/xyldara/display.conf` (`clock24=0`, `clock_seconds=0`,
    owner `xyldara:xyldara`), leave `/etc/xyldara/display.conf` without
    `clock24=0`, and the xyldara-shell top bar clock switches to 12-hour format
    (224 → 296 bright pixels in the clock box, the "Wayland · labwc" pill
    moves from x 981 to 959, saved as `xyldara-control-xyldara-clock.png`; JSON
    `clock24=false`, `perUser=true`, path
    `/home/xyldara/.config/xyldara/display.conf`). Audio and display as `xyldara`
    from the xyldara session read xyldara's own PipeWire session (`available=true`,
    one output, input available) and xyldara's labwc output (`wlr-randr`,
    1280x800, scale 1). Alt+F4 closes Settings and the desktop returns
    (diff 0.23% vs the xyldara desktop, saved as
    `xyldara-desktop-xyldara-after-settings.png`);
14. second xyldara sign-in applies the per-user settings: the xyldara session ends
    from the serial console (`pkill -TERM -u xyldara`), `XYLDARA_SESSION_END
    user=xyldara` is logged, the login screen returns (diff 0.11% vs the first
    login screen, saved as `xyldara-login-returned.png`), no `xyldara` process is
    left and `xyldara-shell` is not running. A mouse click on the `xyldara` chip
    (saved as `xyldara-login-xyldara-second.png`), a click on the password field
    plus `xyldarauser` signs in again: `xyldara-shell` runs as `xyldara` with
    `http_proxy`, `https_proxy`, `HTTP_PROXY`, and `HTTPS_PROXY` all
    `http://proxy.lab:8080` (from `/home/xyldara/.config/xyldara/proxy.conf`,
    applied by `xyldara-session`), `/home/xyldara/.config/labwc/environment`
    contains `XKB_DEFAULT_LAYOUT=de` (merged from
    `/home/xyldara/.config/xyldara/keyboard.conf`), and the xyldara desktop
    (1280x800, saved as `xyldara-desktop-xyldara-peruser.png`) shows the 12-hour
    clock (224 → 321 bright pixels). Ending the second xyldara session returns
    to the login screen with no xyldara process left;
15. the session picker signs in as root after the xyldara sessions: a mouse
    click on the `root` chip selects root and focuses the password field,
    a click on the field plus `root`/`xyldara` succeeds
    (`XYLDARA_LOGIN_SUCCESS ... user=root`), `xyldara-session` starts as root
    (`XYLDARA_SESSION_START version=0.7.0 compositor=labwc shell=xyldara-shell
    user=root`), the greeter exits, and `xyldara-shell` runs as `root`;
16. `labwc` and `xyldara-shell` are running with `WAYLAND_DISPLAY`,
    `XDG_SESSION_TYPE=wayland`, `QT_QPA_PLATFORM=wayland`,
    `QT_QUICK_BACKEND=software`, and the `XYLDARA_SHELL_READY version=0.7.0`
    journal marker;
17. `pipewire` and `wireplumber` processes are running (`xyldara-session` waits
    for the PipeWire socket before starting WirePlumber);
18. NetworkManager: service active, `xyldara-control --network-json` reports
    `enp0s2` connected with IPv4 `10.0.2.15/24`, MAC `52:54:00:12:34:56`,
    connection `Wired connection 1`, and the nmcli version;
19. network actions through `xyldara-control --network-action`: disconnect
    (device down, no IPv4), connect (DHCP back), Wi-Fi radio off and on;
20. a 1280x800 QMP screendump of the rendered desktop (lit/accent/bright pixel
    thresholds), saved as `xyldara-desktop.png`;
21. F10 opens the Start launcher (lit pixels 30.60% → 46.17%), saved as
    `xyldara-start-panel.png`;
22. Enter in the launcher starts `xyldara-control`; the window renders over
    labwc with the Wayland env and a screen diff of 31.7% vs the desktop,
    saved as `xyldara-control.png`;
23. Down, Down switches Settings to the Network pane (screen diff 17.8% vs
    the System pane, NetworkManager data and Wi-Fi controls shown), saved as
    `xyldara-control-network.png`;
24. a mouse click on **Disconnect** disconnects `enp0s2` and redraws the
    pane with a result message and a Connect button (UI diff 16.6%, saved as
    `xyldara-control-network-disconnected.png`); a mouse click on **Connect**
    brings DHCP back (UI diff 0.8%, saved as
    `xyldara-control-network-reconnected.png`). The result message is a fixed
    bar above the scrolling pane; while it is shown the pane moves down
    45 px, so the shifted button coordinates are used;
25. a mouse click on **Turn Wi-Fi off** turns the radio off (UI diff 0.8%,
    saved as `xyldara-control-network-wifi-off.png`) and a second click on
    **Turn Wi-Fi on** turns it back on (UI diff 0.07%, saved as
    `xyldara-control-network-wifi-on.png`);
26. Alt+F4 closes the Settings window and the desktop returns (screen diff
    0.0%), saved as `xyldara-control-closed.ppm`;
27. the Start launcher search box: F10 opens the launcher with the search
    field focused (box 342..937, 628..659). Typing `fil` replaces the two
    rows with the single matching Xyldara Files row in the first slot (row 1
    box bright pixels 1189 → 997, row 2 box 745 → 0; filtered launcher diff
    4.3% vs the full launcher, saved as `xyldara-start-panel-search.png`).
    **Enter** opens Xyldara Files (diff 14.0% vs desktop, saved as
    `xyldara-files-from-search.png`), and Alt+F4 returns to the desktop (diff
    0.0%);
28. Super+E starts `xyldara-files` and its window renders (screen diff 14.0% vs
    the desktop, the window is mostly dark), saved as `xyldara-files.png`;
29. Super+L starts `xyldara-lockscreen`; it locks the session
    (`XYLDARA_LOCK_ACTIVE`), labwc keybinds (F10) do not act while locked,
    and the screen is redrawn (diff 53.9% vs desktop, saved as
    `xyldara-lockscreen.png`);
30. a mouse click outside the lock password field unfocuses it (diff 0.17%,
    saved as `xyldara-lockscreen-unfocused.png`) and typing plus Enter is ignored
    (no `XYLDARA_LOCK_FAILED`); a mouse click on the field followed by a
    wrong password is rejected (`XYLDARA_LOCK_FAILED`, error shown, still
    locked; saved as `xyldara-lockscreen-error.png`), and a mouse click on the
    field followed by the correct password unlocks it
    (`XYLDARA_LOCK_UNLOCKED`); the Files window is gone and the desktop is
    restored (screen diff 0.0%, saved as `xyldara-desktop-unlocked.png`);
31. a mouse click on **Power** in the dock opens the Power panel (screen diff
    4.4% vs desktop, saved as `xyldara-power-panel.png`), a mouse click on
    **Lock** starts `xyldara-lockscreen` (`XYLDARA_LOCK_ACTIVE`, diff 53.9% vs
    desktop, saved as `xyldara-lockscreen-power.png`), and a mouse click on the
    password field plus the password unlocks it back to the desktop (diff
    0.0%, saved as `xyldara-desktop-power-unlocked.png`);
32. a mouse click on **Start** in the dock opens the Start launcher (diff
    16.6% vs desktop, saved as `xyldara-start-panel-mouse.png`), and a mouse
    click on the **Settings** row in the launcher starts `xyldara-control` and
    its window renders (diff 31.7% vs desktop, saved as
    `xyldara-control-row-click.png`); Alt+F4 closes it;
33. a mouse click on **Settings** in the dock starts `xyldara-control` and its
    window renders (diff 32.1% vs desktop, saved as
    `xyldara-control-dock-click.png`); the window stays open for the titlebar
    checks;
34. mouse clicks on the titlebar buttons of the Settings window. The test
    finds the focused window frame from the red 1 px border of the Xyldara
    theme: `(139, 82, 1140, 667)`. The button centers are `x1-75` (iconify),
    `x1-45` (maximize), and `x1-15` (close) at `y0+13`, which matches the
    measured button glyphs. A click on **maximize** fills the usable area
    between the top bar and the dock; a maximized window has no red border,
    so the check uses the screen diff (33.4% vs the window) and light glyph
    pixels in three 16x16 boxes at the top right (14, 42, 13; saved as
    `xyldara-control-maximized.png`). A second click on **maximize** (now at
    the top right) restores the frame `(139, 82, 1140, 667)` (diff 0.41%
    vs the window). A click on **iconify** hides the window (diff 0.03% vs
    the desktop, `xyldara-control` still running; saved as
    `xyldara-control-minimized.png`), and **Alt+Tab** (labwc window switcher)
    brings it back to the same frame (diff 0.41%);
35. mouse drags on the Settings window: a drag on the titlebar from its
    center (press, six motion steps, release) moves it by (+60, +15) to the
    frame `(199, 96, 1200, 681)` (diff 20.5% vs before, saved as
    `xyldara-control-moved.png`); a drag on the right edge (2 px outside the
    frame, inside labwc's 8 px invisible resize zone) by (-120, 0) resizes
    it to `(199, 96, 1080, 681)` with the left, top, and bottom edges
    unchanged. The 120 px strip the window gave up shows the desktop again:
    36703 pixels in the strip (x 1082..1198, y 99..678) change vs the moved
    window and 0 pixels differ from the desktop screenshot there (screen diff
    5.4%, saved as `xyldara-control-resized.png`);
36. a mouse click on the **close** button of the titlebar closes the window:
    `xyldara-control` exits and the desktop returns (diff 0.0%, saved as
    `xyldara-control-titlebar-close.png`);
37. labwc drag-to-edge snapping and corner resizing with the mouse. The
    test reopens Settings with **Super+Return** (frame `(139, 82, 1140,
    667)`) and drags its titlebar: to the right edge of the usable area
    (between the 52 px top bar and the 102 px dock) the window snaps to the
    right half `(640, 52, 1279, 697)` (diff 20.5% vs desktop, saved as
    `xyldara-control-snap-right.png`). Dragging the snapped titlebar center
    back to (458, 95) unsnaps it to `(138, 82, 1139, 667)` (diff 2.48% vs
    the reopened window from a 1 px shift; saved as
    `xyldara-control-snap-unsnapped.png`). A drag to the left edge snaps it to
    the left half `(0, 52, 639, 697)` (diff 20.7%, saved as
    `xyldara-control-snap-left.png`), and dragging back to (458, 95) returns
    it to `(138, 82, 1139, 667)`. A drag to the top-left corner (within
    labwc's 50 px `cornerRange`) snaps it to the top-left quarter `(0, 52,
    639, 374)` (diff 9.9%, saved as `xyldara-control-snap-corner.png`);
    dragging back to (458, 85) returns it to `(138, 81, 1139, 666)`. A
    drag to the top edge (4 px below the top bar) maximizes the window
    (`topMaximize`): no red border, screen diff 47.2% vs desktop, titlebar
    glyph pixels 14, 42, 13 (saved as `xyldara-control-snap-top.png`). A click
    on the maximize button at (1235, 64) restores the frame `(138, 81,
    1139, 666)` (diff 31.1% vs desktop, saved as
    `xyldara-control-snap-restored.png`). A drag on the bottom-right corner
    (2 px outside the frame, inside labwc's 8 px invisible resize border)
    by (-80, -40) resizes width and height together to `(138, 81, 1059,
    626)`: 20812 pixels change in the vacated right strip (x 1061..1137,
    y 84..623) and 6717 in the vacated bottom strip (x 141..1056,
    y 628..664) vs the restored window, and 0 pixels differ from the
    desktop in both (saved as `xyldara-control-corner-resized.png`). A drag
    on the top-left corner by (+40, +20) moves that corner only to
    `(178, 101, 1059, 626)`: 966 pixels change in the vacated top strip
    (x 181..1056, y 83..99) and 5318 in the vacated left strip (x 140..176,
    y 103..623), with 0 pixels vs the desktop in both (saved as
    `xyldara-control-corner-resized-tl.png`). The Settings window has
    `minimumWidth: 820` and `minimumHeight: 460`, so the corner drags stay
    above the minimum size. **Alt+F4** closes the window and the desktop
    returns;
38. a mouse click on **Files** in the dock starts `xyldara-files` and its window
    renders (diff 14.3% vs desktop, saved as `xyldara-files-dock-click.png`);
    the window stays open for the Files checks;
39. **F2** rename in Xyldara Files: the test first creates the fixture
    `/root/lab` from the serial shell (`docs/inner.txt`, `notes.txt`,
    `draft.txt`, `temp.txt`, `trashme.txt`, `undo.txt`). A mouse click on
    **Home** in the Files header
    re-lists `/root`, a click on the `lab` row plus **Enter** opens the
    folder, and a click on the `notes.txt` row selects it and shows its text
    preview (`hello from xyldara-files`; 496 bright pixels in the preview pane,
    UI diff 4.4% vs the empty home window; saved as `xyldara-files-lab.png`).
    With `notes.txt` selected, F2 opens the Rename dialog with the old name
    preselected (UI diff 53.6%, 3460 red pixels on the Rename button, saved
    as `xyldara-files-rename-dialog.png`). The test types `renamed.txt` and
    presses **Enter**: the dialog closes, the list reloads with `renamed.txt`
    selected and its preview, and the green status reads
    `Renamed notes.txt to renamed.txt` (424 green pixels; saved as
    `xyldara-files-renamed.png`). From the serial shell,
    `/root/lab/renamed.txt` has the old content and `notes.txt` is gone;
40. **Copy…** in Xyldara Files (mouse and keyboard): `renamed.txt` is still
    selected. A mouse click on Copy… opens the Copy dialog with the default
    destination preselected; typing `/root/lab/docs` replaces it (dialog UI
    diff 53.6%, 3541 red button pixels, saved as `xyldara-files-copy-dialog.png`)
    and a mouse click on the dialog **Copy** button copies the file:
    `/root/lab/docs/renamed.txt` has the content, both files remain, and the
    green status reads `Copied renamed.txt to /root/lab/docs` (453 green
    pixels, saved as `xyldara-files-copied-file.png`). Then a mouse click on the
    `docs` folder row, Copy…, the typed path `/root`, and a click on **Copy**
    copy the folder recursively: `/root/docs` contains `inner.txt` and
    `renamed.txt`, `/root/lab/docs` is unchanged, and the status reads
    `Copied docs to /root` (231 green pixels, UI diff 0.12% vs after the file
    copy, saved as `xyldara-files-copied-folder.png`);
41. **Move…** in Xyldara Files: a mouse click selects `draft.txt` and a click
    on Move… opens the Move dialog; the test types `/root/lab/docs` (3532 red
    button pixels, saved as `xyldara-files-move-dialog.png`) and presses
    **Enter**: `/root/lab/docs/draft.txt` has `move me`,
    `/root/lab/draft.txt` is gone, the green status reads
    `Moved draft.txt to /root/lab/docs` (405 green pixels), and the list shows
    3 items (UI diff 2.22%, saved as `xyldara-files-moved.png`);
42. **Delete** in Xyldara Files: a mouse click selects `temp.txt` (row 2 after
    the move) and the **Delete** key opens the confirmation dialog
    (`Delete "temp.txt"? You can restore it with Undo.`, 3508 red button
    pixels, saved as `xyldara-files-delete-dialog.png`). A mouse click on the
    dialog **Delete** button removes the file: the green status reads
    `Deleted temp.txt` (236 green pixels), the list shows 2 items, the other
    entries remain on disk, and the UI diff is 0.33% (saved as
    `xyldara-files-deleted.png`). The deleted file waits in the Files session undo
    area (`~/.local/share/xyldara-files/undo`) so Undo can restore it until Files
    closes (checked in check 46); the Files window stays open for the next
    checks;
43. **Trash** and **Undo** in Xyldara Files: a mouse click selects
    `trashme.txt` (row 2) and a mouse click on **Trash** in the toolbar moves it to the
    freedesktop Trash. The check requires `/root/lab/trashme.txt` gone,
    `/root/.local/share/Trash/files/trashme.txt` with the old content, and
    `/root/.local/share/Trash/info/trashme.txt.trashinfo` with
    `Path=/root/lab/trashme.txt` and a `DeletionDate=` line; the list shows
    3 items and the green status reads `Moved trashme.txt to Trash` (336
    green pixels, saved as `xyldara-files-trash.png`). A mouse click on **Undo**
    restores the file: `/root/lab/trashme.txt` has `trash me` again and both
    Trash entries are gone, the green status returns (318 green pixels, UI
    diff 3.49%, saved as `xyldara-files-undo-trash.png`);
44. **multi-select**, the **Replace** prompt, and **Undo**: a mouse click on
    `renamed.txt` (row 1) plus a **Ctrl+click** on `undo.txt` (row 3) selects
    both (the header shows 2 selected). A click on **Copy…**, the typed
    destination `/root/lab/docs`, and a click on the dialog **Copy** button
    hit an existing name, so the dialog turns into the Replace prompt
    `Replace existing item? A file named renamed.txt already exists in that
    folder. Replace it?` with **Cancel** and a red **Replace** button (UI
    diff 54.2%, 3468 red button pixels, saved as
    `xyldara-files-replace-dialog.png`). A click on **Replace** copies
    `undo.txt` and replaces `docs/renamed.txt` (the old copy goes to the
    Trash: `renamed.txt` in Trash files with a `.trashinfo`; green status
    424 pixels, saved as `xyldara-files-replaced.png`). **Ctrl+Z** undoes the
    batch: `docs/undo.txt` is removed, the old `docs/renamed.txt` comes back
    from the Trash, the Trash entries are gone, and the green status returns
    (298 green pixels, UI diff 0.11%, saved as `xyldara-files-undo-replace.png`);
45. **drag and drop** in Xyldara Files: the test presses on the `undo.txt` row
    (row 3), moves the pointer onto the `docs` folder row (row 0, more than
    10 px), and releases: `undo.txt` moves into `docs`
    (`/root/lab/docs/undo.txt` has `undo me`, `/root/lab/undo.txt` is gone,
    `trashme.txt` and `renamed.txt` stay), the green status reads
    `Moved undo.txt to /root/lab/docs` (390 green pixels, UI diff 2.10%,
    saved as `xyldara-files-dragged.png`);
46. **rubber-band selection**, **Trash**, and **Undo** in Xyldara Files: the
    test presses the pointer on the empty list area below the rows at (380,
    470), drags to (600, 300) so the band covers `renamed.txt` (row 1) and
    `trashme.txt` (row 2), and takes a screenshot while the band is visible
    (the translucent red band with a red border; UI diff 5.54%, 37,400
    changed pixels in the band area, saved as `xyldara-files-rubber-band.png`).
    On release both rows are selected, and a mouse click on **Trash** moves
    both to the Trash at once: `/root/lab/renamed.txt` and
    `/root/lab/trashme.txt` are gone, `/root/.local/share/Trash/files/` holds
    both files with `Path=/root/lab/...` `.trashinfo` files, `docs/` stays,
    and the green status reads `Moved 2 items to Trash` (279 green pixels, UI
    diff 4.06%, saved as `xyldara-files-rubber-trash.png`). **Ctrl+Z** restores
    both files and removes both Trash entries (green status 261 pixels, UI
    diff 3.42%, saved as `xyldara-files-rubber-undo.png`);
47. **drag onto a folder with a name conflict** in Xyldara Files: the test
    writes `root copy` into `/root/lab/renamed.txt`, then drags the
    `renamed.txt` row (row 1) onto the `docs` folder row (row 0) while
    `/root/lab/docs/renamed.txt` still exists. The drop opens the **Replace
    existing item?** prompt (`A file named renamed.txt already exists in that
    folder. Replace it?`, UI diff 53.2%, 3464 red button pixels, saved as
    `xyldara-files-drag-replace-dialog.png`). A mouse click on **Replace** moves
    the dragged file over the old copy: `/root/lab/renamed.txt` is gone,
    `/root/lab/docs/renamed.txt` has `root copy`, and the old copy is in the
    Trash with `Path=/root/lab/docs/renamed.txt`; the green status reads
    `Replaced renamed.txt in /root/lab/docs` (488 green pixels, UI diff
    52.9%, saved as `xyldara-files-drag-replaced.png`). **Ctrl+Z** moves the file
    back and restores the old `docs/renamed.txt` from the Trash (green status
    362 pixels, UI diff 0.31%, saved as `xyldara-files-drag-replace-undo.png`);
48. **Undo for Delete** in Xyldara Files: a mouse click selects `trashme.txt`
    (row 2) and the **Delete** key opens the confirmation dialog, which now
    reads `Delete "trashme.txt"? You can restore it with Undo.` (UI diff
    54.4%, 3508 red button pixels, saved as
    `xyldara-files-delete-undo-dialog.png`). A mouse click on the dialog
    **Delete** button removes the file: it is gone from `/root/lab`, it is
    not in the Trash, and it waits in the session undo area
    `/root/.local/share/xyldara-files/undo/trashme.txt` with its content (`trash
    me`); the green status reads `Deleted trashme.txt` (268 green pixels,
    saved as `xyldara-files-delete-undo-done.png`). A mouse click on **Undo**
    restores the file (`trash me` back in `/root/lab`, held copy removed,
    green status `Undid delete of trashme.txt.`, 343 green pixels, UI diff
    3.43%, saved as `xyldara-files-undo-delete.png`). **Alt+F4** then closes the
    Files window, and the check requires that the session undo area
    `~/.local/share/xyldara-files/undo` is gone afterwards;
49. the **New folder** button and **Undo** in Xyldara Files: a mouse click on
    **New folder** in the toolbar (676, 188) opens the New folder dialog
    (`Folder name in "/root/lab"`, an empty name field, **Cancel** and a red
    **Create** button; UI diff 53.5%, 3523 red button pixels, saved as
    `xyldara-files-new-folder-dialog.png`). The test types `projects` and presses
    **Enter**: `/root/lab/projects` exists on disk and the other entries
    remain, the list shows 4 items with `projects` selected and its folder
    preview, and the green status reads `Created folder projects` (295 green
    pixels, UI diff 53.0%, saved as `xyldara-files-new-folder.png`). **Ctrl+Z**
    removes the empty folder again (`/root/lab/projects` is gone, 3 items),
    and the green status reads `Undid new folder of projects.` (342 green
    pixels, UI diff 3.49%, saved as `xyldara-files-new-folder-undo.png`);
50. the **search box** in Xyldara Files: a mouse click on the search box in the
    header (625, 137) plus the typed text `inner` and **Enter** searches
    below `/root/lab`. Only `/root/lab/docs/inner.txt` matches, so the list
    header reads **SEARCH RESULTS** with `1 match · Esc clears` and the one
    row shows `inner.txt` with its folder `/root/lab/docs`; the green status
    reads `Found 1 item matching "inner" in /root/lab` (467 green pixels, UI
    diff 0.85% vs the folder after the new-folder Undo, saved as
    `xyldara-files-search.png`). A mouse click on the result row selects it and
    previews it (`inside docs`; 387 bright pixels in the preview pane, saved
    as `xyldara-files-search-preview.png`). **Enter** opens the containing folder
    `/root/lab/docs` with `inner.txt` selected and clears the search box
    again (387 bright pixels in the preview pane, UI diff 5.6% vs the search
    result, saved as `xyldara-files-search-revealed.png`);
51. the test starts the simulated Wi-Fi access point from the serial shell
    (`/usr/local/bin/xyldara-wifi-sim start`: `mac80211_hwsim` radios `wlan0`
    and `wlan1`, `hostapd` WPA2-PSK access point `Xyldara-Lab` on `wlan1`,
    `dnsmasq` DHCP on `192.168.60.0/24`), opens Xyldara Control from the
    dock, clicks the **Network** row in the sidebar (236, 292) with the
    mouse, and clicks **Scan** in the Wi-Fi card. The Network pane lists
    only managed Ethernet and Wi-Fi devices (`enp0s2`, `wlan0`). The check
    requires `wlan0` and the network in `xyldara-control --network-json`
    (signal 100%, security WPA2), the green result message in the fixed bar
    (254 accent pixels), and a screen diff of 12.6% vs the pane before the
    scan (saved as `xyldara-control-wifi-list.png` and
    `xyldara-control-wifi-scan.png`);
52. the network row sits below the fold under the result bar, so the test
    scrolls the pane with four mouse wheel notches (saved as
    `xyldara-control-wifi-scrolled.png`) and clicks the **Xyldara-Lab** row: the
    join form opens, scrolls into view, and shows the red **Connect** button
    (screen diff 12.6%, 2210 red button pixels, saved as
    `xyldara-control-wifi-join.png`). A mouse click on the password field plus
    `wrongpass` and a click on **Connect** is rejected: the form stays open,
    the red message bar shows the `nmcli` error (2077 red pixels, saved as
    `xyldara-control-wifi-join-failed.png`), and `wlan0` stays disconnected.
    The test clicks the field again, clears it (`End` and nine Backspace
    keys), types `xyldara-wifi-pass`, and clicks **Connect**: `wlan0`
    connects as `Xyldara-Lab` with DHCP IPv4 `192.168.60.18/24`, the JSON
    snapshot shows the Wi-Fi entry `in_use`, and the green message reads
    `Joined Wi-Fi network "Xyldara-Lab".` (431 green pixels, screen diff
    13.5%, saved as `xyldara-control-wifi-joined.png`);
53. a mouse click on the **Audio** row in the Settings sidebar (236, 340)
    opens the Audio pane: the volume card shows the default sink `Built-in
    Audio Analog Stereo`, the volume `40%`, a green level meter, the
    buttons **Volume down**, **Volume up**, and **Mute**, and the **OUTPUT
    DEVICES** list with the one sink, its node name
    `alsa_output.pci-0000_00_03.0.analog-stereo`, and a green **Default**
    badge (saved as `xyldara-control-audio-pane.png`).
    `wpctl get-volume @DEFAULT_AUDIO_SINK@`
    reports 0.40: a mouse click on **Volume down** (420, 316) gives 0.35 and
    a click on **Volume up** (522, 316) gives 0.40 again (saved as
    `xyldara-control-audio-volume-down.png` and
    `xyldara-control-audio-volume-up.png`). The green level-meter fill drops
    from 2332 to 2044 pixels and returns to 2332; the screen diffs are 0.48%
    and 0.67%;
54. a mouse click on **Mute** (627, 314) toggles the output: `wpctl`
    reports `[MUTED]`, the meter turns grey (0 green pixels), the state text
    turns into a red "Muted" (208 red pixels), and the button becomes a red
    **Unmute** (diff 0.50%, saved as `xyldara-control-audio-muted.png`). A
    second click unmutes: `wpctl` reports no mute flag, the green fill
    returns (2332 pixels), the red text and red button are gone, and the
    volume stays 0.40 (diff 0.50%, saved as
    `xyldara-control-audio-unmuted.png`);
55. the output-device picker and hot-plug watch: the test adds a second real
    PipeWire sink (`xyldara_lab_output`, description `Xyldara Lab Output`; a null
    sink created with `pw-cli create-node` from the serial shell, node id 58
    in this run) and waits 3.6 s without clicking anything: the hot-plug
    watch (1.5 s timer) adds the row on its own. The **OUTPUT DEVICES** list
    then has two rows: `Built-in Audio Analog Stereo`
    (`alsa_output.pci-0000_00_03.0.analog-stereo`) with the green **Default**
    badge, and `Xyldara Lab Output` (`xyldara_lab_output`) below it (badge green
    pixels 120 on row 1, 0 on row 2; saved as
    `xyldara-control-audio-outputs.png`). A mouse click on the `Xyldara Lab
    Output` row (760, 430) makes it the default output through WirePlumber:
    `wpctl inspect @DEFAULT_AUDIO_SINK@` reports `xyldara_lab_output`,
    `xyldara-control --audio-json` lists 2 outputs with `xyldara_lab_output` as the
    default, the pane shows 100% volume and "Default output changed.", and
    the green **Default** badge moves to row 2 (120 green pixels on row 2, 0
    on row 1, UI diff 3.83%; saved as
    `xyldara-control-audio-output-picked.png`). A mouse click on the `Built-in
    Audio Analog Stereo` row (760, 383) makes the HDA sink the default again
    (`alsa_output.pci-0000_00_03.0.analog-stereo`, 40% volume, badge back on
    row 1: 120 / 0 green pixels, UI diff 5.92%; saved as
    `xyldara-control-audio-output-back.png`). `pw-cli destroy 58` removes the
    null sink; 3.5 s later, again without a click, the lab row is gone from
    the pane (its title band bright pixels drop 485 → 0, UI diff 9.16%,
    saved as `xyldara-control-audio-output-gone.png`) and
    `xyldara-control --audio-json` lists only the built-in sink again;
56. the input (default source) controls: the emulated HDA duplex codec has
    the default source `alsa_input.pci-0000_00_03.0.analog-stereo`
    (`Built-in Audio Analog Stereo`, `wpctl` volume 1.00). The **INPUT
    VOLUME** card sits below the output cards (buttons at (426, 497),
    (543, 497), and (631, 497); green meter fill in (360, 455)-(1110, 478)).
    A mouse click on **Volume down** gives 0.95 and a click on **Volume up**
    gives 1.00 again (meter green pixels 5844 → 5556 → 5844, UI diffs 0.37%
    and 0.58%, saved as `xyldara-control-audio-input.png`,
    `xyldara-control-audio-input-down.png`, `xyldara-control-audio-input-up.png`).
    A click on **Mute** sets the default source mute flag: `wpctl` reports
    `[MUTED]`, the meter turns grey (0 green pixels), the state text turns
    red "Muted", and the button becomes a red **Unmute** (diff 1.13%, saved
    as `xyldara-control-audio-input-muted.png`); a second click clears the flag
    (5844 green pixels, diff 0.83%, saved as
    `xyldara-control-audio-input-unmuted.png`);
57. the application mixer: the test writes an 8 MiB, 48 kHz, 16-bit mono
    silent WAV file (`/tmp/xyldara-tone.wav`) and starts `pw-cat -p` on it for
    up to 80 s from the serial shell. Without a click, the hot-plug watch
    lists the playback stream in **APPLICATIONS**: the row shows the app
    name `pw-cat`, 100%, **Vol -**, **Vol +**, and **Mute** (row bright
    pixels 701, UI diff 2.25% vs before the stream, saved as
    `xyldara-control-audio-app.png`). A mouse click on **Vol -** (921, 575)
    gives `wpctl get-volume <node>` 0.95 and **Vol +** (988, 575) returns it
    to 1.00; **Mute** (1079, 575) sets the stream mute flag and **Unmute**
    (1065, 575) clears it, with the row redrawn each time (`-app-down.png`,
    `-app-up.png`, `-app-muted.png`, `-app-unmuted.png`). After `pkill -x
    pw-cat` and 3.6 s the JSON stream list is empty again and the pane drops
    the row (UI diff 2.43% vs the listed row, saved as
    `xyldara-control-audio-app-gone.png`);
58. a mouse click on the **System** row (236, 202) in the Settings sidebar
    redraws the pane (screen diff 13.5% vs the Audio pane) and moves the red
    selection accent bar to the System row (54 accent pixels on the clicked
    row, 0 on the previous row; saved as `xyldara-control-system.png`). The pane
    shows the **COMPUTER NAME** card (field and red **Apply** button), the
    **REGIONAL** card (`UTC · C.UTF-8`, five TIME ZONE chips with
    America/Chicago, LANGUAGE chips), and the **KEYBOARD** card (`us`, English
    (US) and Deutsch chips) above
    the OS, kernel 7.3.11-arch1-2, hostname `xyldara-live`, x86_64, and the
    QEMU machine;
59. the **COMPUTER NAME** field and **Apply** button: a mouse click on the
    field (500, 300), **Ctrl+A**, the typed name `xyldara-lab`, and a mouse
    click on **Apply** (672, 294) set the hostname through `hostnamectl`:
    `/proc/sys/kernel/hostname` and `xyldara-control --system-json` both report
    `xyldara-lab`, the hostname fact row updates, and the green message
    `Computer name changed.` shows below the field (289 green pixels, UI
    diff 0.23%, saved as `xyldara-control-system-hostname.png`). The test then
    runs `xyldara-control --system-action set-hostname xyldara-live` from the
    serial shell (`Computer name changed.`, rc=0) and checks that the
    kernel hostname is `xyldara-live` again (the change lasts for the live
    session only);
60. the **REGIONAL** card: the TIME ZONE row has five chips (UTC,
    Europe/Berlin, America/New_York, America/Chicago, Asia/Tokyo). A mouse
    click on the **Europe/Berlin** chip (458, 429) changes the live system
    through `timedatectl`: `timedatectl show -p Timezone --value` and
    `xyldara-control --system-json` report `Europe/Berlin`, `date +%Z` reports
    `CET` (or `CEST` in summer), `/etc/localtime` links to
    `../usr/share/zoneinfo/Europe/Berlin`, the card summary reads
    `Europe/Berlin · C.UTF-8` with the Europe/Berlin chip highlighted in
    red, and the green message `Time zone changed to Europe/Berlin.` shows
    (414 green pixels, UI diff 0.72%, saved as
    `xyldara-control-system-timezone.png`). A mouse click on the
    **America/Chicago** chip (718, 429) sets US Central time: the JSON and
    `timedatectl` report `America/Chicago`, `date +%Z` reports `CST` in
    winter (the run date is December; `CDT` in summer), `/etc/localtime`
    links to `../usr/share/zoneinfo/America/Chicago`, the summary reads
    `America/Chicago · C.UTF-8` with that chip highlighted, the green
    message `Time zone changed to America/Chicago.` shows (445 green pixels,
    UI diff 0.82%, saved as `xyldara-control-system-cst.png`), and the top-bar
    clock shows the Central time. A mouse click on the **Deutsch** chip
    (614, 482) in the **LANGUAGE** row runs `localectl set-locale
    LANG=de_DE.UTF-8`: `/etc/locale.conf` has `LANG=de_DE.UTF-8`, `locale -a`
    lists `de_DE.utf8`, `--system-json` reports `de_DE.UTF-8` (time zone
    still `America/Chicago`), the card summary reads `America/Chicago ·
    de_DE.UTF-8` with the Deutsch chip highlighted, and the green message
    `Language set to Deutsch. It applies to new sessions.` shows (579 green
    pixels, UI diff 0.60%, saved as `xyldara-control-system-locale.png`). The
    test then runs `xyldara-control --system-action set-timezone Mars/Olympus`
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
    `xyldara-control-system-keyboard.png`). The CLI rejects `set-keymap xx`
    (rc=1, `Unknown keyboard layout. Pick one of the listed layouts.`,
    keyboard stays `de`), and `set-keymap us` (rc=0) restores `KEYMAP=us`,
    `XKB_DEFAULT_LAYOUT=us`, and JSON `keyboard: us`;
62. the **NETWORK PROXY** card (below the fold): the test moves the pointer
    over the System pane (700, 450), scrolls the pane down with four mouse
    wheel notches, and takes a before screenshot. A mouse click on the proxy
    field (495, 408), Ctrl+A, typing `proxy.lab:8080` (the colon is sent as
    Shift+;), and a click on **Apply** (670, 408) writes
    `/etc/xyldara/proxy.conf` (`http_proxy=http://proxy.lab:8080`,
    `https_proxy=http://proxy.lab:8080`) and `/etc/profile.d/xyldara-proxy.sh`;
    a new login shell (`bash -lc`) prints `http_proxy`, `https_proxy`,
    `HTTPS_PROXY` = `http://proxy.lab:8080` and `no_proxy` =
    `localhost,127.0.0.1,::1`; `--system-json` reports `proxy:
    http://proxy.lab:8080`, the card summary and field show that URL, and
    the green message `Proxy set to http://proxy.lab:8080. It applies to new
    login shells.` shows (697 green pixels, UI diff 0.80% vs the before
    screenshot, saved as `xyldara-control-system-proxy.png`). The CLI rejects
    `ftp://proxy.lab:8080`, an empty value, and `not a url` (all rc=1,
    `Type a proxy like http://host:port.`) and keeps the saved proxy. A
    mouse click on **Clear** (742, 408) removes both files, a new login
    shell has empty `http_proxy` and `no_proxy`, `--system-json` reports
    `proxy: ""`, the field and summary read empty / `Not set`, and the green
    message `Proxy cleared. New login shells go direct.` shows (448 green
    pixels, UI diff 0.53% vs the applied screenshot, saved as
    `xyldara-control-system-proxy-cleared.png`);
63. a mouse click on the **Hardware** row (236, 248) redraws the pane
    (screen diff 18.0% vs System; 54 accent pixels on the Hardware row, 0 on
    the System row; saved as `xyldara-control-hardware.png`). The pane shows the
    CPU, memory, graphics, storage, and firmware rows;
64. a mouse click on the **Display** row (236, 386) redraws the pane (screen
    diff 19.1% vs Hardware; 54 accent pixels on the Display row, 0 on the
    Hardware row; saved as `xyldara-control-display.png`). The pane shows the
    **SCREEN** card (`Virtual-1 · 1280 × 800 · scale 100%`, 22 mode chips
    with 1280 × 800 highlighted, and the **100%** / **75%** scale buttons),
    the **TOP BAR CLOCK** card, and the fact rows below them (1280 × 800,
    `wayland`, `software`, GPU, rendering);
65. the **TOP BAR CLOCK** buttons: the test clicks the Display row again
    (the proxy check left the window on the scrolled System pane; the pane
    switch resets the scroll position to the top), then clicks
    **Seconds** (580, 572) and waits 2.3 s. `/etc/xyldara/display.conf` now
    has `clock_seconds=1` (`xyldara-control --display-json`), the clock in the
    top bar reads `HH:MM:SS`, and the green message `Display settings
    changed.` appears (clock bright pixels in (1090, 6)-(1172, 46) 241 →
    331; the right-aligned group pushes the status pill left from x 981 to
    955; pane diff 0.61%, saved as `xyldara-control-display-clock-seconds.png`).
    A second click returns to 223 pixels and pill x 981 (saved as
    `xyldara-control-display-clock-off.png`). A click on **24-hour clock**
    (442, 572) switches to 12-hour time (`clock24=false`; the clock reads
    `11:05 PM`, 302 bright pixels, pill x 959; saved as
    `xyldara-control-display-clock-12h.png`), and a second click switches back
    (`clock24=true`, 223 pixels, pill x 981; saved as
    `xyldara-control-display-clock-24h.png`);
66. the **SCREEN** controls: `xyldara-control --display-json` (with the session
    environment for `wlr-randr`) reports `Virtual-1`, 1280x800, scale 1.0,
    and 22 modes including 1024x768. A mouse click on the **1024 × 768**
    chip (588, 316) changes the labwc output mode: `--display-json` reports
    1024x768, the screendump is 1024x768, the green message `Display mode
    changed to 1024 × 768.` shows (419 green pixels; saved as
    `xyldara-control-display-mode-1024.png`), and the Settings window keeps its
    screen position (its right edge is cut by the 1024-px screen). With the
    pointer mapped over the 1024x768 screen, a click on the **1280 × 800**
    chip (778, 316, the same screen position) restores the mode:
    `--display-json` reports 1280x800, the screendump is 1280x800, and the
    green message `Display mode changed to 1280 × 800.` shows (430 green
    pixels; saved as `xyldara-control-display-mode-back.png`). A mouse click on
    **75%** (468, 462) sets the output scale to 0.75: the desktop and the
    Settings window redraw at 0.75 size (screen diff 38.9% vs 100%, 140
    green pixels in the 0.75-scaled message box for `Display scale changed
    to 75%.`; saved as `xyldara-control-display-scale-75.png`). A click on
    **100%** at the scaled position (300, 347 = 0.75 × (400, 462)) restores
    scale 1.0: the screendump matches the restored-mode screenshot (0.20%
    diff) and the first Display pane screenshot (0.24% diff; saved as
    `xyldara-control-display-scale-back.png`). The check requires every state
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
    `xyldara-control-audio-refresh-before.png` and
    `xyldara-control-audio-refresh.png`). Setting the sink back to 0.40 from the
    shell and clicking **Refresh** again restores 40% and 2332 green pixels
    (25 timestamp pixels changed, saved as
    `xyldara-control-audio-refresh-restored.png`);
68. the **F5** key in the Settings window (no mouse click): with the Audio
    pane at 40%, `wpctl set-volume @DEFAULT_AUDIO_SINK@ 0.25` from the serial
    shell leaves the pane at 40% (saved as
    `xyldara-control-audio-f5-before.png`); pressing **F5** re-reads the sink:
    the pane shows 25%, the meter green fill drops from 2332 to 1452 pixels,
    the red Audio selection accent stays on the Audio row (at least 30 accent
    pixels in both F5 screenshots), 61 pixels of the
    "Updated" time change, and the screen diff is 0.11% (saved as
    `xyldara-control-audio-f5.png`). Compared with the Refresh-button screenshot
    at the same 25% volume, 36 pixels inside the "Updated" time box differ
    (the new time) and 0 pixels outside it differ inside the Settings window
    frame `(139, 82, 1140, 667)` (the desktop clock in the top bar is outside
    the frame and can tick between the two screenshots). Setting the sink back to
    0.40 and pressing **F5** again restores 40% and 2332 green pixels (29
    timestamp pixels changed, saved as `xyldara-control-audio-f5-restored.png`).
    Alt+F4 closes Settings and `xyldara-wifi-sim stop` removes the simulated
    radios;
69. the hardware test kit: `systemctl is-active getty@tty2.service` reports
    `active` (the text console on tty2 for physical-machine runs). From the
    serial shell the test runs `/usr/local/bin/xyldara-hw-report --tone
    /tmp/xyldara-hw-kit` while the desktop session is up. The command exits 0 and
    writes `/tmp/xyldara-hw-kit/xyldara-hw-report-<timestamp>/report.md`,
    `hardware.json`, and `logs/`. The test reads `hardware.json` and
    `report.md` back over the serial console, saves the report as
    `hardware-kit-report.md`, and requires: `hardware.json` is valid `xyldara-hwd`
    JSON (schema 1, `tool` `xyldara-hwd`, CPU cores, a GPU, an audio card, the DMI
    vendor and product) and the product name appears in `report.md`;
    `report.md` has all 18 sections (tester notes, xyldara-hwd summary, system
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
    **Power** in the dock, saved as `xyldara-power-panel-restart.png`) calls
    `systemctl reboot`. The check requires the systemd reboot target
    ("Reached target System Reboot", "Finished System Reboot") and the
    kernel line `reboot: Restarting system` within 30 s, a running QEMU
    process, the release marker and serial shell banner on the second boot,
    the login screen again (`xyldara-lockscreen` running, `xyldara-shell` not
    running, `XYLDARA_LOGIN_READY` in the new boot's journal, saved as
    `xyldara-login-restarted.png`), a second sign-in after a mouse click on the
    password field plus `root`/`xyldara` (`XYLDARA_LOGIN_SUCCESS`),
    `xyldara-shell` back, the greeter gone, and the desktop restored (diff 0.0%
    vs the first desktop, saved as `xyldara-desktop-restarted.png`);
71. as the final check, a mouse click on **Power** in the dock opens the Power
    panel (saved as `xyldara-power-panel-poweroff.png`), a mouse click on
    **Power off** calls `systemctl poweroff`, and the VM shuts down cleanly:
    QEMU exits with code 0 in 3.9 s, and the serial console (after terminal
    color codes are removed) shows the systemd power-off target ("Reached
    target System Power Off", "Finished System Power Off") and ends in
    `reboot: Power down`.

Artifacts go to `build/iso-test-artifacts/` (serial log, JSON results, PPM/PNG
screenshots).

### Recorded result (2027-01-01, 0.7.0 with Xyldara Runtime, Store, Browser, Defender, AI, Performance, Security, Recovery, and Installer previews)

- `tests/test-iso-boot.py`: **97/97 checks passed in 1640.0 s** with KVM and
  OVMF, Linux 7.3.11-arch1-2 x86_64, hostname `xyldara-live`, ISO label/UUID
  `2026-01-01-00-00-00-00`, desktop 1280x800, `compositor=labwc`,
  `shell=xyldara-shell`, `platform=wayland`, Qt Quick software backend.
- Login manager: `xyldara-login` starts labwc with `/etc/xyldara-login/labwc/rc.xml`
  and `xyldara-lockscreen --login --result /run/user/0/xyldara-login.result`.
  `XYLDARA_LOGIN_READY ... user=root accounts=root,xyldara image=live` appears
  in the journal, and the login screen renders with the session-picker chips `root`
  (selected) and `xyldara` above the focused password field (lit=55.56%,
  accent=0.36%, saved as `xyldara-login.png`). A mouse click outside unfocuses
  the field (diff 0.17%) and typing "wrong" plus Enter is ignored; a mouse
  click on the field focuses it (diff 0.17%), and the wrong password then
  produces `XYLDARA_LOGIN_FAILED` and an error (diff 1.97% vs the login
  screen).
- Multi-user session picker: `seatd.service` is active (`/run/seatd.sock`
  root:seat) and `/etc/passwd` has `xyldara` (uid 1000, `/home/xyldara`, groups
  `seat,audio,video,input,render`). A mouse click on the `xyldara` chip switches
  the login screen to xyldara (avatar R→X, diff 2.52% vs the root screen, saved
  as `xyldara-login-xyldara.png`). `xyldara` (root's password) is rejected for `xyldara`
  (`XYLDARA_LOGIN_FAILED ... mode=login user=xyldara`, error diff 1.97%, saved
  as `xyldara-login-xyldara-error.png`), and `xyldarauser` is accepted
  (`XYLDARA_LOGIN_SUCCESS ... user=xyldara`, `XYLDARA_SESSION_USER user=xyldara
  uid=1000`); the greeter exits and `xyldara-session` runs as xyldara. `labwc`,
  `xyldara-shell`, `pipewire`, and `wireplumber` are owned by `xyldara`; `xyldara-shell`
  has `HOME=/home/xyldara`, `USER=xyldara`, `LOGNAME=xyldara`,
  `XDG_RUNTIME_DIR=/run/user/1000` (owned by `xyldara`, mode 700), the session
  bus `unix:path=/run/user/1000/bus`, and `LIBSEAT_BACKEND=seatd`; the
  `xyldara-shell` journal carries `XYLDARA_SHELL_READY version=0.7.0`, and the
  xyldara desktop renders (lit=30.60%, accent=0.30%, saved as
  `xyldara-desktop-xyldara.png`).
- Per-user settings as `xyldara`: `xyldara-control --system-json` as `xyldara` reports
  `"perUser": true` (keyboard `us`, proxy empty, time zone `UTC`), and
  `set-hostname xyldara-nope`, `set-timezone Europe/Berlin`, and
  `set-locale de_DE.UTF-8` are refused with `System-wide changes need the
  root account.` (hostname stays `xyldara-live`, time zone `UTC`, no `LANG=` or
  `KEYMAP=` change). F10 then Enter opens Xyldara Control as `xyldara` (window
  diff 31.71%, owner `xyldara`). A click on the **Deutsch** chip writes
  `/home/xyldara/.config/xyldara/keyboard.conf` (`layout=de`, owner `xyldara:xyldara`),
  leaves `/etc/vconsole.conf` unchanged (`KEYMAP=de` lines 0), shows the
  green message "Keyboard layout set to Deutsch. It applies to new
  sessions of this user." (769 green pixels, UI diff 0.48%, saved as
  `xyldara-control-xyldara-keyboard.png`), and JSON reports keyboard `de`. The
  proxy field plus **Apply** writes `/home/xyldara/.config/xyldara/proxy.conf`
  (`http_proxy`/`https_proxy` = `http://proxy.lab:8080`, owner `xyldara:xyldara`),
  does not write `/etc/xyldara/proxy.conf` or `/etc/profile.d/xyldara-proxy.sh`,
  shows the green message "Proxy set to http://proxy.lab:8080. It applies
  to new sessions of this user." (781 green pixels, UI diff 11.53%, saved
  as `xyldara-control-xyldara-proxy.png`), and JSON reports the URL; the CLI
  rejects `ftp://proxy.lab:8080` and an empty proxy. A click on the
  **24-hour clock** button in the Display pane writes
  `/home/xyldara/.config/xyldara/display.conf` (`clock24=0`, owner `xyldara:xyldara`),
  leaves `/etc/xyldara/display.conf` without `clock24=0`, switches the xyldara
  top bar clock to 12-hour format (224 → 296 bright pixels, the
  "Wayland · labwc" pill moves from x 981 to 959, saved as
  `xyldara-control-xyldara-clock.png`), and JSON reports `clock24=false`,
  `perUser=true`, path `/home/xyldara/.config/xyldara/display.conf`. As `xyldara`,
  the Audio pane reports the xyldara session's sink (available, 1 output) and
  the Display pane's `wlr-randr` shows 1280x800 at scale 1. Alt+F4 closes
  Settings back to the desktop (diff 0.23%, saved as
  `xyldara-desktop-xyldara-after-settings.png`).
- Second xyldara session and return to login: from the serial console the test
  runs `pkill -TERM -u xyldara`: `XYLDARA_SESSION_END user=xyldara` is logged, the
  login screen returns (`XYLDARA_LOGIN_READY` again, diff 0.11% vs the
  first login screen, saved as `xyldara-login-returned.png`), and no `xyldara`
  process remains. A mouse click on the `xyldara` chip and xyldara's password start
  a second xyldara session (saved as `xyldara-login-xyldara-second.png`): `xyldara-shell`'s
  environment has `http_proxy`, `https_proxy`, `HTTP_PROXY`, and
  `HTTPS_PROXY` = `http://proxy.lab:8080`, the user labwc environment file
  `/home/xyldara/.config/labwc/environment` has `XKB_DEFAULT_LAYOUT=de` on one
  line, the xyldara desktop renders at 1280x800, and the top bar clock shows
  the 12-hour format (224 → 321 bright pixels, saved as
  `xyldara-desktop-xyldara-peruser.png`). `pkill -TERM -u xyldara` ends the second
  session: the login screen returns and no `xyldara` process remains.
- Root sign-in after the xyldara sessions: a mouse click on the `root` chip and
  on the password field plus `root`/`xyldara` gives `XYLDARA_LOGIN_SUCCESS
  ... user=root`; the greeter exits, `xyldara-session` starts as root
  (`XYLDARA_SESSION_START ... user=root`), and `xyldara-shell` runs as `root`.
- Lock screen: Super+L starts `xyldara-lockscreen`; `XYLDARA_LOCK_ACTIVE` is
  logged, F10 does not open the Start launcher, and the lock screen renders
  (diff 53.9% vs desktop, lit=54.30%, accent=0.16%). A click outside
  unfocuses the field (diff 0.17%) and typing is ignored; a click on the
  field plus a wrong password gives `XYLDARA_LOCK_FAILED` with an error
  (diff 1.95%) and stays locked; a click on the field plus `xyldara` gives
  `XYLDARA_LOCK_UNLOCKED` and the desktop returns (diff 0.0%).
- Mouse paths: a click on dock **Power** opens the Power panel (diff 4.4%
  vs desktop); a click on **Lock** in the panel shows the lock screen (diff
  53.9%) and a click on the password field plus the password restores the
  desktop (diff 0.0%). A click on dock **Start** opens the Start launcher
  (diff 16.6%); a click on its **Settings** row opens Xyldara Control (diff
  31.7%). A click on dock **Settings** opens Settings (diff 32.1%) and leaves
  the window open for the titlebar checks; a click on dock **Files** opens
  Files (diff 14.3%) and leaves it open for the Files checks. In the Network pane, a click on
  **Disconnect** drops `enp0s2` (UI diff 16.6%), a click on **Connect**
  brings DHCP back (UI diff 0.8%), and clicks on the Wi-Fi radio button turn
  it off (UI diff 0.8%) and on again (UI diff 0.07%). The result message is
  a fixed bar above the scrolling pane and shifts the pane down 45 px while
  it is shown; the test uses the shifted coordinates. The pane lists only
  managed Ethernet and Wi-Fi devices, so the simulated access point radio,
  the P2P companion, and the `hwsim0` monitor do not appear as cards.
- Xyldara Files operations: on a `/root/lab` fixture (`docs/inner.txt`,
  `notes.txt`, `draft.txt`, `temp.txt`, `trashme.txt`, `undo.txt`), a Home
  click and a click on the
  `lab` row plus Enter opened the folder, and a click on `notes.txt` showed
  its text preview (496 bright pixels, saved as `xyldara-files-lab.png`). F2
  opened the Rename dialog (diff 53.6%, 3460 red button pixels), and the
  typed name `renamed.txt` plus Enter renamed the file on disk (old name
  gone, content kept) with the green status `Renamed notes.txt to
  renamed.txt` (424 green pixels). Copy… with the typed destination
  `/root/lab/docs` and a click on the dialog Copy button copied
  `renamed.txt` into `docs` (453 green pixels); a second Copy… on the `docs`
  folder with `/root` copied the folder recursively (`/root/docs` got
  `inner.txt` and `renamed.txt`; 231 green pixels, diff 0.12%). Move… on
  `draft.txt` with `/root/lab/docs` and Enter moved it (`move me` in
  `docs/draft.txt`, source gone; 405 green pixels, diff 2.22%). The Delete
  key on `temp.txt` opened the confirmation dialog, and a click on its
  Delete button removed the file (236 green pixels, diff 0.33%). A click on
  `trashme.txt` plus the toolbar **Trash** button moved it to
  `/root/.local/share/Trash/files/trashme.txt` with a `.trashinfo`
  (`Path=/root/lab/trashme.txt`, `DeletionDate=`; 336 green pixels, saved as
  `xyldara-files-trash.png`), and a click on **Undo** restored it and removed
  both Trash entries (318 green pixels, diff 3.49%, saved as
  `xyldara-files-undo-trash.png`). A click on `renamed.txt` plus a Ctrl+click on
  `undo.txt` selected both; Copy… to `/root/lab/docs` then opened the
  Replace prompt for the existing `renamed.txt` (diff 54.2%, 3468 red button
  pixels, saved as `xyldara-files-replace-dialog.png`). **Replace** copied
  `undo.txt` and replaced `docs/renamed.txt`, moving the old copy to the
  Trash (424 green pixels, saved as `xyldara-files-replaced.png`); **Ctrl+Z**
  removed `docs/undo.txt` and restored the old `docs/renamed.txt` from the
  Trash (298 green pixels, diff 0.11%, saved as
  `xyldara-files-undo-replace.png`). A drag of `undo.txt` (row 3) onto the
  `docs` folder row (row 0) moved it into `docs` (390 green pixels, diff
  2.10%, saved as `xyldara-files-dragged.png`). A rubber band dragged from the
  empty list area across `renamed.txt` and `trashme.txt` (5.54% mid-drag
  diff, 37,400 changed pixels) selected both rows; **Trash** moved both to
  the Trash in one step (`Moved 2 items to Trash`, 279 green pixels, diff
  4.06%) and **Ctrl+Z** restored both and removed both Trash entries (261
  green pixels, diff 3.42%). Dragging `renamed.txt` onto the `docs` folder
  row while `docs/renamed.txt` existed opened the **Replace existing item?**
  prompt (diff 53.2%, 3464 red button pixels) instead of a red status;
  **Replace** put the dragged file (`root copy`) at `docs/renamed.txt` and
  moved the old copy to the Trash (488 green pixels, diff 52.9%), and
  **Ctrl+Z** restored both files and removed the Trash entry (362 green
  pixels, diff 0.31%). The Delete key on `trashme.txt` opened the dialog
  `Delete "trashme.txt"? You can restore it with Undo.` (3508 red button
  pixels); **Delete** removed the file from the folder while it waited in
  `~/.local/share/xyldara-files/undo/trashme.txt` (not in the Trash; 268 green
  pixels), and **Undo** restored it with its content and removed the held
  copy (343 green pixels, diff 3.43%). A mouse click on **New folder**
  opened the dialog (`Folder name in "/root/lab"`, 3523 red button pixels,
  diff 53.5%, saved as `xyldara-files-new-folder-dialog.png`); the typed name
  `projects` plus Enter created `/root/lab/projects` (4 items, `projects`
  selected with the folder preview, green `Created folder projects`, 295
  green pixels, diff 53.0%, saved as `xyldara-files-new-folder.png`), and
  **Ctrl+Z** removed the empty folder again (3 items, green `Undid new
  folder of projects.`, 342 green pixels, diff 3.49%, saved as
  `xyldara-files-new-folder-undo.png`). A mouse click on the header search box
  plus `inner` and Enter searched below `/root/lab`: the header read
  **SEARCH RESULTS** (`1 match · Esc clears`), the one row showed
  `inner.txt` with `/root/lab/docs`, and the green status read `Found 1
  item matching "inner" in /root/lab` (467 green pixels, diff 0.85%, saved
  as `xyldara-files-search.png`). A click on the result previewed `inside docs`
  (387 bright pixels, saved as `xyldara-files-search-preview.png`), and Enter
  opened `/root/lab/docs` with `inner.txt` selected and the search box
  cleared (387 bright pixels, diff 5.6%, saved as
  `xyldara-files-search-revealed.png`). Closing Files with Alt+F4 removed
  the session undo folder. All results were checked on disk from the serial
  shell.
- Titlebar buttons and mouse window management: the focused window frame is
  measured from the red 1 px border of the Xyldara theme, and the titlebar
  button centers are `x1-75` (iconify), `x1-45` (maximize), and `x1-15`
  (close) at `y0+13`. A click on **maximize** fills the usable area between
  top bar and dock (screen diff 33.4% vs the window, light glyph pixels 14,
  42, 13 in the button boxes, saved as `xyldara-control-maximized.png`); a
  second click restores the frame `(139, 82, 1140, 667)` (diff 0.41%). A
  click on **iconify** hides the window (diff 0.03% vs desktop, process still
  running, saved as `xyldara-control-minimized.png`); **Alt+Tab** brings it back
  to the same frame (diff 0.41%). A titlebar drag (+60, +15) moves the frame
  to `(199, 96, 1200, 681)` (diff 20.5%, saved as
  `xyldara-control-moved.png`); a drag on the right edge 2 px outside the frame
  by (-120, 0) resizes it to `(199, 96, 1080, 681)`. In the 120 px strip the
  window gave up (x 1082..1198, y 99..678) 36703 pixels change vs the moved
  window and 0 pixels differ from the desktop screenshot (screen diff 5.4%,
  saved as `xyldara-control-resized.png`). The titlebar **close** button exits
  `xyldara-control` and the desktop returns (diff 0.0%, saved as
  `xyldara-control-titlebar-close.png`).
- Window snapping and corner resizing: after the titlebar Close check the
  test reopens Settings with Super+Return (frame `(139, 82, 1140, 667)`,
  1002x586 px). A titlebar drag to x 1276 (within 10 px of the right edge,
  far from a corner) snaps the window to the right half of the usable area,
  `(640, 52, 1279, 697)` (diff 20.5% vs desktop, saved as
  `xyldara-control-snap-right.png`). Dragging the snapped titlebar center to
  (458, 95) restores the centered window `(138, 82, 1139, 667)` (diff
  2.48% vs the reopened window from a 1 px shift, saved as
  `xyldara-control-snap-unsnapped.png`); the unsnap drags keep the pointer
  grab offset from the old window origin. The same drag to the left edge
  snaps it to the left half `(0, 52, 639, 697)` (diff 20.7%, saved as
  `xyldara-control-snap-left.png`). A drag ending at (4, 56), within 50 px
  (`cornerRange`) of the top-left corner, snaps it to a quarter of the
  usable area, `(0, 52, 639, 374)` (diff 9.9%, saved as
  `xyldara-control-snap-corner.png`), and dragging the quarter's titlebar to
  (458, 85) returns it to `(138, 81, 1139, 666)`. A drag ending at the top
  edge (640, 56) maximizes the window (`topMaximize`): the red border is
  gone, the glyph pixels at the three titlebar buttons are 14, 42, 13, and
  the screen differs 47.2% from the desktop (saved as
  `xyldara-control-snap-top.png`); a click on the maximize button at (1235,
  64) restores the centered frame `(138, 81, 1139, 666)` (diff 31.1% vs
  desktop, saved as `xyldara-control-snap-restored.png`). A drag on the
  bottom-right corner (2 px outside the frame) by (-80, -40) resizes both
  width and height to `(138, 81, 1059, 626)`; the vacated right strip
  (x 1061..1137, y 84..623) has 20812 changed pixels vs the restored
  window and 0 vs the desktop, and the vacated bottom strip (x 141..1056,
  y 628..664) has 6717 changed pixels and 0 vs the desktop (saved as
  `xyldara-control-corner-resized.png`). A drag on the top-left corner by
  (+40, +20) moves that corner only to `(178, 101, 1059, 626)`; the
  vacated top strip (x 181..1056, y 83..99) has 966 changed pixels and the
  vacated left strip (x 140..176, y 103..623) has 5318 changed pixels,
  with 0 pixels vs the desktop in both (saved as
  `xyldara-control-corner-resized-tl.png`). The Settings QML sets
  `minimumWidth: 820` and `minimumHeight: 460`, so the drags stay above
  the minimum size (early probes showed a drag that would go below it
  stops at the minimum). Alt+F4 closes the window and the desktop returns
  before the Files checks.
- Simulated Wi-Fi (`xyldara-wifi-sim`): `mac80211_hwsim radios=2` creates
  `wlan0` (managed by NetworkManager) and `wlan1`; `hostapd` runs a WPA2-PSK
  access point `Xyldara-Lab` (`xyldara-wifi-pass`) on `wlan1`; `dnsmasq` hands
  out `192.168.60.10-50/24`. A click on **Scan** rescans through `nmcli`
  (`--rescan yes`): the network is listed with signal 100% and security
  WPA2, and the green result message "Wi-Fi scan complete." appears in the
  fixed bar above the list (254 accent pixels, screen diff 12.6%, saved as
  `xyldara-control-wifi-scan.png`). Four mouse wheel notches scroll the pane
  (`xyldara-control-wifi-scrolled.png`); a click on the `Xyldara-Lab` row opens
  the join form and scrolls it into view (diff 12.6%, saved as
  `xyldara-control-wifi-join.png`). Typing `wrongpass` in the password field
  and clicking **Connect** fails: `nmcli` exits with an error, `wlan0` stays
  disconnected, the form stays open, and the red message bar shows the error
  (2077 red pixels, saved as `xyldara-control-wifi-join-failed.png`). Clearing
  the field (End + Backspace) and typing `xyldara-wifi-pass` joins the
  network: `wlan0` is connected as `Xyldara-Lab` with IPv4
  `192.168.60.18/24`, the Wi-Fi entry is `in_use`, and the green message
  reads `Joined Wi-Fi network "Xyldara-Lab".` (431 green pixels, diff 13.5%,
  saved as `xyldara-control-wifi-joined.png`). Alt+F4 then closes Settings and
  `xyldara-wifi-sim stop` unloads the simulated radios.
- Audio pane: a click on the **Audio** row in the Settings sidebar shows
  the volume card at the top of the pane (saved as
  `xyldara-control-audio-pane.png`): sink `Built-in Audio Analog Stereo`,
  `40%`, a green level meter, and **Volume down**, **Volume up**, and
  **Mute** (the read-only fact rows sit below the card). A click on
  **Volume down** takes `wpctl get-volume @DEFAULT_AUDIO_SINK@` from 0.40 to
  0.35; a click on **Volume up** returns it to 0.40 (meter green fill 2332 →
  2044 → 2332 pixels, screen diffs 0.48% and 0.67%, saved as
  `xyldara-control-audio-volume-down.png` and
  `xyldara-control-audio-volume-up.png`). A click on **Mute** sets the mute
  flag, turns the meter grey and the state text red "Muted", and swaps the
  button to a red **Unmute** (diff 0.50%, saved as
  `xyldara-control-audio-muted.png`); a second click clears the mute flag,
  restores the green fill, and leaves the volume at 0.40 (diff 0.50%, saved
  as `xyldara-control-audio-unmuted.png`). The test reads `wpctl` from the
  serial shell with `XDG_RUNTIME_DIR` set to the session's PipeWire socket
  directory. No sound was played or recorded; only the sink state from
  `wpctl` was checked.
- Output-device picker and hot-plug watch: the test creates a PipeWire null
  sink (`xyldara_lab_output`, description `Xyldara Lab Output`, node 58) with
  `pw-cli create-node` from the serial shell and waits 3.6 s without
  clicking anything; the **OUTPUT DEVICES** list (hot-plug watch, 1.5 s
  timer) then shows the built-in HDA sink with the green **Default** badge
  (120 green pixels) and the lab sink below it (0 green pixels). A click on
  the lab row makes it the default output through WirePlumber (`wpctl
  inspect @DEFAULT_AUDIO_SINK@` → `xyldara_lab_output`; `xyldara-control
  --audio-json` lists 2 outputs with `is_default` on the lab sink; pane at
  100%, "Default output changed."; badge moved, 0 / 120 green pixels, UI
  diff 3.83%). A click on the built-in row makes the HDA sink the default
  again (40%, badge back, 120 / 0 green pixels, UI diff 5.92%).
  `pw-cli destroy 58` removes the null sink; 3.5 s later the lab row
  disappears from the pane without a click (title band bright pixels 485 →
  0, UI diff 9.16%, saved as `xyldara-control-audio-output-gone.png`) and
  `--audio-json` lists only the built-in sink. The second output was a
  PipeWire null sink, not real sound hardware.
- Input volume and application mixer: the default source
  `alsa_input.pci-0000_00_03.0.analog-stereo` starts at `wpctl` volume 1.00;
  a click on the input **Volume down** gives 0.95 and **Volume up** returns
  it to 1.00 (input meter green pixels 5844 → 5556 → 5844, UI diffs 0.37%
  and 0.58%). A click on input **Mute** sets the source mute flag (meter
  grey, 0 green pixels, red "Muted" text, red **Unmute** button, diff
  1.13%) and a second click clears it (5844 green pixels, diff 0.83%). The
  test then starts `pw-cat -p` on a generated silent WAV file from the
  serial shell: the hot-plug watch lists the stream under **APPLICATIONS**
  as `pw-cat` with 100%, **Vol -**, **Vol +**, and **Mute** (701 bright
  pixels, UI diff 2.25%); **Vol -** takes the stream to 0.95, **Vol +**
  returns it to 1.00, **Mute** sets and **Unmute** clears the stream mute
  flag (`wpctl get-volume <node>`). After `pkill -x pw-cat` the stream list
  is empty again and the row is gone (UI diff 2.43%).
- Settings panes and Refresh: clicks on the **System**, **Hardware**, and
  **Display** rows in the Settings sidebar redraw the pane and move the red
  selection accent to the clicked row (screen diffs 13.5%, 18.0%, and 19.1%
  vs the previous pane; 54 accent pixels on the clicked row and 0 on the
  previous row; saved as `xyldara-control-system.png`,
  `xyldara-control-hardware.png`, `xyldara-control-display.png`).
- System computer name: a click on the **COMPUTER NAME** field, Ctrl+A, the
  typed name `xyldara-lab`, and a click on **Apply** change the hostname through
  `hostnamectl`: `/proc/sys/kernel/hostname` and `xyldara-control --system-json`
  both report `xyldara-lab`, the green message `Computer name changed.` shows
  (289 green pixels, UI diff 0.23%, saved as
  `xyldara-control-system-hostname.png`), and the CLI action restores
  `xyldara-live` (rc=0).
- Regional settings: a click on the Europe/Berlin chip in the System pane's
  REGIONAL card sets the time zone through `timedatectl` (`--system-json`
  `Europe/Berlin`, `date +%Z` CET/CEST, `/etc/localtime` →
  `../usr/share/zoneinfo/Europe/Berlin`, green `Time zone changed to
  Europe/Berlin.` with 414 green pixels, UI diff 0.72%, saved as
  `xyldara-control-system-timezone.png`); a click on the America/Chicago chip
  sets US Central time (`--system-json` `America/Chicago`, `date +%Z` CST
  in winter or CDT in summer, `/etc/localtime` →
  `../usr/share/zoneinfo/America/Chicago`, green `Time zone changed to
  America/Chicago.` with 445 green pixels, UI diff 0.82%, saved as
  `xyldara-control-system-cst.png`); a click on the Deutsch chip sets
  `LANG=de_DE.UTF-8` through `localectl` (`/etc/locale.conf`, `locale -a`
  lists `de_DE.utf8`, time zone still `America/Chicago`, green `Language set
  to Deutsch. It applies to new sessions.` with 579 green pixels, UI diff
  0.60%, saved as `xyldara-control-system-locale.png`). The CLI rejects
  `Mars/Olympus` and `xx_XX.UTF-8` (exit 1) and restores `UTC` / `C.UTF-8`
  (exit 0, `/etc/localtime` → `../usr/share/zoneinfo/UTC`, `date +%Z` UTC).
- Keyboard layout and network proxy: the KEYBOARD card's Deutsch chip click
  runs `localectl set-keymap de`: `/etc/vconsole.conf` has `KEYMAP=de`,
  `localectl status` reports `VC Keymap: de`, `/etc/xdg/labwc/environment`
  has `XKB_DEFAULT_LAYOUT=de`, `--system-json` reports `keyboard: de`, the
  card summary reads `de`, and the green message `Keyboard layout set to
  Deutsch. It applies to new sessions.` shows (647 green pixels, UI diff
  1.55%, saved as `xyldara-control-system-keyboard.png`). The CLI rejects
  `set-keymap xx` (exit 1, keyboard stays `de`) and restores `us` (exit 0,
  `KEYMAP=us`, `XKB_DEFAULT_LAYOUT=us`, JSON `keyboard: us`). The mouse
  wheel scrolls the System pane down to the NETWORK PROXY card; a click on
  the proxy field, Ctrl+A, the typed value `proxy.lab:8080`, and a click on
  **Apply** write `/etc/xyldara/proxy.conf` (`http_proxy=` / `https_proxy=` =
  `http://proxy.lab:8080`) and `/etc/profile.d/xyldara-proxy.sh`; a new login
  shell (`bash -lc`) prints `http_proxy` / `https_proxy` / `HTTPS_PROXY` =
  `http://proxy.lab:8080` and `no_proxy=localhost,127.0.0.1,::1`;
  `--system-json` reports `proxy: http://proxy.lab:8080`, the card summary
  and field show the URL, and the green message `Proxy set to
  http://proxy.lab:8080. It applies to new login shells.` shows (697 green
  pixels, UI diff 0.80%, saved as `xyldara-control-system-proxy.png`). The CLI
  rejects `ftp://proxy.lab:8080`, an empty value, and `not a url` (exit 1,
  saved proxy kept). A click on **Clear** removes both files, a new login
  shell has empty `http_proxy` and `no_proxy`, `--system-json` reports
  `proxy: ""`, the summary reads `Not set`, and the green message `Proxy
  cleared. New login shells go direct.` shows (448 green pixels, UI diff
  0.53%, saved as `xyldara-control-system-proxy-cleared.png`).
- Top-bar clock: clicks on the Display pane's **Seconds** and **24-hour
  clock** buttons write `/etc/xyldara/display.conf` and the shell clock
  follows within a second: Seconds on shows `HH:MM:SS` (clock bright pixels
  241 → 331, the right-aligned status pill moves left from x 981 to 955,
  pane diff 0.61%, saved as `xyldara-control-display-clock-seconds.png`), off
  returns to 223 pixels and pill x 981, 24-hour off shows `11:05 PM` (302
  pixels, pill x 959, saved as `xyldara-control-display-clock-12h.png`), and on
  again returns to 223 pixels and pill x 981.
- Display mode and scale: the Display pane's **SCREEN** card showed
  `Virtual-1 · 1280 × 800 · scale 100%` with 22 mode chips. A click on the
  1024 × 768 chip changed the labwc output to 1024x768 (screendump
  1024x768, green message 419 pixels, saved as
  `xyldara-control-display-mode-1024.png`); a click on the 1280 × 800 chip
  restored 1280x800 (green message 430 pixels, saved as
  `xyldara-control-display-mode-back.png`). A click on 75% set scale 0.75
  (desktop diff 38.9%, green message 140 pixels, saved as
  `xyldara-control-display-scale-75.png`), and a click on 100% at the scaled
  position restored scale 1.0 (0.20% diff vs the restored-mode screenshot,
  0.24% vs the pane screenshot, saved as
  `xyldara-control-display-scale-back.png`).
- Refresh and F5: from the Audio pane at 40%, `wpctl set-volume
  @DEFAULT_AUDIO_SINK@ 0.25` from the serial shell leaves the pane unchanged;
  a click on **Refresh** in the header shows 25% (meter green fill 2332 →
  1452 pixels, 114 pixels of the "Updated" time changed, screen diff 0.34%,
  saved as `xyldara-control-audio-refresh-before.png` and
  `xyldara-control-audio-refresh.png`). Setting the sink back to 0.40 and
  clicking **Refresh** again restores 40% (2332 green pixels, 25 timestamp
  pixels changed, saved as `xyldara-control-audio-refresh-restored.png`).
- F5 refresh: with the Audio pane still at 40%, `wpctl
  set-volume @DEFAULT_AUDIO_SINK@ 0.25` from the serial shell leaves the
  pane at 40% (`xyldara-control-audio-f5-before.png`). Pressing **F5** (QMP
  `send-key` `f5`, no mouse click) re-reads the sink: the pane shows 25%
  (meter green fill 2332 → 1452 pixels, 61 timestamp pixels changed, screen
  diff 0.11%, saved as `xyldara-control-audio-f5.png`), the red Audio selection
  accent stays on the Audio row (at least 30 accent pixels in both F5
  screenshots), and compared with the Refresh-button screenshot at the same
  25% volume 36 pixels inside the "Updated" time box differ and 0 pixels
  outside it differ (the comparison covers the Settings window frame
  `(139, 82, 1140, 667)`; an earlier run in which the desktop clock in the
  top bar ticked to the next minute showed 92 changed pixels in the top-bar
  clock and 0 inside the window outside the time box). Setting the sink back to 0.40 and pressing
  **F5** again restores 40% (2332 green pixels, 29 timestamp pixels changed,
  saved as `xyldara-control-audio-f5-restored.png`). The first run of this check
  failed: after the Wi-Fi join form typed in the password field and closed,
  the hidden field kept keyboard focus, so F5 was not delivered. The QML fix
  adds `handleKey()` on the content item (keys unhandled by a focused child
  reach it) and returns focus to `keyCatcher` when a pane switches or the
  join form closes.
- Hardware test kit: `getty@tty2.service` is active. Running
  `/usr/local/bin/xyldara-hw-report --tone /tmp/xyldara-hw-kit` from the serial shell
  with the desktop session up exits 0 and writes
  `/tmp/xyldara-hw-kit/xyldara-hw-report-20261231-013218/`: `report.md` (27,628
  characters, all 18 sections; saved in the artifacts as
  `hardware-kit-report.md`), `hardware.json`, and 23 files in `logs/`.
  `hardware.json` parses as `xyldara-hwd` JSON (schema 1, vendor `QEMU`, product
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
  `xyldara-power-panel-restart.png`) and a click on **Restart** runs
  `systemctl reboot`. Within 5.1 s the serial console shows "Reached target
  System Reboot", "Finished System Reboot", and `reboot: Restarting
  system`, and QEMU stays alive (the test runs QEMU without `-no-reboot`).
  The live ISO boots a second time (release marker and serial shell banner
  again, `XYLDARA_LOGIN_READY` in the new boot's journal) to the login
  screen (saved as `xyldara-login-restarted.png`); a mouse click on the password
  field plus `root`/`xyldara` signs in again (`XYLDARA_LOGIN_SUCCESS`),
  `xyldara-shell` starts, the greeter exits, and the desktop matches the first
  desktop (diff 0.0%, saved as `xyldara-desktop-restarted.png`).
- Power off: the final check clicks **Power** in the dock (Power panel open,
  saved as `xyldara-power-panel-poweroff.png`) and then
  **Power off** in the panel. QEMU exits with code 0 after 3.9 s. The serial
  log shows the systemd shutdown sequence (services stopped, `/tmp`
  unmounted, "Finished System Power Off", "Reached target System Power
  Off") and ends with `reboot: Power down`. systemd colors its console
  output, so the check removes terminal escape codes before it matches the
  markers. It requires exit code 0, the kernel line `reboot: Power down`,
  and at least one systemd power-off marker.
- Audio: `pipewire` and `wireplumber` running in the session. `xyldara-session`
  now waits for the `$XDG_RUNTIME_DIR/pipewire-0` socket before starting
  WirePlumber: one test run hit a startup race where WirePlumber exited
  while `pipewire` was running, and the wait fixed it. In a separate manual
  debug session, `wpctl status` listed the emulated HDA device as
  `Built-in Audio Analog Stereo`; the Audio pane card shows the same sink
  name and `wpctl get-volume @DEFAULT_AUDIO_SINK@` starts the test at 0.40.
- NetworkManager: `NetworkManager 1.58.1-3` active; `enp0s2` connected via
  DHCP with IPv4 `10.0.2.15/24`, MAC `52:54:00:12:34:56`, connection
  `Wired connection 1`. `xyldara-control --network-action disconnect enp0s2`
  returns 0 and the device loses IPv4; `connect enp0s2` returns 0 and DHCP
  comes back; `wifi-off`/`wifi-on` flip `wifi_radio` false → true.
- `xyldara-hwd --json`: 2 CPU cores, 1447 MiB memory, 1 GPU (virtio), interface
  `enp0s2` (virtio_net), storage `/dev/sr0` (rom), 1 audio card (HDA Intel),
  microcode `intel` + `amd`, `linux_firmware: true`.
- `xyldara-files --list /usr/share/xyldara`: `shell`, `settings`, `files`.
- Xyldara Runtime (XYR) 0.1 (checks 71 to 77): `xyldara-xyr version` reports
  0.1.0, `bwrap` 0.13.1 and `openssl` 4.1.1 are in the image, and
  `xyldara-xyr-sample.xyldara`, `xyldara-xyr-probe.xyldara`,
  `xyldara-xyr-probe-open.xyldara`, and the trusted key
  `/etc/xyldara/xyr/trusted/xyldara-live.pem` are installed. `verify`
  reports `XYR_VERIFY_OK ... signature=trusted:xyldara-live.pem` for the
  signed sample and probe; `info` lists the manifest; the unsigned
  `probe-open` exits 4 and is accepted only with `--allow-unsigned`; a
  tampered payload exits 3 (`checksum mismatch for app/bin/probe`); a
  tampered manifest exits 4 (signature not valid for any trusted key). `run`
  of the no-permission probe prints `XYR_RUN_READY ... sandbox=bwrap`:
  `/etc/shadow`, `/etc/hostname`, the host home, and `/usr` and `/app` writes
  are blocked, the network namespace has only `lo`, there is no Wayland
  socket, 5 processes are in the PID namespace, `$HOME` is a writable tmpfs,
  and no per-app data directory is created on the host. `run
  --allow-unsigned` of `probe-open` sees `lo,enp0s2` and keeps `/etc/shadow`
  blocked; its note persists in
  `/root/.local/share/xyldara/data/org.xyldara.xyr-probe-open` (mode 700).
  The signed Qt Quick sample runs in the XYR sandbox as a labwc window
  (`XYR_SAMPLE_READY ... platform=wayland`, window diff 14.8% vs the
  desktop), its process environment has `HOME=/home/app`,
  `WAYLAND_DISPLAY=/run/xyr/wayland-0`, `XDG_RUNTIME_DIR=/run/xyr`,
  `QT_QPA_PLATFORM=wayland`, `XYR_PERMISSIONS=graphics`, `XYR_SANDBOX=1`, and
  `XYR_SIGNED=trusted`, and Alt+F4 closes the app and `xyldara-xyr` and
  returns to the desktop (diff 0.0%). Non-root (check 75): `runuser -l
  xyldara` verifies the signed sample, runs the no-permission probe (uid 1000
  in the sandbox, `shadow=blocked`, `host_home=blocked`, `usr_write=blocked`,
  `app_write=blocked`, `ifaces=lo`, 5 processes, `wayland=none`, no data dir),
  and runs `probe-open` with `--allow-unsigned` (uid 1000, `lo,enp0s2`,
  `/home/xyldara/.local/share/xyldara/data/org.xyldara.xyr-probe-open` owned
  `xyldara:xyldara` mode 700, note persisted as `xyldara:xyldara`, `/etc/shadow`
  still blocked). xyldara desktop (check 76): the sample started as `xyldara`
  with `/run/user/1000`/`wayland-0` opens a xyldara-owned labwc window on the
  xyldara desktop (diff 14.8% vs that desktop, saved as
  `xyldara-xyr-sample-xyldara.png`), its sandbox environment has
  `HOME=/home/app`, `WAYLAND_DISPLAY=/run/xyr/wayland-0`, `QT_QUICK_BACKEND=software`,
  `XYR_PERMISSIONS=graphics`, and `XYR_SIGNED=trusted`, and Alt+F4 returns to
  the xyldara desktop (diff 0.0%). Authoring CLI (check 77): `keygen` made an
  Ed25519 key pair (private `root:root 600`, public `root:root 644`, refused
  to overwrite the existing key, exit 2); `pack --sign` built
  `org.xyldara.xyr-authortest` 1.2.3 (`storage`, entries `app/`, `app/bin/`,
  `app/bin/hello`, `files.sha256`, `manifest.sig`, `xyldara.json`,
  `signature=signed:author.pem`); after copying the public key to
  `/etc/xyldara/xyr/trusted/`, `verify` reported
  `trusted:author.pub.pem` and `run` started it in the sandbox (note
  persisted in the `root:root` 700 data dir, `/etc/shadow` blocked); an
  unsigned package was rejected (exit 4) and ran with `--allow-unsigned`;
  `pack` rejected an unknown permission (exit 2), a missing entry, a missing
  `app/` directory, a symlink in `app/`, and an invalid id (exit 3); removing
  the trusted key made `verify` fail (exit 4); as `xyldara`, `keygen` (key
  600) and `pack` built an unsigned package (644) that verified with
  `--allow-unsigned` and ran in the sandbox.
- Xyldara Store 0.1 (two checks, CLI and window): the build log shows
  `XYR_STORE_INDEX entries=3 signature=signed:live-key.pem
  file=/usr/share/xyldara/store/repo/index.json`; the image ships the signed
  live repository (`XYLDARA OS Live Repository`: `XYR Sample`, `XYR Sandbox
  Probe`, signed `XYR Open Probe`), the trusted index key
  `/etc/xyldara/store/trusted/xyldara-live.pem`, `sources.conf`, and
  `/usr/share/applications/xyldara-store.desktop` (the desktop-entry and
  legacy-alias checks include `xyldara-store` and `yee-store`). CLI: `refresh`
  listed the live repo (3 packages, `trusted:xyldara-live.pem`) and a
  temporary repo `/tmp/xyldara-store-test/repo` (1 package,
  `trusted:store-test.pem`; `repos=2 packages=4`); `list` and `list --json`
  showed the four packages sorted by id (`org.xyldara.store.hello`,
  `org.xyldara.xyr-probe`, `org.xyldara.xyr-probe-open`,
  `org.xyldara.xyr-sample`), and `info` and `info --json` described the hello
  package (size, SHA-256, `permissions=storage`, status, signature, repo);
  missing info returned `package not found in the catalog` (exit 5) and an
  unknown command printed usage (exit 2). A non-root `install` was refused
  (`installing packages needs the root account`, exit 5) while non-root
  `refresh` and `list` worked. Root installed `org.xyldara.store.hello` 0.1.0
  (`XYR_STORE_INSTALLED ... file=/var/lib/xyldara/store/apps/org.xyldara.store.hello.xyldara`,
  file `root:root 644`, `installed.json` recorded it, `list` showed
  `status=installed installed_version=0.1.0`), and `xyldara-store run` started
  it in the XYR sandbox (`XYR_RUN_READY ... signature=trusted:store-test.pem
  sandbox=bwrap`, `STORE_APP version=0.1.0 id=org.xyldara.store.hello
  signed=trusted`, exit 0). Packing a 0.2.0 package and rebuilding the index
  (both 0.1.0 and 0.2.0 files present; the higher version is indexed) made
  `list` show `version=0.2.0 ... status=update installed_version=0.1.0`;
  `update` printed `XYR_STORE_UPDATED ... from=0.1.0 to=0.2.0` and
  `XYR_STORE_UPDATE updated=1 uptodate=0`; a second `update` and
  `update org.xyldara.store.hello` printed `XYR_STORE_UPTODATE ... version=0.2.0`
  and `updated=0 uptodate=1`; `run` printed `STORE_APP version=0.2.0 ...`
  (exit 0). A trailing space appended to `index.json` made `refresh` fail
  with `repository index signature is not valid for any trusted key` (exit
  4); removing `index.json.sig` failed with `repository index is unsigned`
  (exit 4); rewriting the 0.2.0 package with one byte changed at the same
  size made `install` fail with `package checksum does not match the
  repository index` (exit 3); `build-index` rejected an unsigned package
  (`package is not signed or not trusted`, exit 4, with and without
  `--sign`); a package signed by a second key verified during `build-index`
  only while that key was in `/etc/xyldara/xyr/trusted/`, and after removing
  the key `install` failed with `package signature is not trusted` (exit 4,
  no file installed); non-root `remove` and `update` were refused (exit 5);
  `remove` printed `XYR_STORE_REMOVED`, deleted the file, and `list` showed
  `status=available installed_version=none`; a second `remove` and `run` of
  the removed package failed with `package is not installed` (exit 5);
  cleanup removed the temporary repo, trusted keys, and state, and `refresh`
  reported `repos=1 packages=3` with the three live packages available and
  `signature=trusted:xyldara-live.pem`. Window: the 1000×560 window opened on
  the root desktop with frame `(139, 82, 1140, 667)` (diff 28.4% vs the
  desktop, saved as `xyldara-store.png`); a mouse click on row 0 **Install**
  at screen (1044, 264) installed `org.xyldara.xyr-probe` (row button red
  pixels 3706 → 0, badge `Installed 0.1.0`, grey Remove button, green
  `Installed org.xyldara.xyr-probe 0.1.0.` with 440 green pixels, screenshot
  diff 0.9%, saved as `xyldara-store-installed.png`); `xyldara-store list`
  showed `status=installed installed_version=0.1.0`, the file existed at
  `/var/lib/xyldara/store/apps/org.xyldara.xyr-probe.xyldara`, and
  `xyldara-store run org.xyldara.xyr-probe` printed `XYR_RUN_READY ...
  sandbox=bwrap` and `XYR_PROBE_DONE` (exit 0). A click on **Refresh** at
  screen (1068, 137) reloaded the catalog (green `Catalog refreshed from
  signed repositories.`, 541 green pixels, diff 0.9% vs the installed shot,
  saved as `xyldara-store-refreshed.png`); a second click on row 0 (now
  **Remove**) removed the probe (button red pixels 3707, green 404, file
  absent, `status=available installed_version=none`, diff 1.1%, saved as
  `xyldara-store-removed.png`); Alt+F4 closed the window and returned to the
  desktop (diff 0.0%).
- Xyldara Browser 0.1 (two checks, CLI `check` and window): the build log
  builds `xyldara-browser`; the image ships `qt6-webengine` (Qt WebEngine
  6.140.1, Chromium 140.0.7339.264), `/usr/lib/qt6/QtWebEngineProcess`,
  `/etc/xyldara/browser/blocklist.conf` (16 domains),
  `/usr/share/applications/xyldara-browser.desktop`, the QML under
  `/usr/share/xyldara/browser/`, and the `yee-browser` alias (the
  firmware/tools check includes `xyldara-browser`, `browser_engine=yes`, and
  `webengine_lib=yes`). CLI: `version` and `info`/`info --json` (private
  profile, `xyldara://start`, 16 blocked domains, WebEngine/Chromium
  versions); `check xyldara://start` and `check xyldara://privacy` loaded the
  built-in pages; a `data:` page with JavaScript and requests to
  `tracker.xyldara.test` and `sub.tracker.xyldara.test` (temporary blocklist
  `/tmp/xyldara-browser-test.conf`) printed `blocked=2`, `text=JS_OK`, and
  two `XYLDARA_BROWSER_BLOCKED` markers (`count=1`, `count=2`), while a
  `data:` page with an unlisted host printed `blocked=0` with no blocked
  marker; `ftp://`, `javascript:`, `check` without a URL, and an unknown
  option exited 2. Window: started on the root desktop with a `data:` page
  that has a green background and a blocked tracker request (frame
  `(139, 82, 1140, 667)`, green page pixels 381387, diff 47.5% vs desktop,
  log `XYLDARA_BROWSER_READY ... profile=private ... blockedDomains=1`,
  `XYLDARA_BROWSER_BLOCKED host=tracker.xyldara.test ... count=1`, and
  `XYLDARA_BROWSER_LOAD ok=1 ... title=Tracker Test blocked=1`, saved as
  `xyldara-browser-tracker.png`); Home (screen 409,190) opened
  `xyldara://start` (crimson bar 4907 red pixels, green badge 6664, address
  text 261 bright pixels, diff 20.2%, saved as `xyldara-browser.png`);
  Privacy (1068,137) opened `xyldara://privacy` (blue bar 4907, diff 4.5%,
  saved as `xyldara-browser-privacy.png`); Back (192,190) and Forward
  (262,190) loaded start and privacy again (saved as
  `xyldara-browser-back.png` and `xyldara-browser-forward.png`); a click in
  the address field (740,190) selected the address, the typed
  `xyldara://about` plus Enter opened the about page (amber bar brightness
  4907, diff 4.1%, saved as `xyldara-browser-about.png`); Clear (964,137)
  printed `XYLDARA_BROWSER_CLEAR ok=1` and the status line stayed green (693
  pixels, saved as `xyldara-browser-cleared.png`); Home reloaded the start
  page and Alt+F4 closed the window and returned to the desktop (diff 0.0%,
  saved as `xyldara-browser-desktop-back.png`). The window tests use the
  temporary blocklist `/tmp/xyldara-browser-test.conf` (one domain), so the
  privacy and about screenshots show that path and `(1 domains)`; the
  shipped blocklist has 16 domains.
- Xyldara Defender 0.1 (two checks, CLI and window): the build log builds
  `xyldara-defender` and prints `[defender] signatures: 3 rules (1 pattern,
  2 sha256); integrity baseline: 29 files`; the image ships the binary, the
  `yee-defender` alias, `xyldara-defender.desktop`, QML under
  `/usr/share/xyldara/defender/`, `/etc/xyldara/defender/signatures.json`
  (+ `.sig`), `/etc/xyldara/defender/trusted/xyldara-defender-live.pem`,
  `/usr/share/xyldara/defender/integrity.sha256` (+ `.sig`), and the
  firmware/tools check includes `xyldara-defender` and `defender_db=yes`.
  CLI (root serial shell): `version`, `info`, `info --json`, `signatures`
  (3 rules) verified; clean scan of one file (rc 0) as root and as `xyldara`;
  scan of a test folder with `hash.txt` and `marker.txt` found `XYD-TEST-HASH`
  (sha256) and `XYD-TEST-MARKER` (pattern) — `files=2 threats=2 clean=0`,
  rc 4, same two threats in JSON; `runuser -l xyldara -c 'xyldara-defender
  scan --quarantine ...'` refused (rc 3, files kept); `scan --quarantine` as
  root moved both files (rc 4) into mode 600 `.bin` files in the mode 700
  quarantine folder; `quarantine list` showed both entries; restore returned
  `marker.txt` (rc 0, second restore rc 3, entry not found); delete removed
  `hash.txt` (list entries=0); `integrity` gave `ok=1 checked=29
  mismatches=0 missing=0` (rc 0), a line appended to `/usr/lib/os-release`
  gave `XYLDARA_DEFENDER_MISMATCH path=/usr/lib/os-release ...` and `ok=0
  checked=29 mismatches=1` (rc 4), and the restored file passed again; a
  byte appended to `signatures.json` gave `signature database is not trusted`
  (rc 3) and the restored file scanned clean (rc 0); `log` showed scan,
  quarantine, restore, delete, and integrity events; unknown command and
  missing scan path exited 2, missing quarantine id exited 3. Window
  (1000×560, frame `(139, 82, 1140, 667)`, scan folder
  `/home/xyldara/defender-demo` with `clean/note.txt`, `hash.txt`, and
  `marker.txt`): `XYLDARA_DEFENDER_READY version=0.1.0 signatureRules=3
  integrityFiles=29 scanPath=/home/xyldara/defender-demo`; Scan (screen
  1068,190) printed `XYLDARA_DEFENDER_SCAN files=3 threats=2 clean=0` and
  listed two detections with red Quarantine buttons (3133 red pixels each,
  diff 6.9% vs the initial window, saved as `xyldara-defender-scan.png`);
  Quarantine on row 0 (676,294) printed `XYLDARA_DEFENDER_QUARANTINE
  id=q1798744686-9d3e original=/home/xyldara/defender-demo/hash.txt
  rule=XYD-TEST-HASH`, moved `hash.txt` to the Quarantine panel, and showed
  green `Quarantined hash.txt.` (green 473, row 1 button red 0, diff 5.8%,
  saved as `xyldara-defender-quarantined.png`); Restore on quarantine row 0
  (1054,294) printed `XYLDARA_DEFENDER_RESTORE ok=1 id=...`, put `hash.txt`
  back in the scan folder, emptied the Quarantine panel, and showed green
  `Restored hash.txt.` (green 393, diff 2.2%, saved as
  `xyldara-defender-restored.png`); Integrity check (936,190) printed
  `XYLDARA_DEFENDER_INTEGRITY ok=1 checked=29 mismatches=0 missing=0` and
  showed green `Integrity check passed: 29 files verified.` (green 869, 1537
  changed footer pixels, saved as `xyldara-defender-integrity.png`); Alt+F4
  closed the window and returned to the desktop (diff 0.0%, saved as
  `xyldara-defender-desktop-back.png`). The initial window is saved as
  `xyldara-defender.png`.
- Xyldara AI OS integration 0.1 (two checks, CLI and window): the build log
  builds `xyldara-ai`; the image ships the binary, the `yee-ai` alias,
  `xyldara-ai.desktop`, QML under `/usr/share/xyldara/ai/`, the Xyldara AI
  0.2.0 Python backend (`xyai`, `xyldara_ai/`, `os_integration.py`), and
  `python` (`/usr/bin/python3`).
  Xyldara AI OS integration CLI: Xyldara AI 0.2.0 backend installed (Python 3
  standard library); status reports XYLDARA OS 0.7.0, kernel, 2 CPUs,
  memory/disk, root console session, xyldara-hwd report present, local-only
  offline provider, 5 read-only tools; offline answers: math '17 * 23 = 391'
  (calculate), system facts (get_os_status), UTC time (get_current_time), text
  count (count_text), capability guard and no-model fallback; xyldara user
  math '6 * 7 = 42' and system info; usage errors exit 2
  Xyldara AI window (frame (139, 82, 1140, 667), Qt Quick): ready (offline, 5
  tools, XYLDARA OS 0.7.0 facts, green status 1150); System info (screen
  583,502) answered with OS and hardware facts (green 894, diff 12.3%); 17 *
  23 (889,502) answered '17 * 23 = 391' (green 689, diff 10.1%); typed 'tell
  me a joke about cats' + Ask (1068,546) gave the honest no-local-model answer
  (green 641, diff 8.9%); Alt+F4 closed the window and returned to the desktop
  (diff 0.0%)
- Xyldara Performance 0.2 (three checks, CLI, window, and benchmark
  history): the build log builds `xyldara-perf`; the image ships the
  binary, the `yee-perf` alias, `xyldara-perf.desktop`, and QML under
  `/usr/share/xyldara/perf/`; the Defender integrity baseline still covers
  29 files (including the performance binary and `main.qml`).
  Xyldara Performance CLI: boot kernel 2.9 s + userspace 11.7 s = 14.6 s
  (graphical target 11.7 s, slowest dev-sr0.device 5.122 s); 2 CPUs, 1447 MiB
  RAM, load1 0.2; 8 benchmarks within thresholds in 202.7 ms: CPU integer
  351.8 Mops/s, CPU float 2150.0 Mflop/s, memory copy 10630.3 MiB/s, tmpfs
  write 1966.1 MiB/s, tmpfs read 3278.9 MiB/s, ISO image read 9245.2 MiB/s,
  process spawn 3.1 ms, app start 20.9 ms; non-root xyldara report ok; /tmp
  clean; usage errors exit 2
  Xyldara Performance window (frame (139, 82, 1140, 667), Qt Quick): ready
  (boot total and system facts, 8 benchmark rows pending, green status 982,
  diff 25.6% vs desktop); Run benchmarks (screen 602,531) filled all 8 rows
  with OK badges (badge pixels changed 6710, value pixels changed 2955,
  history rows pixels changed 365, green status 1356, diff 2.1% vs initial);
  Alt+F4 closed the window and returned to the desktop (diff 0.0%)
  Xyldara Performance 0.2 benchmark history: the window run saved entry 1
  (source window, 8/8 passed); bench --json saved entry 2 (source cli, 8/8
  passed, rc 0); history --json returned total 2 newest first (cli, window)
  with 8 benchmark values per entry; --limit 1 returned the newest entry; text
  history listed 2 entries; bench --no-save did not save (total stayed 2);
  non-root bench passed 8/8 and did not save (saved=false, total 2); info
  --json reports history total 2, last source cli, tool history=true; history
  --clear removed the file (total 0); usage errors exit 2
- Xyldara Security 0.2 (three checks, CLI, window, and scheduled audit +
  history): the build log builds `xyldara-security`; the build verify
  list includes the binary, `xyldara-security.desktop`, the QML files,
  the sysctl baseline, `xyldara-security-audit.service`, and
  `xyldara-security-audit.timer`, and the build checks the enabled timer
  symlink in `timers.target.wants`; the Defender integrity baseline still
  covers 29 files (including the security binary and `main.qml`).
  Xyldara Security CLI: 14 checks passed in 14 ms on 2 login accounts (UID 0:
  root), 15 SUID/SGID binaries, 3 trusted keys: yescrypt, shadow mode 600,
  root, 0 files, mode 700, xyldara, kernel value 2/value 1/value 1, listeners
  2 non-loopback (5355), no sshd binary; non-root report: 12 passed, 2 shadow
  checks failed (rc 4); usage errors exit 2
  Xyldara Security window (frame (139, 82, 1140, 667), Qt Quick): ready
  (system facts, 14 check rows pending, green status 861, diff 26.4% vs
  desktop); Run audit (screen 602,553) passed all 14 checks with PASS badges
  (badge pixels changed 13394, detail pixels changed 2820, history rows pixels
  changed 336, green status 603, diff 2.5% vs initial); Alt+F4 closed the
  window and returned to the desktop (diff 0.0%)
  Xyldara Security 0.2 scheduled audit and history: xyldara-security-
  audit.timer enabled and active (daily, next Sat 2027-01-02 00:00:00 UTC);
  starting xyldara-security-audit.service exited 0 and logged REPORT ok=1
  passed=14 failed=0 and HISTORY_SAVED saved=1 entries=2 source=scheduled;
  history after the window run and the timer: total 2 (newest scheduled, then
  window); CLI audit saved entry 3 (source cli); history --limit 1 returned
  the newest entry; text history listed 3 entries newest first; non-root
  audit: 12 passed, 2 failed, rc 4, no history saved; audit --no-save: rc 0,
  not saved; history --clear removed the file (total 0); info --json reports
  schedule daily/active and history path; usage errors exit 2
- Xyldara Recovery 0.1 (two checks, CLI and recovery boot): the build
  log builds `xyldara-recovery`; the ISO ships the binary, the
  `yee-recovery` alias, the second systemd-boot entry
  `02-xyldara-recovery.conf` (`xyldara.recovery=1`), and the
  `.bash_profile` recovery console hook; the Defender integrity baseline
  now covers 29 files (including the recovery binary).
  Xyldara Recovery CLI: 10 checks passed in 29.5 ms in normal mode (overlay on
  squashfs, 1069 MiB available, 13 binaries, 4 files, 3 public keys, 3 rules,
  29 files, 29 files verified, kptr_restrict=1, 3 units enabled); boot entry
  02-xyldara-recovery.conf present on the ISO; export wrote 2 files; non-root
  xyldara diagnose 10/10; usage errors exit 2 and a non-root export to /root
  fails with exit 3
  second boot with systemd-boot one-shot 02-xyldara-recovery.conf: boot
  marker=True, serial shell=True, kernel cmdline xyldara.recovery=1=True,
  bootctl Current Entry 02-xyldara-recovery.conf=True; xyldara-recovery info
  mode=recovery=True; diagnose 10/10 (boot_mode='recovery', rc 0)=True; no
  desktop processes and 1 recovery console process=True; journal
  XYLDARA_RECOVERY_CONSOLE_READY=True; tty1 recovery console screendump
  (bright pixels 10907, diff 100.0% vs desktop)=True; choice '2' + Enter
  changed 34353 pixels=True; serial poweroff exit 0 in 2.2 s=True
- Xyldara Installer 0.1 (three checks, CLI, window, and installed boot): the
  build log builds `xyldara-installer`; the ISO ships the binary, the
  `yee-installer` alias, the desktop entry `xyldara-installer.desktop`, and
  the QML files under `/usr/share/xyldara/installer/`; the build also checks
  the `getty@tty1.service` symlink in the live rootfs (the installed system
  has a real machine-id, so systemd first-boot presets do not run). The
  Defender integrity baseline still covers 29 files. The installer validates
  the account (user name and password rules) before any step and creates the
  user in step 9 `user`.
  Xyldara Installer CLI: info (live rootfs ready, root, UEFI, boot medium
  /dev/sr0, kernel 7.3.11-arch1-2); disks: /dev/vda 8.0 GiB eligible ready,
  sr0/loop excluded, target /dev/vda; plan: GPT, /dev/vda1 512 MiB vfat
  XYLDARA_ESP, /dev/vda2 7.5 GiB ext4 xyldara-root, systemd-boot, hostname
  xyldara; refusals: plan /dev/sr0 and /dev/vda1 exit 3, plan with
  --confirm-erase/--user, --confirm-erase mismatch, missing value, missing
  disk, missing --user or --password, reserved user root/daemon, invalid
  user name, short/preview/colon password, unknown command exit 2, help
  exit 0, non-root install with valid credentials exit 3, /dev/vda still
  has no partitions
  Xyldara Installer window (frame (139, 82, 1140, 667), Qt Quick): ready
  (target /dev/vda 8.0 GiB READY, 13 steps pending, green status 1877, diff
  26.5% vs desktop); Install XYLDARA OS -> confirmation dialog with user
  name and password fields (red Erase and install button pixels 7251, diff
  38.2%, no START marker); Cancel returned to the plan (diff 0.5%, no START
  marker); typed user 'alice' and password (field pixels changed 2340);
  Erase and install ran 13/13 steps in 87.4 s (footer green 2144, step
  pixels changed 5035, footer pixels changed 4359); install.json root UUID
  fafd2f17-32e0-4622-912a-d6752459cbc0, ESP UUID 000C-72D1, user 'alice',
  preview_credentials=False; on-disk check: /dev/vda2 ext4 hostname
  xyldara, user alice with password hash and six groups, home 1000/700,
  root locked, preview account and home gone, wheel sudoers, fstab UUID
  root+ESP, archiso hook config removed, new machine-id, initramfs +
  systemd-boot + kernel on the ESP, manifest present; Alt+F4 closed the
  window and returned to the desktop (diff 0.0%). The report JSON is
  `docs/test-evidence/installer-0.7.0.json` (13/13 steps, duration_ms
  87413.2, step `user` 1.3 s).
  installed disk boot (no ISO, fresh OVMF variables, systemd-boot from the
  ESP): boot marker=True, banner=True, serial shell=True, cmdline root=UUID
  (no archisobasedir, no recovery) + /dev/vda2 ext4 + /efi vfat + hostname
  xyldara + new machine-id + no /run/archiso=True (cmdline
  'initrd=\\xyldara\\initramfs-linux.img
  root=UUID=fafd2f17-32e0-4622-912a-d6752459cbc0 rw console=tty0
  console=ttyS0,115200 quiet loglevel=3'); install.json=True; account alice
  password set, uid 1000, groups alice/audio/input/render/seat/video/wheel,
  home 1000 700, root locked, preview account xyldara + /home/xyldara
  removed, wheel sudoers, sudo with the new password works and preview
  password xyldarauser rejected=True; login ready=2, login procs=4,
  services getty/hwd/NetworkManager/resolved/seatd/security timer active,
  failed units=0=True; login screen image label='installed', picker
  accounts='alice' (installed, not live; preview accounts gone)=True; tty1
  login screen bright pixels 11760, diff 55.1% vs live desktop=True; serial
  poweroff exit 0 in 2.2 s=True
- Desktop: `xyldara-desktop.png` lit=30.60%, accent=0.30%, bright=2.27%; F10
  Start launcher lit 30.60% → 46.17%; Enter opens Settings (diff 31.7% vs
  desktop); Down, Down switches to the Network pane (diff 17.8% vs System);
  Alt+F4 restores the desktop (diff 0.0%); Super+E opens Files (diff 14.0%).
- ISO: `xyldaraos-0.7.0-dev-x86_64.iso`, 1,358,579,712 bytes (1.27 GiB),
  SHA-256 `f818a6b8a60f6b1606a052f89505b239deacfb5d983eb65e931ebfd7d7dd9c80`.
- Viewed screenshots: `docs/screenshots/xyldara-login-0.7.0.png`,
  `xyldara-login-unfocused-0.7.0.png` (grey field ring), `xyldara-login-focused-0.7.0.png`
  (red focus ring), `xyldara-login-error-0.7.0.png`, `xyldara-login-xyldara-0.7.0.png`
  (session picker with the `xyldara` chip selected and avatar X),
  `xyldara-login-xyldara-error-0.7.0.png` (root's password rejected for xyldara),
  `xyldara-desktop-xyldara-0.7.0.png` (desktop rendered by the `xyldara` session, top
  bar clock in 24-hour format), `xyldara-control-xyldara-system-0.7.0.png` (System
  pane opened as `xyldara`), `xyldara-control-xyldara-keyboard-0.7.0.png` (KEYBOARD
  summary `de`, Deutsch chip highlighted, green `Keyboard layout set to
  Deutsch. It applies to new sessions of this user.`),
  `xyldara-control-xyldara-proxy-0.7.0.png` (NETWORK PROXY `http://proxy.lab:8080`,
  green `Proxy set to http://proxy.lab:8080. It applies to new sessions of
  this user.`), `xyldara-control-xyldara-clock-0.7.0.png` (Display pane TOP BAR
  CLOCK with 24-hour clock: Off, top bar at `1:17 AM`, green `Display
  settings changed.`), `xyldara-desktop-xyldara-after-settings-0.7.0.png` (xyldara
  desktop after Alt+F4, top bar clock `1:17 AM`),
  `xyldara-login-returned-0.7.0.png` (login screen back after the first xyldara
  session ended), `xyldara-login-xyldara-second-0.7.0.png` (login screen with the
  `xyldara` chip selected again for the second xyldara sign-in),
  `xyldara-desktop-xyldara-peruser-0.7.0.png` (second xyldara session desktop, top bar
  clock `1:18 AM`), `xyldara-desktop-0.7.0.png`,
  `xyldara-start-panel-0.7.0.png`, `xyldara-start-panel-mouse-0.7.0.png`,
  `xyldara-control-0.7.0.png`, `xyldara-control-network-0.7.0.png` (NetworkManager
  status, `enp0s2` card with full MAC, Disconnect, Wi-Fi radio and Scan
  controls), `xyldara-control-network-disconnected-0.7.0.png` (Connect button
  and result message), `xyldara-control-network-wifi-off-0.7.0.png` (Turn Wi-Fi
  on), `xyldara-files-0.7.0.png`,
  `xyldara-files-lab-0.7.0.png` (`/root/lab` with `notes.txt` selected and the
  text preview), `xyldara-files-rename-dialog-0.7.0.png` (Rename dialog with
  `renamed.txt` typed), `xyldara-files-renamed-0.7.0.png` (renamed list, green
  `Renamed notes.txt to renamed.txt`), `xyldara-files-copy-dialog-0.7.0.png`
  (Copy dialog with `/root/lab/docs`), `xyldara-files-copied-file-0.7.0.png`
  (green `Copied renamed.txt to /root/lab/docs`),
  `xyldara-files-copied-folder-0.7.0.png` (green `Copied docs to /root`),
  `xyldara-files-move-dialog-0.7.0.png` (Move dialog with `/root/lab/docs`),
  `xyldara-files-moved-0.7.0.png` (3 items, green `Moved draft.txt to
  /root/lab/docs`), `xyldara-files-delete-dialog-0.7.0.png` (confirmation for
  `temp.txt`), `xyldara-files-deleted-0.7.0.png` (2 items, green `Deleted
  temp.txt`), `xyldara-files-rubber-band-0.7.0.png` (rubber band over
  `renamed.txt` and `trashme.txt` while dragging from the empty list area),
  `xyldara-files-rubber-trash-0.7.0.png` (green `Moved 2 items to Trash`, only
  `docs` left), `xyldara-files-drag-replace-dialog-0.7.0.png` (Replace prompt
  opened by the drop on `docs`), `xyldara-files-drag-replaced-0.7.0.png` (green
  `Replaced renamed.txt in /root/lab/docs`),
  `xyldara-files-drag-replace-undo-0.7.0.png` (green `Undid replace of
  renamed.txt.`, 3 items), `xyldara-files-delete-undo-dialog-0.7.0.png`
  (`Delete "trashme.txt"? You can restore it with Undo.`),
  `xyldara-files-delete-undo-done-0.7.0.png` (green `Deleted trashme.txt`,
  2 items), `xyldara-files-undo-delete-0.7.0.png` (green `Undid delete of
  trashme.txt.`, 3 items with `trashme.txt` selected and its preview),
  `xyldara-files-new-folder-dialog-0.7.0.png` (New folder dialog with `Folder
  name in "/root/lab"`, empty name field, Cancel and red Create),
  `xyldara-files-new-folder-0.7.0.png` (4 items with `projects` selected, folder
  preview, green `Created folder projects`),
  `xyldara-files-new-folder-undo-0.7.0.png` (green `Undid new folder of
  projects.`, 3 items), `xyldara-files-search-0.7.0.png` (header search box with
  `inner`, SEARCH RESULTS, one row `inner.txt` with `/root/lab/docs`, green
  `Found 1 item matching "inner" in /root/lab`),
  `xyldara-files-search-preview-0.7.0.png` (`inner.txt` selected with the `inside
  docs` preview), `xyldara-files-search-revealed-0.7.0.png` (`/root/lab/docs`
  opened with `inner.txt` selected and the search box cleared),
  `xyldara-lockscreen-0.7.0.png`,
  `xyldara-lockscreen-error-0.7.0.png`, `xyldara-lockscreen-power-0.7.0.png`,
  `xyldara-lockscreen-unfocused-0.7.0.png`,
  `xyldara-power-panel-poweroff-0.7.0.png` (Power panel with the red Power off
  button, captured just before the click), `xyldara-power-panel-restart-0.7.0.png`,
  `xyldara-control-maximized-0.7.0.png` (titlebar buttons at the top right of
  the filled area), `xyldara-control-minimized-0.7.0.png` (desktop, window
  hidden), `xyldara-control-moved-0.7.0.png`, `xyldara-control-resized-0.7.0.png`,
  `xyldara-control-titlebar-close-0.7.0.png` (desktop after the Close click),
  `xyldara-control-snap-base-0.7.0.png` (Settings reopened with Super+Return at
  its centered frame), `xyldara-control-snap-right-0.7.0.png` (snapped to the
  right half of the usable area), `xyldara-control-snap-unsnapped-0.7.0.png`
  (centered again after the unsnap drag), `xyldara-control-snap-left-0.7.0.png`
  (snapped to the left half), `xyldara-control-snap-corner-0.7.0.png`
  (snapped to the top-left quarter), `xyldara-control-snap-top-0.7.0.png`
  (maximized by the top-edge drag), `xyldara-control-snap-restored-0.7.0.png`
  (restored with the maximize button, pointer on it),
  `xyldara-control-corner-resized-0.7.0.png` (after the bottom-right corner
  drag), and `xyldara-control-corner-resized-tl-0.7.0.png` (after the
  top-left corner drag),
  `xyldara-login-restarted-0.7.0.png` (login screen after Restart),
  `xyldara-desktop-restarted-0.7.0.png` (desktop after the second sign-in),
  `xyldara-control-wifi-list-0.7.0.png` (Network pane with only the managed
  `enp0s2` and `wlan0` cards and the simulated `Xyldara-Lab` network listed),
  `xyldara-control-wifi-scan-0.7.0.png` (green "Wi-Fi scan complete." bar),
  `xyldara-control-wifi-scrolled-0.7.0.png` (pane scrolled with the mouse
  wheel), `xyldara-control-wifi-join-0.7.0.png` (join form with password
  field, red Connect and Cancel), `xyldara-control-wifi-join-failed-0.7.0.png`
  (red error bar for the wrong password), and
  `xyldara-control-wifi-joined-0.7.0.png` (green joined message, `wlan0`
  connected with IPv4 `192.168.60.18/24`), `xyldara-control-audio-pane-0.7.0.png`
  (Audio pane with the volume card: 40%, green meter, Volume down, Volume up,
  Mute, and the OUTPUT DEVICES list with the one built-in sink and its green
  Default badge), `xyldara-control-audio-volume-down-0.7.0.png` (35%, shorter meter,
  "Volume lowered by 5%."), `xyldara-control-audio-volume-up-0.7.0.png` (40%
  again), `xyldara-control-audio-muted-0.7.0.png` (red "Muted", grey meter, red
  **Unmute** button), `xyldara-control-audio-unmuted-0.7.0.png` (40%, green
  meter, **Mute** button again), `xyldara-control-system-0.7.0.png` (System
  pane opened with the sidebar click: red selection bar, **COMPUTER NAME**,
  **REGIONAL**, and **KEYBOARD** cards (`UTC · C.UTF-8`, five TIME ZONE chips
  with America/Chicago, LANGUAGE chips, `us` with English (US) and Deutsch
  chips), OS, kernel 7.3.11, hostname `xyldara-live`, x86_64, QEMU machine),
  `xyldara-control-hardware-0.7.0.png`
  (Hardware pane: Intel Xeon E-2386G with 2 logical cores, 1.41 GiB memory,
  virtio GPU, `/dev/sr0`, firmware and microcode), and
  `xyldara-control-display-0.7.0.png` (Display pane: the **SCREEN** card with
  `Virtual-1 · 1280 × 800 · scale 100%`, 22 resolution chips with
  1280 × 800 highlighted, the 100% and 75% scale buttons, and the **TOP BAR
  CLOCK** card with 24-hour clock: On and Seconds: Off; the fact rows scroll
  below them), `xyldara-control-audio-refresh-0.7.0.png` (Audio
  pane after the Refresh click: 25% and a shorter green meter),
  `xyldara-control-audio-f5-before-0.7.0.png` (Audio pane at 40% while `wpctl`
  is already at 0.25, before the F5 key), `xyldara-control-audio-f5-0.7.0.png`
  (Audio pane after F5: 25%, shorter green meter, new "Updated" time,
  pointer still over Refresh), and `xyldara-control-audio-f5-restored-0.7.0.png`
  (40% and the full green meter after the second F5),
  `xyldara-control-audio-outputs-0.7.0.png` (OUTPUT DEVICES list with two
  outputs: Built-in Audio Analog Stereo with the green Default badge and
  Xyldara Lab Output below it), `xyldara-control-audio-output-picked-0.7.0.png`
  (after the click on Xyldara Lab Output: 100%, "Default output changed.",
  Default badge on the lab row), and
  `xyldara-control-audio-output-back-0.7.0.png` (after the click on the built-in
  row: 40% and the Default badge back on Built-in Audio Analog Stereo),
  `xyldara-start-panel-search-0.7.0.png` (Start launcher with `fil` typed and
  the single Xyldara Files row), `xyldara-files-from-search-0.7.0.png` (Xyldara
  Files opened from the search result), `xyldara-files-trash-0.7.0.png` (green
  `Moved trashme.txt to Trash` and the red Trash/Undo toolbar buttons),
  `xyldara-files-undo-trash-0.7.0.png` (file back on disk after Undo),
  `xyldara-files-replace-dialog-0.7.0.png` (`Replace existing item? A file named
  renamed.txt already exists in that folder. Replace it?` with Cancel and a
  red Replace button), `xyldara-files-replaced-0.7.0.png` (after Replace: green
  status), `xyldara-files-undo-replace-0.7.0.png` (after Ctrl+Z: the old copy is
  back), `xyldara-files-dragged-0.7.0.png` (green `Moved undo.txt to
  /root/lab/docs` and the docs row highlighted as the drop target),
  `xyldara-control-audio-input-0.7.0.png` (INPUT VOLUME card: 100%, green
  meter, Volume down, Volume up, Mute), `xyldara-control-audio-input-muted-0.7.0.png`
  (red "Muted", grey meter, red **Unmute** button),
  `xyldara-control-audio-app-0.7.0.png` (`pw-cat` listed under APPLICATIONS
  with 100%, Vol -, Vol +, and Mute), `xyldara-control-audio-output-gone-0.7.0.png`
  (after `pw-cli destroy`: only the Built-in Audio row remains),
  `xyldara-control-system-hostname-0.7.0.png` (field `xyldara-lab`, green
  `Computer name changed.`, Hostname row `xyldara-lab`),
  `xyldara-control-system-timezone-0.7.0.png` (REGIONAL summary
  `Europe/Berlin · C.UTF-8`, Europe/Berlin chip highlighted in red, green
  `Time zone changed to Europe/Berlin.`, top-bar clock at Berlin time),
  `xyldara-control-system-cst-0.7.0.png` (summary `America/Chicago · C.UTF-8`,
  America/Chicago chip highlighted in red, green `Time zone changed to
  America/Chicago.`, top-bar clock at Central time),
  `xyldara-control-system-locale-0.7.0.png` (summary `America/Chicago ·
  de_DE.UTF-8`, Deutsch chip highlighted in red, green `Language set to
  Deutsch. It applies to new sessions.`),
  `xyldara-control-system-keyboard-0.7.0.png` (KEYBOARD card summary `de`,
  Deutsch chip highlighted in red, green `Keyboard layout set to Deutsch. It
  applies to new sessions.`, REGIONAL summary back at `UTC · C.UTF-8`),
  `xyldara-control-system-proxy-before-0.7.0.png` (System pane scrolled down to
  the NETWORK PROXY card: `Not set`, empty field, **Apply** and **Clear**,
  with the KEYBOARD card still showing `de` and its green message from the
  previous click), `xyldara-control-system-proxy-0.7.0.png` (summary
  `http://proxy.lab:8080`, the URL in the field, green `Proxy set to
  http://proxy.lab:8080. It applies to new login shells.`), and
  `xyldara-control-system-proxy-cleared-0.7.0.png` (`Not set`, empty field,
  green `Proxy cleared. New login shells go direct.`),
  `xyldara-control-display-clock-seconds-0.7.0.png` (top bar `23:05:39`,
  Seconds: On, green `Display settings changed.` in the TOP BAR CLOCK
  card),
  `xyldara-control-display-clock-12h-0.7.0.png` (top bar `11:05 PM`, 24-hour
  clock: Off, Seconds: Off),
  `xyldara-control-display-mode-1024-0.7.0.png` (1024x768 screen after the
  **1024 × 768** chip click: `Virtual-1 · 1024 × 768 · scale 100%`, the
  1024 × 768 chip highlighted, green `Display mode changed to 1024 × 768.`,
  and the Settings window cut at the right screen edge),
  `xyldara-control-display-mode-back-0.7.0.png` (1280 × 800 again:
  `Virtual-1 · 1280 × 800 · scale 100%`, 1280 × 800 highlighted, green
  `Display mode changed to 1280 × 800.`),
  `xyldara-control-display-scale-75-0.7.0.png` (75% scale: the desktop and the
  window at 0.75 size, `Virtual-1 · 1280 × 800 · scale 75%`, the 75% button
  highlighted, green `Display scale changed to 75%.`), and
  `xyldara-control-display-scale-back-0.7.0.png` (100% again: green `Display
  scale changed to 100%.`).
- Xyldara Runtime (XYR) screenshots: `docs/screenshots/xyldara-xyr-sample-0.7.0.png`
  (the signed XYR Sample window on the root desktop in the bubblewrap sandbox)
  and `docs/screenshots/xyldara-xyr-sample-xyldara-0.7.0.png` (the same window
  started as the non-root `xyldara` account on the xyldara desktop; both show
  `org.xyldara.xyr-sample`, `XYR Sample`, `graphics`, `trusted · platform
  wayland`).
- Xyldara Store screenshots: `docs/screenshots/xyldara-store-0.7.0.png`
  (window with the three live packages available: `XYR Sandbox Probe`,
  `XYR Open Probe`, `XYR Sample`; summary `1 signed repository · 3 packages`),
  `docs/screenshots/xyldara-store-installed-0.7.0.png` (first row with
  `Installed 0.1.0` badge, grey `Remove` button, green `Installed
  org.xyldara.xyr-probe 0.1.0.`), `docs/screenshots/xyldara-store-refreshed-0.7.0.png`
  (green `Catalog refreshed from signed repositories.`), and
  `docs/screenshots/xyldara-store-removed-0.7.0.png` (first row back to
  `Available` and the crimson `Install` button, green `Removed
  org.xyldara.xyr-probe.`).
- Xyldara Browser screenshots: `docs/screenshots/xyldara-browser-0.7.0.png`
  (private start page: crimson bar, "Xyldara Start", green "Private session
  ready" badge, Privacy dashboard and About cards, `Blocked: 1`, address
  `xyldara://start`, green `Loaded "Xyldara Start" - private session`),
  `docs/screenshots/xyldara-browser-tracker-0.7.0.png` (green tracker test
  page with the blocked image icon and `Blocked: 1`),
  `docs/screenshots/xyldara-browser-privacy-0.7.0.png` (privacy dashboard:
  blue bar, `1 requests blocked this session`, temporary blocklist path,
  `Loaded "Privacy Dashboard"`), `docs/screenshots/xyldara-browser-about-0.7.0.png`
  (about page: amber bar, `Qt WebEngine 6.140.1 (Chromium 140.0.7339.264)`,
  `Private (off-the-record)`, `xyldara://start`, `Blocked this session 1`),
  `docs/screenshots/xyldara-browser-back-0.7.0.png`,
  `docs/screenshots/xyldara-browser-forward-0.7.0.png`,
  `docs/screenshots/xyldara-browser-cleared-0.7.0.png` (green
  `Browsing data cleared. The profile stays private.`), and
  `docs/screenshots/xyldara-browser-desktop-back-0.7.0.png` (desktop after
  Alt+F4).
- Xyldara Defender screenshots: `docs/screenshots/xyldara-defender-0.7.0.png`
  (initial window: 0 detections, empty quarantine, green `Ready. Signatures
  verified: 3 rules.`), `docs/screenshots/xyldara-defender-scan-0.7.0.png`
  (2 detections: `XYLDARA Defender test file (hash) · XYD-TEST-HASH` and
  `XYLDARA Defender test marker · XYD-TEST-MARKER`, crimson Quarantine
  buttons, red `Scan complete: 3 files checked, 2 detections found.`),
  `docs/screenshots/xyldara-defender-quarantined-0.7.0.png` (1 detection,
  quarantine row `hash.txt` with Restore, green `Quarantined hash.txt.`),
  `docs/screenshots/xyldara-defender-restored-0.7.0.png` (empty quarantine,
  green `Restored hash.txt.`), `docs/screenshots/xyldara-defender-integrity-0.7.0.png`
  (green `Integrity check passed: 29 files verified.`), and
  `docs/screenshots/xyldara-defender-desktop-back-0.7.0.png` (desktop after
  Alt+F4).
- Xyldara Performance screenshots: `docs/screenshots/xyldara-perf-0.7.0.png`
  (initial 0.2 window: BOOT, SYSTEM, and HISTORY rows (`0 recorded`, LAST
  RUN `—`), benchmark rows with `—` and grey badges, green `Ready. Boot
  total 14.6 s. Press Run benchmarks.`),
  `docs/screenshots/xyldara-perf-run-0.7.0.png` (after **Run benchmarks**:
  values and green OK badges in all eight rows, HISTORY `1 recorded`, LAST
  RUN `All passed · 8/8`, green `All 8 benchmarks are within the test
  thresholds. Boot total 14.6 s.`), and
  `docs/screenshots/xyldara-perf-desktop-back-0.7.0.png` (desktop after
  Alt+F4).
- Xyldara Security screenshots: `docs/screenshots/xyldara-security-0.7.0.png`
  (initial 0.2 window: SYSTEM facts, SCHEDULE · HISTORY rows `daily ·
  active`, `0 recorded`, LAST AUDIT `—`, 14 check rows with `—` and grey
  badges, green `Ready. 14 security checks. Press Run audit.`),
  `docs/screenshots/xyldara-security-run-0.7.0.png` (after **Run audit**:
  details and green PASS badges in all 14 rows, HISTORY `1 recorded`,
  LAST AUDIT `All passed · 14/14`, green `All 14 security checks
  passed.`), and
  `docs/screenshots/xyldara-security-desktop-back-0.7.0.png` (desktop after
  Alt+F4).
- Xyldara Recovery screenshots:
  `docs/screenshots/xyldara-recovery-console-0.7.0.png` (tty1 text
  recovery console menu after the recovery boot entry) and
  `docs/screenshots/xyldara-recovery-diagnostics-0.7.0.png` (after choice
  `2`: all 10 checks pass, `boot_mode="recovery"`, 29 files verified).
- Xyldara Installer screenshots: `docs/screenshots/xyldara-installer-0.7.0.png`
  (window on the root desktop: `/dev/vda` `disk · 8.0 GiB` row with the green
  `READY` badge and `selected target`, install plan, 13 pending steps, green
  `Ready. Target /dev/vda selected. Press Install XYLDARA OS to set your
  account and install.`),
  `docs/screenshots/xyldara-installer-confirm-0.7.0.png` (confirmation
  overlay `Erase /dev/vda and install XYLDARA OS?` with the USER NAME,
  PASSWORD, and CONFIRM PASSWORD fields plus Cancel and Erase and install),
  `docs/screenshots/xyldara-installer-account-0.7.0.png` (the same overlay
  with `alice` typed in the user name field and masked password dots in both
  password fields), `docs/screenshots/xyldara-installer-done-0.7.0.png`
  (13 steps `OK`, Install again, green `XYLDARA OS is installed on /dev/vda.
  Sign in as alice. Remove the live medium and boot from the disk.`), and
  `docs/screenshots/xyldara-installed-login-0.7.0.png` (tty1 login screen of
  the installed system booted from the target disk, with only the `alice`
  account in the picker and the hint `Installed system · sign in with your
  account`).
- QEMU hardware matrix (`tests/test-hw-matrix.py`): **8/8 profiles passed in
  686.50 s** with QEMU 8.2.2, KVM, and OVMF 2024.02: q35 baseline (1536 MiB,
  2 vCPU), 1024 MiB (945 MiB visible), 2048 MiB (1951 MiB), 1 vCPU (1 core),
  i440FX `pc` (IDE CD-ROM, `ens3`), virtio-scsi CD-ROM, std VGA + Intel e1000
  (`bochs-drm`, `e1000`), and TCG `qemu64` (boot 174.5 s, login screen
  246.4 s). Each profile passed 21 checks: boot marker, serial shell, kernel
  cmdline, `xyldara-hwd --json` (DMI product, CPU cores, memory size, GPU
  driver, `/dev/sr0`, NIC driver, `HDA-Intel`, intel+amd microcode,
  linux-firmware), `xyldara-hwd.service` active, 0 failed units, DHCP
  connected, `XYLDARA_LOGIN_READY`, lockscreen and labwc processes, login
  screen 1280x800 at 55.9% lit, and clean power-off (rc 0, `reboot: Power
  down`). Evidence: `docs/test-evidence/hardware-qemu-matrix-0.7.0.json`.
- QEMU hardware matrix screenshots:
  `docs/screenshots/xyldara-hw-matrix-q35-stdvga-e1000-0.7.0.png` (std VGA /
  `bochs-drm` login screen), `docs/screenshots/xyldara-hw-matrix-pc-i440fx-0.7.0.png`
  (i440FX login screen) and `docs/screenshots/xyldara-hw-matrix-q35-1024-0.7.0.png`
  (1024 MiB low-memory login screen).
- Xyldara AI screenshots: `docs/screenshots/xyldara-ai-0.7.0.png`
  (initial window: read-only OS facts, welcome bubble, quick prompts, green
  `Ready. Offline OS assistant. No local model installed.`),
  `docs/screenshots/xyldara-ai-system-0.7.0.png` (System info reply with OS,
  kernel, CPU, memory, storage, session, and hardware report lines),
  `docs/screenshots/xyldara-ai-calc-0.7.0.png` (`17 * 23 = 391` reply),
  `docs/screenshots/xyldara-ai-offline-0.7.0.png` (typed `tell me a joke
  about cats` with the honest no-local-model reply), and
  `docs/screenshots/xyldara-ai-desktop-back-0.7.0.png` (desktop after
  Alt+F4).
- Evidence: `docs/test-evidence/linux-iso-boot-0.7.0.json`,
  `docs/test-evidence/linux-iso-boot-0.7.0-serial.log`, and the screenshots
  above. Earlier 0.6.0 and 0.5.0 evidence remains in `docs/test-evidence/`
  and `docs/screenshots/`.

## Notes and limits

- The host must allow `ptrace` for proot (normal on Linux desktops).
- The build needs about 9 GB of free disk space for the Arch + Qt 6/WebEngine
  build environment, package cache, live rootfs, work directory, and ISO.
- The image contains the `linux-firmware` default set **without**
  `linux-firmware-amd` (1.5 GiB of non-GPU AMD firmware) because the build
  disk was too small. Replace the vendor list in `packages.x86_64` with
  `linux-firmware` on a larger disk to include it. `mkinitcpio` warns about
  missing `aic94xx` and `xhci_pci_renesas` firmware; that is non-fatal.
- Not tested: physical hardware (including Lenovo B50), TCG (non-KVM) boot,
  BIOS/legacy boot (UEFI only), window wheel scrolling in labwc, snapping to
  the top-right, bottom-left, and bottom-right corners, and resizing from the
  top-right and bottom-left corners; in Xyldara Files: moving, renaming, or deleting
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
  the top-bar clock, desktop keyboard layout, and network proxy for `xyldara`
  only (the live image has the `root` and `xyldara` accounts; root keeps the
  system-wide `/etc` files); the per-user proxy and keyboard layout apply on
  the next sign-in of that user, not the live session (the second xyldara
  sign-in checks the proxy environment, the merged labwc environment file,
  and the 12-hour clock; labwc's live layout change is not checked); the
  tty2 text console was checked only through
  `getty@tty2.service` being active (pressing `Ctrl+Alt+F2` and typing the
  login is not exercised in QEMU); display mode and scale were exercised
  only on the QEMU virtio-gpu output (1024 × 768 and 75% scale; the other
  20 modes and scales above 100% were not tested); system-wide Settings
  actions and the hardware kit as `xyldara` (NetworkManager/polkit, hostname,
  time zone, language, and console keymap need root; Settings as `xyldara` was
  tested for the clock, keyboard layout, proxy, audio, and display controls
  only), the lock screen as `xyldara` (Super+L was exercised as `root` only;
  `unix_chkpwd` is setuid root in the image, but locking and unlocking a xyldara
  session were not run), a user management UI, password change, persistent
  accounts (`/home/xyldara`, the passwords, and the accounts live in RAM only),
  more than one unprivileged account, and switching between two different
  non-root accounts;
  `xyldara-login`'s console fallback after repeated fast failures; hardware GPU
  acceleration; and a second build for byte-for-byte reproducibility. The Wi-Fi scan and join
  checks use the simulated access point from `xyldara-wifi-sim` (`mac80211_hwsim`
  + `hostapd` + `dnsmasq`); real Wi-Fi adapters, real access points, and
  `wpa_supplicant` against real hardware were not tested. The join form was
  only used with the simulated WPA2 network (wrong and right password); open
  and hidden networks were not tested.
- The test's QEMU NIC asks for the `efi-virtio.rom` option ROM. On a normal
  host it comes with QEMU; in this sandbox it had to be copied from the
  toolchain's `usr/lib/ipxe/qemu/` into `QEMU_DATADIR`.
- Xyldara Store 0.1 limits: repositories are local directories only (no
  HTTP transport or download UI), installs and the installed state are
  RAM-only on the live ISO, there is no Start launcher row or dock button
  yet, no dependency resolution or rollback, no key rotation or revocation
  list, and the window's package list does not scroll (three live packages).
  The QEMU run covers the CLI (text/JSON catalog, non-root refusal, install,
  update, remove, sandboxed run, tampered/unsigned index, tampered package,
  unsigned package in `build-index`, untrusted package signer, cleanup) and
  the window (open, row 0 Install, Refresh, row 0 Remove, Alt+F4); the
  window's Update button and non-root clicks are not exercised in QEMU.
- Xyldara Browser 0.1 limits: one window and one page at a time (no tabs,
  bookmarks, history, downloads manager, find-in-page, or password manager);
  the profile is always off-the-record (Clear removes cookies and the HTTP
  cache only); the blocklist is a static domain list (no filter lists, URL
  path rules, element hiding, per-site exceptions, or fingerprinting
  protection); no custom user agent, proxy UI, extensions, or DRM; the
  Chromium sandbox is disabled in the root session (normal accounts keep the
  default setting, not tested); no Start launcher row or dock button (shell,
  desktop entry, or Super+B). The QEMU run covers the headless `check`
  command and the root desktop window navigation (Home, Privacy, Back,
  Forward, address bar, Clear, Alt+F4); real network browsing, HTTPS
  certificate errors, media playback, downloads, and non-root browser
  sessions are not tested.
- Xyldara Defender 0.1 limits: the live signature database is a 3-rule test
  set (not a malware feed) with no update service; pattern rules are plain
  ASCII substring matches in files up to 4 MiB; files larger than 4 MiB are
  checked only by SHA-256 rules; the integrity baseline covers 29 files, not
  the whole system; the quarantine, log, and state folder are RAM-only on
  the live ISO; quarantine changes need root (a normal user can scan and
  read info, signatures, integrity, and log, tested for scan); there is no
  firewall UI, real-time protection, scheduled or boot-time scan, delete
  button in the window, or Start launcher row. QEMU covers the CLI check
  (as root and the non-root scan/refusal paths) and the root desktop window
  (Scan, Quarantine, Restore, Integrity check, Alt+F4); the untrusted
  baseline signature path, missing baseline files, and a non-root window
  session are not tested.
- Xyldara AI OS integration 0.1 limits: no language model is bundled, so
  free-form questions get the honest no-model reply (offline answers cover
  OS facts, time, arithmetic, text counts, capability limits, capabilities,
  identity, and greetings only); the `route=model` path is tested with a
  stub provider in the unit tests, not with a real model in the ISO; OS
  access is read-only (no user files, commands, settings changes, or app
  integration) and the hardware summary is a small subset of
  `/run/xyldara/hardware.json`; the integration always runs `local-only`;
  the window blocks while the backend runs, keeps messages in memory only,
  and has no Start launcher row or keybind. QEMU covers the root desktop
  window and the CLI as root and as `xyldara` (answers only); a non-root
  window session is not tested.
- Xyldara Performance 0.2 limits: the thresholds are low QEMU sanity
  limits, not performance targets; the benchmark history is in RAM on the
  live image (last 200 runs, no tamper protection, no trend, comparison,
  or export output); `bench` and the window save history, `report` does
  not, and a non-root run cannot save; the boot breakdown relies on
  `systemd-analyze` and reports only kernel and userspace in the live ISO;
  `iso_read` reads at most 32 MiB of one file and the tmpfs benchmarks
  use RAM only; there is no real-storage or real-hardware benchmark; the
  window shows only the history total and last result. QEMU covers the
  CLI as root and as `xyldara`, the root desktop window (Run benchmarks,
  Alt+F4), and the history command; a non-root window session is not
  tested.
- Xyldara Security 0.2 limits: the audit checks 14 fixed items only (no
  vulnerability, malware, firewall, network port, password-strength, or
  compliance scan) and reports findings without fixing them; a non-root
  run cannot read `/etc/shadow`, so two account checks fail (exit 4), and
  cannot write the history file; the file scans cover `/etc`,
  `/usr/local/bin`, and `/usr/share/xyldara` (plus the SUID/SGID binaries
  under `/usr/bin`, `/usr/sbin`, `/usr/local/bin` and the trusted keys)
  only; `listening_sockets` allows systemd-resolved DNS/LLMNR ports 53
  and 5355 and reads TCP listeners only; the daily timer has no catch-up
  run (`Persistent=false`) and is tested by starting the oneshot service
  by hand (the timer unit state and next trigger are checked); the
  history keeps 200 runs, is in RAM on the live image, and has no tamper
  protection; the window has one action and shows only the history
  total, last result, and timer state. QEMU covers the CLI as root and
  as `xyldara`, the root desktop window (Run audit, Alt+F4), and the
  scheduled audit + history; a non-root window session is not tested.
- Xyldara Recovery 0.1 limits: the recovery environment is read-only
  diagnostics and a text console only (no installer, disk or partition
  tool, backup, restore, or repair action); the 10 checks are fixed; the
  recovery boot entry is selected in QEMU with the systemd-boot one-shot
  mechanism; manual boot-menu selection on real hardware and a non-root
  console are not tested; there is no graphical window and no Start
  launcher row.
- Hardware compatibility limits: the QEMU hardware profile matrix
  (`tests/test-hw-matrix.py`) covers boot, login screen, and clean power-off
  for 8 emulated QEMU hardware profiles only; real hardware (Lenovo B50 and
  other physical machines) is not tested; legacy BIOS boot, physical GPUs,
  Wi-Fi, and sound hardware are not tested; the full desktop interaction test
  runs only on the baseline q35/1536 MiB/2 vCPU profile; the TCG profile has
  no KVM acceleration (boot 174.5 s, login screen 246.4 s).
- Xyldara Installer 0.1 limits: the installer erases the selected whole disk
  and writes only the live image's contents (no partition UI, encryption,
  dual boot, swap, or custom hostname; it creates one real user account with
  a chosen name and password, removes the preview account `xyldara`, and
  locks root with `sudo` through `wheel`); UEFI only (systemd-boot on a
  GPT ESP); ext4 root and 512 MiB FAT32 ESP only; the window lists up to 3
  disks and blocks while the install runs; the installer binary and QML are
  not in the Defender 29-file baseline; no Start launcher row. QEMU covers
  the CLI (read-only info/disks/plan and credential refusals), the window
  (Install, account dialog, Cancel, typed user and password, Erase and
  install, 13/13 steps, Alt+F4), and one boot of the installed disk (created
  user with sudo, locked root, preview account gone, login picker only the
  new user, services, power-off); the full desktop interaction test runs on
  the live ISO only; real disks and firmware are not tested. The installed
  system does not run systemd first-boot presets; only the units enabled in
  the live rootfs and `getty@tty1` start. On the installed disk the security
  audit reads `/etc/xyldara/install.json` and passes all 14 checks with the
  locked root, user `alice` in `wheel`, and `/home/alice` mode 700.
- The live image signs in through PAM as `root`
  (`xyldara`) or `xyldara` (`xyldarauser`) from the login screen's session picker;
  the login screen shows both passwords as a developer preview hint. Xyldara
  Settings has network controls, audio controls for the
  default output, the default input, and each playback stream, the hot-plug
  device watch, a computer name field (`hostnamectl`), time zone and
  language chips (`timedatectl`/`localectl`), and top-bar clock format
  buttons; the Hardware pane and the other Display facts stay read-only. Xyldara Files can copy, move, rename, delete, trash, restore
  (Undo), replace after the Replace prompt, multi-select with Ctrl+click or a
  rubber band, drag files onto folder rows (a name conflict opens the Replace
  prompt), create folders with New folder (Undo removes an empty new folder),
  search below the open folder by name, and undo a Delete until Files closes;
  changes last for the live session. The clock defaults are
  24-hour time without seconds.
