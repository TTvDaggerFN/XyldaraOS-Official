# YeeYeeOS Linux hardware compatibility

Status date: 2026-12-28. Only tested configurations are listed as verified.

## Verified with the YeeYeeOS Linux 0.6.0 development ISO

| Item | Value | Status | Evidence |
| --- | --- | --- | --- |
| Machine | QEMU `q35`, `-m 1536`, `-smp 2`, KVM when available | Verified | `tests/test-iso-boot.py` results |
| Firmware | OVMF 2024.02 (`OVMF_CODE_4M.fd` + fresh `OVMF_VARS_4M.fd`), UEFI | Verified | Boot marker, serial log, screendump |
| Boot media | El Torito UEFI CD-ROM (ISO with attached FAT EFI system partition, systemd-boot) | Verified | ISO boot test |
| CPU | x86_64 virtual CPU (host passthrough under KVM) | Verified | `uname -sm`, kernel log |
| Display | QEMU virtio-gpu, 1280x800 DRM output, wlroots pixman renderer, Qt Quick software rendering | Verified | QMP screendumps of the shell and Start panel |
| Input | QEMU virtio keyboard (F10 keyboard shortcut checked with QMP) | Verified | Start panel open/close test |

## Hardware support in the 0.6.0 live image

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
  `mkinitcpio` reports a harmless warning for `xhci_pci_renesas` firmware that
  is not in the included set.
- **CPU microcode:** `intel-ucode` and `amd-ucode` are installed and included
  by the initramfs `microcode` hook.
- **Networking:** `iwd`, `systemd-networkd`, and `systemd-resolved` are
  enabled. DHCP is configured for `en*`, `eth*`, and `wl*` interfaces.
  `dhcpcd` is also installed. On a live console (ttyS0) you can connect Wi-Fi
  with `iwctl` (for example `iwctl station wlan0 connect "<SSID>"`). There is
  no graphical Wi-Fi panel yet.
- **No `linux-firmware-amd` package, no Bluetooth service, no printer or
  audio userspace (PipeWire) yet.**

## Lenovo B50 notebook (target, not yet verified)

The Lenovo B50 family uses Intel or AMD x86_64 CPUs, Intel/AMD/NVIDIA
graphics, and Intel, Realtek, Broadcom, or Atheros Wi-Fi depending on the
model. The 0.6.0 live image now includes firmware and microcode for those
components, so a test on the B50 is meaningful. It is **not verified** yet:
no B50 boot report exists for the Linux ISO. When trying it:

1. Boot in UEFI mode with Secure Boot disabled (the ISO is unsigned).
2. Use the serial or tty1 console; the desktop runs on tty1 with software
   rendering, so a GPU that is not accelerated still draws the shell.
3. Wi-Fi needs `iwctl` from a console; wired Ethernet should get DHCP
   automatically with `systemd-networkd`.
4. Please record the B50 model, `uname -r`, `lsusb`, `lspci -nnk`, whether
   `/usr/lib/firmware` loads firmware (`dmesg | grep -i firmware`), and a
   screenshot or serial log.

## Target hardware classes (not yet verified with the Linux ISO)

- Desktop PCs and laptops with UEFI (BIOS/legacy boot is not supported).
- Intel and AMD x86_64 processors with microcode.
- Intel, AMD, and (where supported) NVIDIA graphics.
- Wi-Fi, Bluetooth, USB peripherals, audio devices, multiple displays.

These rely on Linux kernel drivers. The live image has no installer, no
graphical network/settings app, and no tested hardware acceleration yet.

## Previous kernel compatibility note

The old custom-kernel 0.3.0 preview had one user report that it booted on a
Lenovo B50 notebook (kept on the `main` branch documentation). That report
does not apply to the Linux-based ISO and is not carried over as a Linux
verification.

## Planned compatibility work

- Hardware detection service and compatibility database (0.7.0).
- Driver recommendations in YeeYee Setup with explicit user approval only.
- Physical-machine test reports with serial logs and photos before any
  hardware row is marked verified.
