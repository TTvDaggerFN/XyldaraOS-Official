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
`build/arch/root.x86_64`, initializes the pacman keyring, and installs
`archiso` and `mkinitcpio` from the official Arch repositories. Network access
is required the first time. Everything stays inside `build/`.

## 2. Build the development ISO

```sh
linux/scripts/build-iso.sh
```

The script runs three phases in `build/iso-work`:

1. Installs the packages listed in `linux/archiso/profile/packages.x86_64`
   into the live root filesystem (`pacman --noscriptlet`, downloaded into
   `build/pacman-cache`).
2. Copies the profile overlay and runs post-install steps inside a proot
   rooted at that root filesystem: `ldconfig`, `systemd-sysusers`, `depmod`
   for the installed kernel, and `mkinitcpio -g /boot/initramfs-linux.img -k
   /boot/vmlinuz-linux` with the archiso hook.
3. Packs `airootfs.sfs` (squashfs, zstd), builds the FAT EFI system partition
   image with systemd-boot and the kernel/initramfs, and writes the UEFI
   El Torito ISO with xorriso.

The sandbox has no real root, mount namespaces, or `chroot`, so the script
cannot call `mkarchiso` directly (it needs mounts/chroots). Instead it drives
the same Arch components (`pacman`, `mkinitcpio`, `mksquashfs`, `mkfs.fat`,
`mtools`, `xorriso`) in proot and reproduces the archiso layout: install dir
`yee`, ISO UUID and `archisosearchuuid` derived from `SOURCE_DATE_EPOCH`,
attached FAT EFI system partition, `EFI/boot.cat`, and an `airootfs.sfs`
root filesystem.

Output: `build/iso-out/yeeyeeos-0.5.0-dev-x86_64.iso` with a `.sha256` file.
`SOURCE_DATE_EPOCH` (default `1767225600`) fixes timestamps and the ISO UUID
used by the archiso initramfs hook.

The live profile is in `linux/archiso/profile/`:

- `profiledef.sh`: ISO naming, label, squashfs options, file permissions.
- `packages.x86_64`: live packages (minimal base, Linux kernel, archiso
  initramfs hooks, basic networking and disk tools).
- `pacman.conf`: package repositories used while installing the live rootfs.
- `efiboot/`: systemd-boot loader configuration and boot entry.
- `airootfs/`: overlay with `/etc/os-release`, hostname `yee-live`, motd,
  issue, autologin drop-ins, `yee-release.service`, `yee-welcome`.

## 3. Test the ISO in QEMU

```sh
source ~/toolchain/env.sh   # provides qemu-system-x86_64 and OVMF_DIR here
python3 tests/test-iso-boot.py --iso build/iso-out/yeeyeeos-0.5.0-dev-x86_64.iso
```

The test boots the ISO with OVMF (UEFI, KVM when available), waits for the
`YEEYEEOS_LINUX_BOOT_OK version=0.5.0 arch=x86_64 init=systemd base=archlinux`
marker, checks serial autologin, the welcome banner, `/etc/os-release`,
`uname` + `/proc/version`, hostname, kernel command line, YeeYee tools, and
captures a console screendump. Artifacts go to `build/iso-test-artifacts/`
(serial log, JSON results, PNG screenshot).

### Recorded result (2026-12-28)

- `tests/test-iso-boot.py`: **6/6 checks passed in 19.94 s** with KVM and
  OVMF, Linux 7.3.11-arch1-2 x86_64, hostname `yee-live`, ISO label/UUID
  `2026-01-01-00-00-00-00`.
- ISO: `yeeyeeos-0.5.0-dev-x86_64.iso`, 466,182,144 bytes, SHA-256
  `21205f02c0a17c7031919d6f992d8d85a78c532f9b58ca06acdc88a0dc326e40`.
- Evidence: `docs/test-evidence/linux-iso-boot-0.5.0.json`,
  `docs/test-evidence/linux-iso-boot-0.5.0-serial.log`, and console screenshot
  `docs/screenshots/yee-linux-0.5.0-console.png` (viewed: real tty1/YeeYeeOS
  banner and root shell prompt).
- Not tested: physical hardware, TCG (non-KVM) boot, BIOS/legacy boot (UEFI
  only), and a second build for byte-for-byte reproducibility.

## Notes and limits

- The host must allow `ptrace` for proot (normal on Linux desktops).
- The build needs about 3 GB of free disk space for the Arch environment,
  live rootfs, work directory, and ISO.
- `linux-firmware` is not included yet, so Wi-Fi/GPU firmware on physical
  hardware is not expected to work. Only QEMU/OVMF has been tested.
- The first test build is not yet byte-for-byte reproducible across different
  host timestamps or package mirror states; the same `SOURCE_DATE_EPOCH` and
  cached packages should produce identical output and this must be measured
  before it is claimed.
- There is no installer or graphical desktop yet. This ISO is the 0.5.0 Linux
  foundation.
