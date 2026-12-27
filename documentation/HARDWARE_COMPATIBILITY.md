# YeeYeeOS Hardware Compatibility Database

Status date: 2026-12-27 · Version: 0.2.0 Developer Preview

This database records only what has been tested or explicitly implemented. An
untested component is **not** claimed compatible.

## 1. Verified test platform

| Item | Value | Status | Evidence |
| --- | --- | --- | --- |
| Machine model | QEMU `q35` (`qemu-system-x86_64` 8.2.2), `-m 256M -smp 1`, KVM on Intel Xeon E-2386G host | Verified | `documentation/test-evidence/boot-test-results.json` |
| Firmware | OVMF 2024.02, `OVMF_CODE_4M.fd` + fresh `OVMF_VARS_4M.fd` | Verified | Boot test, 31/31 checks |
| Boot media | El Torito CD-ROM containing 4 MiB FAT12 `efiboot.img` | Verified | OVMF loads `BOOTX64.EFI`, `boot.cfg`, `kernel.elf` |
| CPU mode and features | x86-64 long mode; CPUID reports SYSCALL/SYSRET and NX; EFER.NXE and CR0.WP enabled | Verified | `syscall=yes nx=yes` in `serial-0.2.0.log` |
| Display | QEMU stdvga, GOP 1280x800x32, linear framebuffer at `0x80000000`, format 1 (BGRX), pitch 5120 | Verified | Serial log + screendumps |
| RAM | 256 MiB configured; 249 MiB tracked in low 4 GiB (63,944 pages). 253 pages used at kernel boot, 285 including the 128 KiB heap; 63,659 free after the user demo is reaped | Verified | `mem` command, serial log |
| Timer and preemption | 8253/8254 PIT, IRQ0, 100 Hz nominal | Verified | 9 PID transitions across 10 user step reports; ticks 532–762 in the demo |
| Ring-3 user mode | 4 user processes at 512 GiB, RX image, RW/NX stack, guard page | Verified | User demo markers in `serial-0.2.0.log` |
| Fault isolation | #PF error `0x7` (RX write) and `0x15` (NX stack) kill only the faulting PID | Verified | `YEEYEEOS_PROC_FAULT` lines; healthy PIDs 1 and 2 exit 0 |
| TSS / IST | 64-bit TSS loaded, RSP0 per task, IST1 stack for vector 8, ring-3 I/O denied by I/O map base | Installed; IST1 not triggered | Boot log; no double-fault test |
| Keyboard | PS/2 keyboard, IRQ1, scan code set 1 (QEMU `sendkey` input) | Verified | Shell received `help`, `mem`, `echo`, `status`, `hw`, `user`, `echo scheduler alive`, `panic` |
| Serial | COM1, 115200 8N1 output | Verified | All test assertions and user `write` output read from COM1 log |
| ACPI | RSDP table pointer located through UEFI configuration table (`0xfb7e014` in test) | Verified pointer only | Serial log; AML not parsed |
| PCI inventory | Legacy configuration mechanism #1 (`0xCF8`/`0xCFC`), bus/slot/function scan; QEMU q35: 5 devices (host bridge `8086:29c0`, stdvga `1234:1111`, ISA bridge `8086:2918`, SATA `8086:2922`, SMBus `8086:2930`) | Verified read-only inventory | `YEEYEEOS_PCI` markers and `hw` command output in `serial-0.2.0.log`; no BAR/MMIO mapping or driver binding |
| Exception path | Kernel `UD2` vector 6 panic; ring-3 page faults | Verified | Panic and user-fault tests in `boot_test.py` |

## 2. Untested or unimplemented hardware and platform features

| Component | 0.2.0 status | Notes |
| --- | --- | --- |
| Physical PCs / laptops | Not tested | No physical hardware validation has been done |
| Other UEFI firmware (AMI, Insyde, Phoenix, EDK II builds) | Not tested | Only OVMF 2024.02 was used |
| AMD x86-64 CPUs | Not tested | Uses generic x86-64 CPUID and architectural instructions |
| CPUs without NX or SYSCALL/SYSRET | Not verified | NX is required for the NX-stack fault test; kernel checks CPUID at boot |
| CPUs with SMEP/SMAP | Not used | CR4 SMEP/SMAP are not enabled yet |
| Kernel double-fault path (IST1) | Not tested | Stack is prepared; no test triggers a double fault |
| QEMU TCG (no KVM) | Not verified for 0.2.0 | Recorded 0.2.0 evidence uses KVM; test falls back to `-cpu qemu64` when KVM is absent |
| Secure Boot / shim / key enrolment | Not implemented | Images are unsigned |
| APIC / IOAPIC / x2APIC / MSI | Not implemented | Uses legacy 8259 PIC; single CPU only |
| SMP / multiple CPUs | Not implemented | Scheduler is single-CPU; extra CPUs are not started |
| ACPI AML, MADT, MCFG, DSDT, shutdown | Not implemented | Only RSDP pointer is saved |
| PCI / PCIe resource assignment and drivers | Not implemented | Read-only legacy config #1 inventory exists (table above); no PCIe ECAM, BAR/MMIO mapping, MSI/MSI-X, bus mastering, or device drivers |
| SATA / AHCI | Not implemented | Boot uses firmware file protocols only |
| NVMe | Not implemented | — |
| USB (UHCI/EHCI/XHCI), USB keyboards/mice | Not implemented | Only legacy PS/2 |
| Mouse / touchpad | Not implemented | — |
| Ethernet / Wi-Fi / Bluetooth | Not implemented | No network stack |
| Audio devices | Not implemented | — |
| GPU acceleration / native GPU drivers | Not implemented | Firmware GOP linear framebuffer only |
| Multi-monitor / modes other than 32 bpp linear | Not implemented | Rejects BltOnly; supports 32 bpp RGBX, BGRX, bitmask helpers |
| Framebuffer below 800x600 or above 1920x1080 | Not supported in bootloader selection | Chooses modes <= 1280x800 first, then <= 1920x1080 |
| Framebuffer or RAM above 4 GiB physical | Not supported | Identity map covers 0–4 GiB; PMM tracks only low 4 GiB |
| S3 suspend / hibernate / power management | Not implemented | `halt` stops the CPU; `reboot` uses port 0xCF9 on QEMU q35 |
| UEFI runtime services (RTC, variables) | Not used | — |

## 3. Minimum practical requirements for the tested path

- x86-64 UEFI firmware that can boot from an El Torito CD-ROM (or mount the
  FAT12 boot image), with a GOP linear framebuffer mode of at least 800x600 at
  32 bpp.
- x86-64 CPU with long mode, SYSCALL/SYSRET, and NX for the full 0.2.0 feature
  set (ring-3 demo and NX fault isolation). Without SYSCALL the scheduler demo
  will not spawn; without NX the NX-stack test is expected to fail.
- At least 64 MiB RAM is needed by the kernel's low-memory bitmap/static
  structures and 128 KiB heap; 256 MiB is the tested configuration. Each user
  process needs its image pages (up to 16 pages), 4 stack pages, page-table
  pages, and a 4-page kernel stack.
- PS/2 keyboard for the shell (no USB HID yet); COM1 serial output for full
  diagnostics mirroring and for user `write` output.
- For a system without a legacy PS/2 keyboard, the kernel still boots but the
  shell receives no input.

This database will gain entries only when a specific machine, firmware, or
device passes documented tests. Planned driver roadmap: UEFI framebuffer
(done), keyboard (PS/2 done; USB planned), mouse, PCI inventory (read-only
done; BAR/MMIO and drivers planned), storage (SATA/NVMe), USB, Ethernet,
graphics acceleration, audio, Wi-Fi.
