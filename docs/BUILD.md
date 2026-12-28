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
- `gcc`, `cmake`, `make`, `pkgconf` (compiling `yee-shell`),
- `qt6-base`, `qt6-declarative`, `qt6-wayland` (Qt 6 / QML build headers and
  libraries).

Network access is required the first time. Everything stays inside `build/`.
The script also installs missing Qt 6 build tools into an older 0.5.0
environment.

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
3. Compiles `linux/shell/` with CMake into `yee-shell` and installs it as
   `/usr/local/bin/yee-shell` with its QML files under
   `/usr/share/yeeyee/shell/`.
4. Normalizes all rootfs directory modes to `0755` (some extracted/created
   directories default to `0700`, which blocks non-root services such as
   `dbus-broker` and `systemd-networkd` from executing binaries or loading
   libraries), then packs `airootfs.sfs` (squashfs, zstd), builds the FAT EFI
   system partition with systemd-boot and the kernel/initramfs, and writes the
   UEFI El Torito ISO with xorriso. Intermediate work directories are removed
   unless `YEE_KEEP_WORK=1` is set.

The sandbox has no real root, mount namespaces, or `chroot`, so the script
cannot call `mkarchiso` directly (it needs mounts/chroots). Instead it drives
the same Arch components (`pacman`, `mkinitcpio`, `mksquashfs`, `mkfs.fat`,
`mtools`, `xorriso`) in proot and reproduces the archiso layout: install dir
`yee`, ISO UUID and `archisosearchuuid` derived from `SOURCE_DATE_EPOCH`,
attached FAT EFI system partition, `EFI/boot.cat`, and an `airootfs.sfs`
root filesystem.

Output: `build/iso-out/yeeyeeos-0.6.0-dev-x86_64.iso` with a `.sha256` file.
`SOURCE_DATE_EPOCH` (default `1767225600`) fixes timestamps and the ISO UUID
used by the archiso initramfs hook.

The live profile is in `linux/archiso/profile/`:

- `profiledef.sh`: ISO naming, label, squashfs options, file permissions.
- `packages.x86_64`: live packages — Arch base, Linux kernel, archiso hooks,
  firmware and microcode, `iwd`, `dbus`, `cage`, Wayland, Mesa, fonts, and Qt 6
  runtime/QML modules.
- `pacman.conf`: package repositories used while installing the live rootfs.
- `efiboot/`: systemd-boot loader configuration and boot entry.
- `airootfs/`: overlay with `/etc/os-release`, hostname `yee-live`, motd,
  issue, autologin drop-ins, `yee-release.service`, `yee-welcome`,
  `yee-session`, `/root/.bash_profile` (starts the desktop on tty1),
  `yee-release`, networkd profiles, and enabled-service symlinks for `iwd`,
  `systemd-networkd`, and `systemd-resolved`.

## 3. Test the ISO in QEMU

```sh
source ~/toolchain/env.sh   # provides qemu-system-x86_64 and OVMF_DIR here
python3 tests/test-iso-boot.py --iso build/iso-out/yeeyeeos-0.6.0-dev-x86_64.iso
```

The test boots the ISO with OVMF (UEFI, KVM when available, `-m 1536`,
`-smp 2`, virtio-gpu, virtio keyboard and tablet) and checks:

1. boot under UEFI/OVMF to systemd with the YeeYeeOS 0.6.0 release marker;
2. serial autologin root shell and `yee-welcome` banner;
3. `/etc/os-release` identifies YeeYeeOS Linux 0.6.0 (Arch base);
4. Linux kernel + x86_64 userland;
5. hostname `yee-live`, live kernel command line, identity/session tools;
6. firmware vendors, 402 MiB `/usr/lib/firmware`, Intel/AMD microcode, `iwd`
   and `systemd-networkd` enabled;
7. `cage` and `yee-shell` running with Wayland environment variables;
8. a 1280x800 QMP screendump of the rendered shell (lit/accent/bright pixel
   thresholds) saved as `yee-desktop.png`;
9. F10 opening and closing the Start overview via QMP `send-key`, verified by
   before/open/closed screendump brightness, saved as `yee-start-panel.png`.

Artifacts go to `build/iso-test-artifacts/` (serial log, JSON results, PPM/PNG
screenshots).

### Recorded result (2026-12-28, 0.6.0)

- `tests/test-iso-boot.py`: **9/9 checks passed in 37.78 s** with KVM and
  OVMF, Linux 7.3.11-arch1-2 x86_64, hostname `yee-live`, systemd-boot menu
  title `YeeYeeOS Linux 0.6.0 Developer Preview (UEFI)`, ISO label/UUID
  `2026-01-01-00-00-00-00`, desktop 1280x800, `shell=yee-shell`,
  `platform=wayland`, Qt Quick software backend.
- ISO: `yeeyeeos-0.6.0-dev-x86_64.iso`, 1,082,658,816 bytes (1.01 GiB), SHA-256
  `e8bf045794777ebc08a693715b6c2e72f8d684de560ddfb31979d5a2bf4cf217`.
- Start panel test: lit pixels went 33.74% → 50.24% → 33.74% when F10 was
  pressed twice.
- Viewed screenshots: `docs/screenshots/yee-desktop-0.6.0.png` (top bar,
  greeting, system card, dock) and `docs/screenshots/yee-start-panel-0.6.0.png`
  (System overview panel with four cards).
- Evidence: `docs/test-evidence/linux-iso-boot-0.6.0.json`,
  `docs/test-evidence/linux-iso-boot-0.6.0-serial.log`, and the two
  screenshots above.
- Earlier 0.5.0 evidence remains in `docs/test-evidence/` and
  `docs/screenshots/yee-linux-0.5.0-console.png`.

## Notes and limits

- The host must allow `ptrace` for proot (normal on Linux desktops).
- The build needs about 6 GB of free disk space for the Arch + Qt 6 build
  environment, package cache, live rootfs, work directory, and ISO.
- The image contains the `linux-firmware` default set **without**
  `linux-firmware-amd` (1.5 GiB of non-GPU AMD firmware) because the build
  disk was too small. Replace the vendor list in `packages.x86_64` with
  `linux-firmware` on a larger disk to include it. `mkinitcpio` warns about
  missing `xhci_pci_renesas` firmware; that is non-fatal.
- Not tested: physical hardware (including Lenovo B50), TCG (non-KVM) boot,
  BIOS/legacy boot (UEFI only), pointer clicks via QMP, the Power panel
  restart/power-off buttons (they call `systemctl` and were not pressed during
  the automated test), hardware GPU acceleration, and a second build for
  byte-for-byte reproducibility.
- There is no installer, window management, or desktop apps yet. Start opens
  a system overview panel, not an application launcher.
