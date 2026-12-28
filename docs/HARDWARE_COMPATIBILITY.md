# YeeYeeOS Linux hardware compatibility

Status date: 2026-12-28. Only tested configurations are listed as verified.

## Verified with the YeeYeeOS Linux 0.7.0 development ISO

| Item | Value | Status | Evidence |
| --- | --- | --- | --- |
| Machine | QEMU `q35`, `-m 1536`, `-smp 2`, KVM when available | Verified | `tests/test-iso-boot.py` results |
| Firmware | OVMF 2024.02 (`OVMF_CODE_4M.fd` + fresh `OVMF_VARS_4M.fd`), UEFI | Verified | Boot marker, serial log, screendump |
| Boot media | El Torito UEFI CD-ROM (ISO with attached FAT EFI system partition, systemd-boot) | Verified | ISO boot test |
| CPU | x86_64 virtual CPU (host passthrough under KVM), 2 cores | Verified | `yee-hwd --json`, kernel log |
| Memory | 1447 MiB visible to the live system | Verified | `yee-hwd --json` |
| Display | QEMU virtio-gpu, 1280x800 DRM output, labwc with wlroots pixman renderer, Qt Quick software rendering | Verified | QMP screendumps of the desktop, Start launcher, Settings, and Files windows |
| Input | QEMU virtio keyboard: F10, Enter, Alt+F4, and Super+E checked with QMP `send-key`; virtio tablet is attached | Keyboard verified; mouse clicks not exercised | Start launcher, Settings, Files, and close tests |
| Audio device | QEMU Intel HDA (`intel-hda` + `hda-duplex`, `-audiodev none`) | Verified that PipeWire + WirePlumber run and list the sink; no sound output check | Boot test, manual `wpctl status` |
| Network device | QEMU virtio-net (`enp0s2`, 10.0.2.15/24 via DHCP) | Verified | `yee-hwd --json` |

## Hardware support in the 0.7.0 live image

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
  `mkinitcpio` reports harmless warnings for `aic94xx` and `xhci_pci_renesas`
  firmware that are not in the included set.
- **CPU microcode:** `intel-ucode` and `amd-ucode` are installed and included
  by the initramfs `microcode` hook.
- **Networking:** `iwd`, `systemd-networkd`, and `systemd-resolved` are
  enabled. DHCP is configured for `en*`, `eth*`, and `wl*` interfaces.
  `dhcpcd` is also installed. On a live console (ttyS0) you can connect Wi-Fi
  with `iwctl` (for example `iwctl station wlan0 connect "<SSID>"`). There is
  no NetworkManager and no graphical Wi-Fi panel yet.
- **Audio:** `pipewire` 1.6, `pipewire-pulse`, `pipewire-alsa`, and
  `wireplumber` 0.5 are installed. `yee-session` starts `pipewire` and
  `wireplumber` directly (the Arch user units skip root). The labwc XF86
  volume/mute keys call `wpctl`. There is no mixer UI and no Bluetooth
  service (BlueZ is not installed).
- **Hardware detection:** `yee-hwd.service` writes `/run/yeeyee/hardware.json`
  at boot. `yee-hwd --summary` prints a short text report and
  `yee-hwd --json` prints the full JSON report (system, CPU, memory, GPUs,
  storage, network, audio, firmware/microcode). It only reads system files; it
  never installs or loads drivers. YeeYee Settings shows this report in its
  Hardware, Network, and Audio panes.
- **Graphics:** the session uses software rendering (wlroots pixman + Qt Quick
  software backend), so it does not depend on a GPU driver. Mesa is installed
  but hardware acceleration is not tested.

## Lenovo B50 notebook (target, not yet verified)

The Lenovo B50 family uses Intel or AMD x86_64 CPUs, Intel/AMD/NVIDIA
graphics, and Intel, Realtek, Broadcom, or Atheros Wi-Fi depending on the
model. The 0.7.0 live image includes firmware and microcode for those
components, plus the audio stack and the hardware report, so a test on the B50
is meaningful. It is **not verified** yet: no B50 boot report exists for the
Linux ISO. When trying it:

1. Boot in UEFI mode with Secure Boot disabled (the ISO is unsigned).
2. Use the serial or tty1 console; the desktop runs on tty1 with software
   rendering, so a GPU that is not accelerated still draws the shell.
3. Wi-Fi needs `iwctl` from a console; wired Ethernet should get DHCP
   automatically with `systemd-networkd`.
4. Please record the B50 model, the output of `yee-hwd --summary` (or
   `/run/yeeyee/hardware.json`), `uname -r`, `lsusb`, `lspci -nnk`, whether
   `/usr/lib/firmware` loads firmware (`dmesg | grep -i firmware`), whether
   `wpctl status` shows an audio sink, and a screenshot or serial log.

## Target hardware classes (not yet verified with the Linux ISO)

- Desktop PCs and laptops with UEFI (BIOS/legacy boot is not supported).
- Intel and AMD x86_64 processors with microcode.
- Intel, AMD, and (where supported) NVIDIA graphics.
- Wi-Fi, Bluetooth, USB peripherals, audio devices, multiple displays.

These rely on Linux kernel drivers. The live image has no installer, no
login manager, and no desktop network or audio controls yet.

## Previous kernel compatibility note

The old custom-kernel 0.3.0 preview had one user report that it booted on a
Lenovo B50 notebook (kept on the `main` branch documentation). That report
does not apply to the Linux-based ISO and is not carried over as a Linux
verification.

## Planned compatibility work

- NetworkManager / desktop network UI and audio controls in YeeYee Settings.
- Compatibility database built from `yee-hwd` reports (0.8.0+).
- Driver recommendations in YeeYee Setup with explicit user approval only.
- Physical-machine test reports with serial logs and photos before any
  hardware row is marked verified.
