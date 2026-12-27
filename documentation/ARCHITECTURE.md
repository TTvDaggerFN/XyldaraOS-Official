# YeeYeeOS Architecture (0.1.0 Developer Preview)

This document describes the **implemented** architecture of the 0.1.0 bootable
foundation and the planned boundaries for later phases. Anything not present in
the source tree is marked as planned and must not be treated as available.

## 1. Design goals

- Original kernel and boot path for x86-64 UEFI machines.
- No dependency on the Linux, Windows NT, or XNU kernels, and no complete
  existing OS as a base.
- Small, auditable, freestanding C17 + x86-64 assembly code with no libc linked
  into the OS image.
- A clean boot contract (`BootInfo v1`) that lets the bootloader and kernel
  evolve independently.
- Honest engineering: every completed item has a build or test artifact.

## 2. Boot and handoff flow

```text
UEFI firmware (OVMF in QEMU)
  -> loads \EFI\BOOT\BOOTX64.EFI from the FAT12 El Torito image
  -> efi_main(ImageHandle, SystemTable)
       -> COM1 diagnostics + watchdog disabled
       -> locate GOP, choose 1280x800 (or 1024x768 / 800x600 fallback), SetMode
       -> draw matte-black/green/gold boot screen on the linear framebuffer
       -> open the loaded image's SimpleFileSystem volume
       -> read EFI\YEEYEE\boot.cfg (kernel path, cmdline, boot_delay_ms)
       -> read the kernel file, validate ELF64 x86-64 program headers
       -> AllocatePages(AllocateAddress, EfiLoaderCode) at 0x100000
       -> copy PT_LOAD segments, zero the span, record kernel base/span/entry
       -> find ACPI RSDP in the UEFI configuration table
       -> GetMemoryMap into a static 768-entry buffer
       -> show final splash stage, wait boot_delay_ms
       -> ExitBootServices (retry with refreshed map key if firmware asks)
       -> call ELF entry with BootInfo * in RDI (System V AMD64 ABI)
  -> kernel _start (0x100000)
       -> clear IRQ, save RDI, set 64 KiB kernel stack, clear BSS
       -> kernel_main(BootInfo *)
```

Serial markers used by tests:

- `YEEYEE_SPLASH_READY` — final splash is on screen.
- `YEEYEEOS_BOOT_OK version=0.1.0 codename=Down_South arch=x86-64 mode=...`
- `YEEYEEOS_KERNEL_PANIC vector=...` — exception path.
- `YEEYEE_BOOT_ERROR` / `YEEYEEOS_KERNEL_INIT_FAILED` — failure paths.

### Bootloader implementation notes

- `boot/uefi/efi.h` defines only the UEFI types, GUIDs, and protocol layouts
  needed by the loader. The structs follow the public UEFI Specification 2.x.
  No EDK II, GNU-EFI, GRUB, or Limine code is used.
- The bootloader is compiled as a PE32+ EFI application with
  `x86_64-w64-mingw32-gcc` (`-nostdlib -Wl,--subsystem,10 -e efi_main`).
- Kernel handoff is **System V AMD64** (`RDI = BootInfo *`). The bootloader
  target defaults to the Microsoft x64 ABI, so the function pointer is annotated
  with `__attribute__((sysv_abi))` to make the transition explicit.
- The kernel is loaded at fixed physical base `0x100000` as `EfiLoaderCode`.
  The loader validates the ELF class, endianness, machine, program-header table,
  segment bounds, and code/data physical range before copying.
- A raw PE El Torito entry is not mountable by OVMF's SimpleFileSystem driver.
  The ISO therefore embeds a 4 MiB FAT12 image (`efiboot.img`) as the El Torito
  UEFI boot image; the bootloader, `kernel.elf`, and `boot.cfg` live inside it.

### BootInfo v1

`shared/bootinfo.h` is the contract. Important fields:

| Field | Meaning |
| --- | --- |
| `magic`, `version`, `size` | `0x59454559424F4F54` ("YEEYBOOT"), 1, 312 bytes (packed) |
| `fb_base`, `fb_size`, `fb_width`, `fb_height`, `fb_pitch`, `fb_bpp`, `fb_format`, masks | UEFI GOP linear framebuffer |
| `memmap_addr`, `memmap_size`, `memmap_desc_size`, `memmap_desc_version`, `memmap_entry_count` | Raw UEFI memory map |
| `rsdp_addr` | ACPI RSDP physical address (configuration table) |
| `kernel_phys_base`, `kernel_size` | Allocated kernel span |
| `loader_base`, `loader_size` | UEFI loader image location |
| `cmdline[128]`, `bootloader_version[32]`, `boot_delay_ms` | Boot configuration |
| `boot_flags` | Handoff and runtime self-test status bits |

The kernel copies `BootInfo` and the memory map (up to 64 KiB) into its own BSS
before using them. Loader memory is then no longer needed.

## 3. Kernel structure

The kernel is a **modular monolithic** design: subsystems are separate C modules
with explicit interfaces in `kernel/include/kernel.h`, called directly from the
kernel main path. A loadable driver/module registry is planned; it does not
exist yet.

Current source modules:

| Area | Files | Role |
| --- | --- | --- |
| Entry/arch | `arch/x86_64/arch.S`, `gdt.c`, `cpu.c`, `isr.S` | Entry, stack/BSS, GDT, CPUID, IDT load, 48 stubs |
| Core | `core/kmain.c`, `log.c`, `panic.c`, `string.c`, `ui.c`, `shell.c` | Boot orchestration, log ring, panic, runtime strings, console UI, shell |
| Memory | `memory/vmm.c`, `pmm.c`, `kheap.c` | Bootstrap paging, physical pages, kernel heap |
| Interrupts | `interrupts/idt.c` | IDT gates, PIC remap/EOI, IRQ dispatch |
| Drivers | `drivers/framebuffer.c`, `serial.c`, `pit.c`, `keyboard.c` | GOP framebuffer, COM1, PIT, PS/2 keyboard |
| Shared | `shared/bootinfo.h`, `yeedraw.h`, `yee_format.h`, `font8x8_basic.h` | Handoff and shared drawing/formatting/font |

### 3.1 Kernel initialisation order

1. `serial_init`, copy and validate `BootInfo`, copy the UEFI memory map.
2. Reject framebuffers outside the low 4 GiB identity map.
3. `vmm_init_identity`: build new PML4/PDPT/PD tables, identity-map 0–4 GiB
   with 2 MiB pages, load CR3. This is done before any physical page is reused so
   firmware page tables can be safely discarded.
4. `cpu_detect`: CPUID vendor, brand, long-mode bit.
5. `fb_init`: validate the linear framebuffer and initialise the shared drawing
   descriptor.
6. `gdt_init`: load the kernel GDT (ring-0 code/data; ring-3 selectors reserved).
7. `idt_init`: install gates for vectors 0–47.
8. `pmm_init`: parse the UEFI map, mark usable pages, reserve low 1 MiB, the
   kernel span, and the framebuffer; run `pmm_self_test`.
9. `kheap_init`: allocate 32 pages from PMM, run `kheap_self_test`.
10. `pic_remap`, `pit_init`, `keyboard_init`, `interrupts_enable`; wait for PIT
    ticks to confirm IRQ delivery.
11. Write the boot log into the UI ring, draw the kernel console, emit
    `YEEYEEOS_BOOT_OK`, enter `shell_run`.

### 3.2 Memory map (phase 1)

| Range | Use |
| --- | --- |
| `0x00000000–0x000FFFFF` | Reserved (firmware low memory) |
| `0x00100000–kernel_end` | Kernel ELF image, BSS, 64 KiB boot stack, page tables, heap metadata, PMM bitmap |
| PMM-allocated pages | Kernel heap (32 pages initially) and future allocations |
| Framebuffer (`0x80000000` in QEMU test) | Reserved; direct linear framebuffer |
| All other usable low-4 GiB RAM | Free in PMM bitmap |

Page tables (`vmm.c`): 1 PML4 page, 1 PDPT page, 4 PD pages. The low 4 GiB are
mapped present + writable + executable (2 MiB pages). **NX, read-only data,
higher-half addresses, guard pages, and cache-attribute control are not yet
configured.** This is accepted for the QEMU bring-up milestone and is recorded
as a security gap in `SECURITY.md`.

### 3.3 Physical memory manager

- One bit per 4 KiB page, low 4 GiB tracked maximum (128 KiB static bitmap).
- Usable types: `EfiLoaderCode`, `EfiLoaderData`, `EfiBootServicesCode`,
  `EfiBootServicesData`, `EfiConventionalMemory` (types 1–4, 7).
- After the kernel copies `BootInfo` and the memory map, firmware boot-services
  and loader pages are reusable; only the static reservations listed above stay
  pinned.
- Allocations are first-fit contiguous runs. Self-test allocates a page, writes
  and verifies a pattern, frees it, and checks that the same page is reused.

### 3.4 Kernel heap

A single 128 KiB PMM run managed as a first-fit block list. Blocks are 16-byte
aligned, split when room remains, and coalesce with the next block on free.
The heap is single-core and has no locking (SMP is not supported in 0.1.0).
Self-test exercises allocation, pattern checks, free, reuse, and final zero
usage.

### 3.5 CPU, interrupts, and devices

- GDT entries: null, ring-0 code `0x08`, ring-0 data `0x10`, ring-3 code/data
  selectors reserved (not used; no TSS or user mode).
- IDT: 256 entries allocated, vectors 0–31 (CPU exceptions) and 32–47 (remapped
  PIC IRQs) installed as ring-0 interrupt gates. Vectors 48–255 are absent.
- Exceptions push a uniform `Registers` frame; `panic_exception` disables
  interrupts, reports to COM1, paints the panic screen, and halts. No IST stack
  switching exists yet, so a double fault that corrupts the stack is not
  recoverable.
- PIC: master vector 32, slave vector 40; IRQ0 (PIT) and IRQ1 (keyboard) and
  cascade unmasked; slave masked. IRQ handlers acknowledge with EOI.
- PIT channel 0 runs in mode 3 with divisor `1193182 / 100 = 11932` (nominal
  100 Hz). Uptime is derived from ticks; there is no wall-clock/RTC or TSC
  calibration.
- PS/2 keyboard reads set-1 scancodes from port `0x60`; supports US letters,
  digits, common punctuation, Shift, Caps Lock, Backspace, Enter, and Space.
  No mouse, USB HID, LED update, or layout selection yet.
- Serial: COM1 (`0x3F8`) 115200 8N1 polling output; kernel log and shell are
  mirrored to it. No serial input driver yet.
- Framebuffer: GOP-provided linear framebuffer; 32 bpp formats RGBX, BGRX, and
  contiguous bitmask are handled by shared pixel helpers. QEMU stdvga exposes
  1280x800 format 1 (BGRX). BltOnly modes are rejected.

### 3.6 Kernel console and shell

`core/ui.c` is a direct-framebuffer diagnostic UI. It has a fixed palette,
system status panel with self-test results, a wrapped and word-wrapped log
panel, prompt bar, and a red panic screen. It is single-threaded: the shell
loop polls the keyboard queue, halts when idle, and updates uptime.

`core/shell.c` runs in ring 0. Commands are parsed in place and logged to both
the UI ring and COM1. `panic` deliberately executes `UD2` for QA validation of
the exception path. `reboot` requests reset through port `0xCF9`; this is
verified only on the QEMU q35 target.

## 4. YEE Executable Format and tooling

YEF is an original container format, not PE or ELF with a new extension. The
1.0-draft specification is in `yef/specification/YEF-1.0-draft.md`. The 0.1.0
host tool implements:

- 160-byte header, 48-byte section entries, string table, UTF-8 manifest,
  aligned section payloads.
- SHA-256 integrity digest over the header (excluding the digest field) and the
  rest of the file.
- `create` (code + optional resource, default manifest), `inspect`, `verify`,
  and `extract`.
- Strict structural validation: magic, version, architecture, bounds, section
  types/permissions/alignment, overlap checks, entry point range, manifest
  required keys, signature record bounds, and trust flags.

Not implemented yet: kernel ELF->YEF loader, user-space process creation,
capability enforcement, dependency resolver, Ed25519 signature verification,
and package signing. `verify` refuses images with the signed flag set. See
`PROJECT_STATUS.md`.

## 5. Planned architecture (not implemented)

The following target layout is reserved for later phases and is deliberately
not faked with stub binaries:

- **HAL** (`hal/`): ACPI table parsing/AML, APIC/IOAPIC, PCIe enumeration,
  timers, MSI/MSI-X, DMA, and a driver registry.
- **Process and syscall layer**: ring-3 address spaces, TSS/IST, process and
  thread objects, preemptive priority scheduler, `syscall` entry, capability
  checks, IPC (messages, shared memory, events).
- **VFS and YeeYeeFS**: VFS layer, journaled crash-safe YeeYeeFS with
  integrity metadata, block layer for SATA/NVMe/USB, mount manager.
- **Graphics and desktop**: framebuffer compositor, multi-window shell,
  launcher, explorer, settings, and the original YeeYee Desktop design language.
- **Security**: YeeYee Defender services, ring-3 services, signed updates,
  Secure Boot integration, audit logging, and sandboxing.
- **Compatibility**: YeeYee Bridge with independent Linux ABI work and a
  legally reviewed Wine-based Windows layer; neither is present today.
- **Distribution**: YeeYee Store with signed metadata, installer, recovery
  environment, and update system.

See `ROADMAP.md` for phase gates and `PROJECT_STATUS.md` for the next milestone.
