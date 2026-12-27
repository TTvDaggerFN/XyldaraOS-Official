# YeeYeeOS Development Roadmap

Version numbers reflect actual progress, not planned features. The current
release is **0.1.0 Developer Preview**.

| Phase | Target version | Scope | Current status (0.1.0) |
| --- | --- | --- | --- |
| 1. Bootable foundation | 0.1.0 | Repo, toolchain, UEFI loader, kernel entry, framebuffer, diagnostics, QEMU/OVMF image | **Bootable foundation working in QEMU/OVMF.** Secure Boot and physical hardware not done. |
| 2. Kernel | 0.2.0 | Virtual memory hardening, interrupts/APIC, scheduler, threads, processes, syscalls, IPC | Partial: private 4 GiB identity paging, PMM, heap, GDT/IDT, PIC, PIT, keyboard, panic, shell. No ring 3, scheduler, processes, syscalls, IPC. |
| 3. Hardware | 0.2.x–0.3.x | PCI, ACPI, timers, storage, USB, Ethernet | Not started. |
| 4. Graphics | 0.3.0 | Compositor, window manager, YeeYee Shell, Launcher, Explorer, Settings | Not started. Kernel console UI is only a diagnostic interface. |
| 5. Native ecosystem | 0.4.0 | YEF spec, loader, SDK, packaging, YeeYee Store | Partial: YEF 1.0-draft spec + host tool + tests. No in-OS loader, SDK runtime, or store. |
| 6. Security | 0.5.0 | YeeYee Defender, scanning, quarantine, behavior monitoring, permissions, secure updates | Not started. |
| 7. Compatibility | 0.6.0 / 0.7.0 | Linux ABI/runtime; Wine-based Windows layer; unified Bridge UI | Not started. |
| 8. Installation/release | 0.8.0–1.0.0 | Installer, recovery, updates, hardware validation, docs, stable release | Not started. No installer, recovery environment, or update system. |

## Immediate next milestone — 0.2.0 Kernel expansion

The highest-priority missing functionality after the bootable foundation is a
safe execution model. Planned work, in order:

1. **User-mode foundation:** TSS with IST, per-process PML4, kernel/user page
   permissions (NX, read-only rodata, W^X), user stack and guard page.
2. **System calls:** `syscall`/`sysret` path with a validated dispatch table,
   `copy_from_user`/`copy_to_user`, and an initial call set (exit, write, yield,
   memory mapping, time).
3. **Processes and threads:** kernel process/thread objects, context switch,
   preemptive round-robin scheduler with priorities, wait queues, idle process.
4. **IPC:** message channels, shared-memory handles, event objects.
5. **APIC/ACPI:** replace the 8259/PIT path with LAPIC timer when MADT is present,
   parse ACPI tables, keep PIC/PIT fallback where needed.
6. **Boot hardening:** kernel ELF loader self-test more edge cases, map cache
   attributes for framebuffer, investigate physical hardware boot on at least one
   UEFI PC, and document results in the hardware database.

## Later phase gates

- **0.3.0 Graphics:** a real compositor and window manager using the YeeYee
  visual identity, pixel backbuffer with damage tracking, keyboard/mouse input
  abstraction, multi-window shell. No imitation of existing desktops.
- **0.4.0 Native ecosystem:** kernel YEF loader with strict validation,
  developer-mode trust switch, ring-3 native apps (`Explorer.yee`, `Terminal.yee`,
  etc.), SDK headers and build templates, package signing with a vetted Ed25519
  implementation, Store metadata verification.
- **0.5.0 Security:** YeeYee Defender services, harmless test-file detection
  framework, quarantine with explicit restore, behavior observation, permission
  prompts, audit log, signed update manifests. Claims must remain bounded; no
  guaranteed protection claims.
- **0.6.0 Linux ABI:** ELF64 loader, Linux syscall translation layer, runtime
  dependency handling, `.deb`/`.rpm`/AppImage package adapters where feasible.
  ELF loading alone is not compatibility.
- **0.7.0 Windows layer:** Bridge application launcher and Windows runtime
  management, with Wine-based components where legally and technically suitable;
  application-specific compatibility profiles, no universal compatibility claim.
- **0.8.0 Installer/recovery:** UEFI bootable installer image, disk selection
  with explicit destructive-action approval, YeeYeeFS creation, boot entry
  installation, user creation, recovery environment, rollback-capable updates.
- **0.9.0 Stabilization:** hardware compatibility testing, fuzzing, performance
  and power work, documentation and SBOM completion.
- **1.0.0:** stable public release only after the above is implemented, tested,
  and documented.

## Feature tracks that run in parallel when interfaces are stable

- YeeYeeFS research/prototype and host-side format tooling (before making it
  the default filesystem).
- YeeYee Desktop visual language and UI toolkit design once compositor
  interfaces exist.
- Documentation, threat modeling, and hardware database maintenance.
- YEF specification evolution and SDK tooling.
