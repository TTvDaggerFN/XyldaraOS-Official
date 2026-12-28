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
  and layer-shell build headers and libraries).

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
   /boot/vmlinuz-linux` with the archiso hook, and `fc-cache -f`.
3. Compiles the YeeYee components with CMake into `yee-shell`, `yee-hwd`,
   `yee-settings`, and `yee-files`, and installs them as
   `/usr/local/bin/yee-*` with the QML files under
   `/usr/share/yeeyee/{shell,settings,files}/`.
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
  firmware and microcode, `iwd`, `dbus`, `labwc`, `layer-shell-qt`, Wayland,
  Mesa, fonts, PipeWire/WirePlumber (`pipewire`, `pipewire-pulse`,
  `pipewire-alsa`, `wireplumber`), and Qt 6 runtime/QML modules. `cage` was
  removed in 0.7.0.
- `pacman.conf`: package repositories used while installing the live rootfs.
- `efiboot/`: systemd-boot loader configuration and 0.7.0 boot entry.
- `airootfs/`: overlay with `/etc/os-release`, hostname `yee-live`, motd,
  issue, autologin drop-ins, `yee-release.service`, `yee-hwd.service` and its
  `multi-user.target.wants` symlink, `yee-welcome`, `yee-session`,
  `/root/.bash_profile` (starts the desktop on tty1), `yee-release`, networkd
  profiles, enabled-service symlinks for `iwd`, `systemd-networkd`, and
  `systemd-resolved`, `/etc/xdg/labwc/{rc.xml,autostart}`, and the YeeYee
  labwc theme in `/usr/share/themes/YeeYee/openbox-3/`.

## 3. Test the ISO in QEMU

```sh
source ~/toolchain/env.sh   # provides qemu-system-x86_64 and OVMF_DIR here
python3 tests/test-iso-boot.py --iso build/iso-out/yeeyeeos-0.7.0-dev-x86_64.iso
```

The test boots the ISO with OVMF (UEFI, KVM when available, `-m 1536`,
`-smp 2`, virtio-gpu, virtio-net, virtio keyboard/tablet, and an emulated
Intel HDA audio device with `-audiodev none`) and checks 15 items:

1. boot under UEFI/OVMF to systemd with the YeeYeeOS 0.7.0 release marker;
2. serial autologin root shell and `yee-welcome` banner;
3. `/etc/os-release` identifies YeeYeeOS Linux 0.7.0 (Arch base);
4. Linux kernel + x86_64 userland;
5. hostname `yee-live`, live kernel command line, and the YeeYee tools
   (`yee-welcome`, `yee-release`, `yee-session`, `yee-shell`, `yee-hwd`,
   `yee-settings`, `yee-files`);
6. firmware vendors (402 MiB, at least 7 of 9 sets), Intel/AMD microcode,
   `iwd`/`systemd-networkd`/`yee-hwd` enabled, labwc, yee tools, PipeWire tools,
   and `libLayerShellQtInterface` in `ldconfig`;
7. `yee-hwd.service` is active, `/run/yeeyee/hardware.json` exists, and
   `yee-hwd --json` reports CPU cores, memory, a GPU, a network interface with
   a driver, a disk/rom, an audio card, both microcodes, and `linux_firmware`;
8. `yee-files --list /usr/share/yeeyee` lists `shell`, `settings`, and `files`;
9. `labwc` and `yee-shell` are running with `WAYLAND_DISPLAY`,
   `XDG_SESSION_TYPE=wayland`, `QT_QPA_PLATFORM=wayland`,
   `QT_QUICK_BACKEND=software`, and the `YEEYEEOS_SHELL_READY version=0.7.0`
   journal marker;
10. `pipewire` and `wireplumber` processes are running;
11. a 1280x800 QMP screendump of the rendered desktop (lit/accent/bright pixel
    thresholds), saved as `yee-desktop.png`;
12. F10 opens the Start launcher (lit pixels 26.49% → 43.92%), saved as
    `yee-start-panel.png`;
13. Enter in the launcher starts `yee-settings`; the window renders over
    labwc with the Wayland env and a screen diff of 28.0% vs the desktop,
    saved as `yee-settings.png`;
14. Alt+F4 closes the Settings window and the desktop returns (screen diff
    0.0%), saved as `yee-settings-closed.ppm`;
15. Super+E starts `yee-files` and its window renders (screen diff 10.2% vs
    the desktop, the window is mostly dark), saved as `yee-files.png`.

Artifacts go to `build/iso-test-artifacts/` (serial log, JSON results, PPM/PNG
screenshots).

### Recorded result (2026-12-28, 0.7.0)

- `tests/test-iso-boot.py`: **15/15 checks passed in 46.94 s** with KVM and
  OVMF, Linux 7.3.11-arch1-2 x86_64, hostname `yee-live`, ISO label/UUID
  `2026-01-01-00-00-00-00`, desktop 1280x800, `compositor=labwc`,
  `shell=yee-shell`, `platform=wayland`, Qt Quick software backend.
- `yee-hwd --json`: 2 CPU cores, 1447 MiB memory, 1 GPU (virtio), interface
  `enp0s2` (virtio_net, 10.0.2.15/24), storage `/dev/sr0` (rom), 1 audio card
  (HDA Intel), microcode `intel` + `amd`, `linux_firmware: true`.
- `yee-files --list /usr/share/yeeyee`: `shell`, `settings`, `files`.
- Audio: `pipewire` and `wireplumber` running in the session. In a separate
  manual debug session on the same ISO, `wpctl status` listed the emulated
  HDA device as `Built-in Audio Analog Stereo`.
- ISO: `yeeyeeos-0.7.0-dev-x86_64.iso`, 1,127,047,168 bytes (1.05 GiB),
  SHA-256 `c9e5235f987acb745e76ef0e60105f4ebb2b4390c598575767f167ea710c392a`.
- Viewed screenshots: `docs/screenshots/yee-desktop-0.7.0.png` (top bar,
  greeting, dock), `yee-start-panel-0.7.0.png` (Start launcher with Settings
  and Files rows), `yee-settings-0.7.0.png` (Settings System pane with live
  data and labwc titlebar), `yee-files-0.7.0.png` (Files with Places, empty
  Home, and Preview panes).
- Evidence: `docs/test-evidence/linux-iso-boot-0.7.0.json`,
  `docs/test-evidence/linux-iso-boot-0.7.0-serial.log`, and the four
  screenshots above.
- Earlier 0.6.0 and 0.5.0 evidence remains in `docs/test-evidence/` and
  `docs/screenshots/`.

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
  BIOS/legacy boot (UEFI only), mouse clicks on the dock or launcher and the
  mouse window-management bindings, the Power panel restart/power-off buttons
  (they call `systemctl` and were not pressed during the automated test),
  Settings/Files panes other than the default visible pane, `iwctl` Wi-Fi
  joining, hardware GPU acceleration, and a second build for byte-for-byte
  reproducibility.
- The test's QEMU NIC asks for the `efi-virtio.rom` option ROM. On a normal
  host it comes with QEMU; in this sandbox it had to be copied from the
  toolchain's `usr/lib/ipxe/qemu/` into `QEMU_DATADIR`.
- There is no installer, login manager, or NetworkManager yet. YeeYee Settings
  shows live facts only; YeeYee Files is read-only.
