# YeeYeeOS Hardware Compatibility Database

Status date: 2026-12-27 · Version: 0.1.0 Developer Preview

This database records only what has been tested or explicitly implemented. An
untested component is **not** claimed compatible.

## 1. Verified test platform

| Item | Value | Status | Evidence |
| --- | --- | --- | --- |
| Machine model | QEMU `q35` (`qemu-system-x86_64` 8.2.2), `-m 256M -smp 1`, KVM on Intel Xeon E-2386G host | Verified | `build/test-artifacts/test-results.json`, `serial.log` |
| Firmware | OVMF 2024.02, `OVMF_CODE_4M.fd` + fresh `OVMF_VARS_4M.fd` | Verified | Boot test, 19/19 checks |
| Boot media | El Torito CD-ROM containing 4 MiB FAT12 `efiboot.img` | Verified | OVMF loads `BOOTX64.EFI`, `boot.cfg`, `kernel.elf` |
| CPU mode | x86-64 long mode | Verified | Kernel entry, CPUID long-mode bit |
| Display | QEMU stdvga, GOP 1280x800x32, linear framebuffer at `0x80000000`, format 1 (BGRX), pitch 5120 | Verified | Serial log + screendumps |
| RAM | 256 MiB configured; 249 MiB tracked in low 4 GiB; 282 pages used at boot in test | Verified | `mem` command, serial log |
| Timer | 8253/8254 PIT, IRQ0, 100 Hz nominal | Verified | 345 ticks observed in test, uptime increments |
| Keyboard | PS/2 keyboard, IRQ1, scan code set 1 (QEMU `sendkey` input) | Verified | Shell received and executed `help`, `mem`, `echo`, `status`, `panic` |
| Serial | COM1, 115200 8N1 output | Verified | All test assertions read from COM1 log |
| ACPI | RSDP table pointer located through UEFI configuration table (`0xfb7e014` in test) | Verified pointer only | Serial log; AML not parsed |
| Exception path | `UD2` vector 6, panic screen and register dump | Verified | Panic test in `boot_test.py` |

## 2. Untested or unimplemented hardware

| Component | 0.1.0 status | Notes |
| --- | --- | --- |
| Physical PCs / laptops | Not tested | No physical hardware validation has been done |
| Other UEFI firmware (AMI, Insyde, Phoenix, EDK II builds) | Not tested | Only OVMF 2024.02 was used |
| AMD x86-64 CPUs | Not tested | Code uses generic x86-64 CPUID and architectural instructions |
| QEMU TCG (no KVM) | Not verified | The recorded 0.1.0 evidence uses KVM |
| Secure Boot / shim / key enrolment | Not implemented | Images are unsigned |
| APIC / IOAPIC / x2APIC / MSI | Not implemented | Uses legacy 8259 PIC |
| SMP / multiple CPUs | Not implemented | Single bootstrap CPU only |
| ACPI AML, MADT, MCFG, DSDT, shutdown | Not implemented | Only RSDP pointer is saved |
| PCI / PCIe enumeration | Not implemented | No PCI config-space access |
| SATA / AHCI | Not implemented | Boot uses firmware file protocols only |
| NVMe | Not implemented | — |
| USB (UHCI/EHCI/XHCI), USB keyboards/mice | Not implemented | Only legacy PS/2 |
| Mouse / touchpad | Not implemented | — |
| Ethernet / Wi-Fi / Bluetooth | Not implemented | No network stack |
| Audio devices | Not implemented | — |
| GPU acceleration / native GPU drivers | Not implemented | Firmware GOP linear framebuffer only |
| Multi-monitor / modes other than 32 bpp linear | Not implemented | Rejects BltOnly; supports 32 bpp RGBX, BGRX, bitmask helpers |
| Framebuffer below 800x600 or above 1920x1080 | Not supported in bootloader selection | Chooses modes <= 1280x800 first, then <= 1920x1080 |
| Framebuffer or RAM above 4 GiB physical | Not supported in phase 1 | Identity map covers 0–4 GiB |
| S3 suspend / hibernate / power management | Not implemented | `halt` stops the CPU; `reboot` uses port 0xCF9 on QEMU q35 |
| UEFI runtime services (RTC, variables) | Not used | — |

## 3. Minimum practical requirements for the tested path

- x86-64 UEFI firmware that can boot from an El Torito CD-ROM (or mount the
  FAT12 boot image), with a GOP linear framebuffer mode of at least 800x600 at
  32 bpp.
- At least 64 MiB RAM is needed by the kernel's low-memory bitmap/static
  structures and 128 KiB heap; 256 MiB is the tested configuration.
- PS/2 keyboard for the shell (no USB HID yet); COM1 serial output for full
  diagnostics mirroring.
- For a CPU without legacy PS/2 keyboard, the kernel still boots but the shell
  receives no input.

This database will gain entries only when a specific machine, firmware, or
device passes documented tests. Planned driver roadmap: UEFI framebuffer
(done), keyboard (PS/2 done; USB planned), mouse, PCI enumeration, storage
(SATA/NVMe), USB, Ethernet, graphics acceleration, audio, Wi-Fi.
