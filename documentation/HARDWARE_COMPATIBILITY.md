# YeeYeeOS Hardware Compatibility Database

Status date: 2026-12-27 · Version: 0.3.0 Developer Preview

This database records only what has been tested or explicitly implemented. An
untested component is **not** claimed compatible.

## 1. Verified test platform

| Item | Value | Status | Evidence |
| --- | --- | --- | --- |
| Machine model | QEMU `q35` (`qemu-system-x86_64` 8.2.2), `-m 256M`, KVM on Intel Xeon E-2386G host; boot/APIC/hardening tests use `-smp 1`, per-CPU and AP startup tests use `-smp 2`, AP interrupt and IPI tests use `-smp 4` | Verified | `documentation/test-evidence/boot-test-results.json`, `documentation/test-evidence/percpu-test-results.json`, `documentation/test-evidence/smp-test-results.json`, `documentation/test-evidence/apirq-test-results.json`, `documentation/test-evidence/ipi-test-results.json` |
| Firmware | OVMF 2024.02, `OVMF_CODE_4M.fd` + fresh `OVMF_VARS_4M.fd` | Verified | Boot test 48/48 checks; APIC test 5/5 checks; per-CPU test 5/5 checks; AP startup test 5/5 checks; AP interrupt test 5/5 checks; IPI test 5/5 checks; hardening test 10/10 checks |
| Boot media | El Torito CD-ROM containing 4 MiB FAT12 `efiboot.img` | Verified | OVMF loads `BOOTX64.EFI`, `boot.cfg`, `kernel.elf` (134,840 bytes) |
| CPU mode and features | x86-64 long mode; CPUID reports SYSCALL/SYSRET, NX, FXSR/SSE, XSAVE/AVX, SMEP, and SMAP; EFER.NXE and CR0.WP enabled; CR0.EM/TS cleared; CR4.OSFXSR/OSXMMEXCPT, OSXSAVE, SMEP, and SMAP enabled; XCR0 = x87\|SSE\|AVX (AVX-512 off) | Verified | `syscall=yes nx=yes` and `YEEYEEOS_CPU_STATE fpu=xsave sse=on smep=on smap=on avx=on` in `serial-0.3.0.log` |
| Display | QEMU stdvga, GOP 1280x800x32, linear framebuffer at `0x80000000`, format 1 (BGRX), pitch 5120 | Verified | Serial log + screendumps |
| RAM | 256 MiB configured; 249 MiB tracked in low 4 GiB (63,944 pages). 326 pages used at PMM report; the 4 KiB W^X split uses 2,048 page-table pages (8 MiB) and the 128 KiB heap uses 32 pages; 61,538 free after the user demo is reaped (2,406 used); with 4 CPUs online the same demo reports `free_pages=61499` (`-smp 4`). On `-smp 2` the started AP adds a 4-page stack plus one guard page (5 pages) and a static 8 KiB GDT/TSS/IST1 region; on `-smp 4` three APs add 15 PMM pages | Verified | `mem` command, serial log |
| Timer, sleep, and preemption | LAPIC periodic timer on vector 32 at 100 Hz calibrated against 5 PIT ticks (PIT IRQ0 fallback kept); tick counter protected by a spinlock; priority scheduler with aging on the bootstrap CPU; system-tick sleep; idle and kworker kernel tasks; BSP and each AP run their own LAPIC periodic timer (`YEEYEEOS_AP_TIMER`) | Verified | 9 PID transitions across 10 user step reports; step ticks 617–863; `sleep=ok`; `kworker loops=11` in `sched`; `ticks` 123→188 (`-smp 1`), 266→357 (`-smp 2`); `-smp 4` AP timer/IRQ deltas +135–136 over ~0.6 s |
| Interrupt controller | ACPI MADT parser (RSDP → XSDT/RSDT → MADT, signature/checksum/length checks); LAPIC at `0xfee00000` (xAPIC MMIO; INIT/SIPI IPIs for AP startup; per-AP LAPIC timers; fixed-delivery vector 48 IPIs for TLB shootdown and lock probing); IOAPIC at `0xfec00000`, GSI base 0; keyboard routed GSI1 → vector 33 to the BSP; 8259 PIC masked; PIC/PIT fallback kept (no AP startup in that mode); up to 16 enabled CPU APIC IDs stored for per-CPU slots | Verified in QEMU q35 | 5/5 APIC checks; MADT at `0xfb78000` via XSDT `0xfb7d0e8`, 1 enabled CPU in the `-smp 1` run, 4 with `-smp 4`, 5 overrides; 3,121,214 LAPIC counts over 5 PIT ticks = 624,242 counts/tick; `YEEYEEOS_ACPI`, `YEEYEEOS_INTERRUPTS`, `apic` markers in `apic-serial-0.3.0.log`; `-smp 2`/`-smp 4` runs report 2/4 CPUs, per-CPU slots, and vector 48 IPIs (5/5 IPI checks) |
| SMP groundwork (spinlocks and per-CPU state) | `xchgl` test-and-set spinlocks with owner diagnostics and irqsave/irqrestore; timer-IRQ contention probe and cross-CPU IPI contention probe; `IA32_GS_BASE` per-CPU state with `%gs:0` self pointer, 16 slots (80 bytes of fields, 128-byte stride, 64-byte aligned), IRQ/context-switch/timer-tick/IPI counters, TLB acknowledgement sequence, loaded TSS selector (`0x28`), kernel stack top; each online CPU has its own guarded stack and slot | Verified in QEMU q35 `-smp 2` | 5/5 per-CPU checks: `PERCPU_SELFTEST`/`SPINLOCK_SELFTEST` PASS; timer contention `busy=1 acquired=1 checks=2`; `present=2 online=2`, GS base `0x150340`, CPU0 (APIC 0, stack `0x1a6000`, IST1 `0x140000`, ipis=0, tlb_seq=3) and CPU1 (APIC 1, stack `0xac4000`, IST1 `0x121000`, TSS `0x28`, switches=0, ipis=3, tlb_seq=3) online; CPU0 IRQs 112→228, `timer_ticks` 98→200, switches=37; CPU1 IRQs 85→187, `timer_ticks` 85→187, switches=0; IPI selftest `cpus=2 acked=1 ipis=1 seq=1`; xcpu contention `busy=1 acquired=1 checks=2 cpus=2`; `status`: `cpu: 2 online of 2 per-CPU slot(s)`; see `percpu-serial-0.3.0.log`. User GS/TLS reserved |
| SMP AP startup (INIT/SIPI) | 139-byte trampoline linked at physical `0x8000` (page mapped RX, read-only; no W+X); parameters and temp GDT in RW/NX page `0x9000`; BSP sends LAPIC INIT (`0x4500`) + SIPI vector `0x08` (`0x608`, one retry); each AP gets 4 PMM stack pages + unmapped guard and an 8 KiB per-AP GDT/TSS/IST1 region (4 KiB unmapped guard + 4 KiB IST1 stack), enters long mode with CR0.WP/CR4.PAE/EFER.LME (+NXE), loads the shared IDT, its own GDT/TSS (`ltr 0x28`), enables its own LAPIC timer, checks CPUID APIC ID and `%gs:0` self pointer, marks its own slot online, and idles in `sti; hlt` | Verified in QEMU q35 `-smp 2` | 5/5 AP startup checks: `AP_TRAMPOLINE addr=0x8000 param=0x9000 vector=0x08 size=139`; `AP_ONLINE cpu=1 apic=1 stack_top=0xac4000 guard=unmapped online_by=ap tss=0x28 ist1=0x121000 ist1_guard=unmapped timer=32 hz=100`; `AP_TIMER cpu=1 vector=32 hz=100 irqs=2 timer_ticks=2 switches=0`; `SMP_SELFTEST result=PASS present=2 online=2 aps_started=1 ap_timers=1`; `SMP_IPI_SELFTEST result=PASS cpus=2 acked=1 ipis=1 seq=1`; `SPINLOCK_XCPU_CONTENTION busy=1 acquired=1 checks=2 cpus=2`; BSP IRQs 113→231, switches=37, ticks 266→357; CPU1 IRQs 86→191, `timer_ticks` 86→191, switches=0. No AP task scheduling; `-smp 1` reports `present=1 online=1 aps_started=0 ap_timers=0`, `SMP_IPI_SELFTEST result=PASS cpus=1 acked=0 ipis=0`, and `SPINLOCK_XCPU_CONTENTION cpus=1 skipped=1` |
| SMP AP interrupts and per-AP TSS/IST1 | Per-AP GDT copy, per-AP 64-bit TSS (RSP0 = AP stack top; IST1 = own 4 KiB stack top with 4 KiB unmapped guard below), `ltr 0x28`, per-AP LAPIC periodic timer on vector 32 at the calibrated count (TPR 0, SVR vector 47), AP idle loop `sti; hlt`, AP vector 32 handler updates its own IRQ/timer counters and sends LAPIC EOI without BSP scheduler/system tick | Verified in QEMU q35 `-smp 4` | 5/5 AP interrupt checks: CPUs 1–3 online (APIC 1–3, stacks `0xac4000`/`0xac9000`/`0xace000`, TSS `0x28`, IST1 `0x121000`/`0x123000`/`0x125000`, guards unmapped), CPU0 IST1 `0x140000`; `SMP_SELFTEST result=PASS present=4 online=4 aps_started=3 ap_timers=3`; `SMP_IPI_SELFTEST result=PASS cpus=4 acked=3 ipis=3 seq=5`; `SPINLOCK_XCPU_CONTENTION busy=3 acquired=3 checks=6 cpus=4`; AP timer/IRQ deltas +135–136 over ~0.6 s (BSP +136/+150), AP switches=0, BSP switches 17→39; `hardening` reports `ap_ist1=unmapped`; `status`: `cpu: 4 online of 4 per-CPU slot(s)`; see `apirq-test-results.json`. No AP task execution |
| SMP IPIs, TLB shootdown, and cross-CPU contention | Vector 48 IDT gate with IPI stub; fixed-delivery physical LAPIC IPI (`apic_send_ipi`); BSP publishes sequence + virtual address under an IRQ-safe spinlock, sends vector 48 to all other online CPUs, waits for per-CPU `tlb_seq` acks (timeout panics); handler runs `invlpg`, optional spinlock probe, atomic `ipi_count++`, release-store `tlb_seq`, LAPIC EOI; `vmm_guard_page()`/`vmm_unguard_page()` request shootdown after local `invlpg`; cross-CPU probe holds a lock while AP IPI handlers trylock (fail), then all acquire after release | Verified in QEMU q35 `-smp 4` | 5/5 IPI checks: `SMP_IPI_SELFTEST result=PASS cpus=4 acked=3 ipis=3 seq=5`; `SPINLOCK_XCPU_CONTENTION busy=3 acquired=3 checks=6 cpus=4`; after boot AP `ipis` 7/5/3, BSP ipis=0, shared `tlb_seq=7`; `user` demo completes with all APs online: seq +14 to 21, AP `ipis` 21/19/17, AP switches=0, BSP switches 202→222, AP timer ticks +125–126 over 0.5 s; `hardening` `ap_ist1=unmapped`; `status`: 4 online of 4; see `ipi-test-results.json`. Limits: BSP-initiated only, one address per request, no reschedule/call IPI, no shootdown range |
| Ring-3 user mode and lifecycle | 6 spawned user processes + fork child PID 7; RX image, RW/NX stack with guard page, `brk` heap; per-task XSAVE state; pipes, message queue, `fork`/`exec` of static ELF64 child, `waitpid` status 7 | Verified | Demo markers in `serial-0.3.0.log`; `pipe=ok`, `msg=ok`, `exec=ok`, `waitpid=ok status=7`, `brk=ok`, `prio=ok`, `sleep=ok` |
| CPU state and stack isolation | XSAVE/XRSTOR areas save x87/SSE/AVX YMM state (FXSAVE fallback); XMM0/XMM1 and YMM2 survive preemption and yield; `copy_from_user`/`copy_to_user` under SMAP; compiler stack canary active; canary failure fault-injected | Verified | SSE/AVX markers, successful copies with `smap=on`, `[KERNEL] Stack canary: active`, hardening canary panic |
| Kernel W^X and stack guard pages | 4 GiB identity map split to 4 KiB pages; text RX, rodata R/NX, data/BSS and other supervisor RAM RW/NX; unmapped 4 KiB guards below shell, idle, kworker, BSP IST1, user kernel stacks, AP stacks, and AP IST1 stacks; guard/unguard changes after APs are online send vector 48 TLB shootdown IPIs | Verified | `hardening` status (including `ap_ist1=unmapped`), 10/10 hardening checks; guard write error `0x2`, text/rodata write `0x3`, NX data execute `0x11`; 5/5 IPI checks show shootdowns during the user demo |
| Blocking console read | `read(0, ...)` blocks in `TASK_BLOCKED_CONSOLE`; keyboard IRQ wakes the reader; `copy_to_user` delivers queued bytes | Verified | `read-wait`, `TASK_BLOCK`/`TASK_WAKE`, `read=ok line=hi`, `PROC_EXIT pid=5 status=0` |
| Fault isolation | #PF error `0x7` (RX write) and `0x15` (NX stack) kill only the faulting PID | Verified | `YEEYEEOS_PROC_FAULT` lines; healthy PIDs 1, 2, 5, and 6 exit 0; child PID 7 exits 7 |
| IPC | 8 pipes x 256 bytes; 8 message queues (keys 1..8, 4 x 64-byte messages); blocking read/write; per-task 16-entry fd table | Verified | `pipe=ok`, `msg=ok`, `TASK_BLOCK pid=1 wait=pipe-read` |
| ELF64 loader | Strict static x86-64 ET_EXEC loader (64 KiB image window, <=8 phdrs, <=16 pages), malformed-header self-test | Verified for embedded child ELF and header self-test | `ELF64 loader self-test: PASS`, `PROC_EXEC pid=7`, `exec=ok` |
| TSS / IST | 64-bit TSS loaded on the BSP and on each AP (TR `0x28`), RSP0 per task on the BSP and AP stack top on APs, IST1 stack for vector 8 with unmapped guard page (BSP and per-AP), ring-3 I/O denied by I/O map base | Installed; BSP IST1 guard fault-injected; double-fault path not triggered | Boot log; `percpu` shows `tss=0x28` and distinct `ist1` per CPU on `-smp 4`; `fault ist` #PF CR2 guard; no double-fault test |
| Keyboard | PS/2 keyboard via IOAPIC GSI1 → vector 33 in APIC mode (PIC IRQ1 fallback), scan code set 1 (QEMU `sendkey` input) | Verified | Shell commands and user `read` (`hi` → `read=ok line=hi`) through the IOAPIC route |
| Serial | COM1, 115200 8N1 output | Verified | All test assertions and user `write` output read from COM1 log |
| ACPI | RSDP located through the UEFI configuration table (`0xfb7e014` in test); RSDP checksum, RSDT/XSDT, and MADT parsed (MADT `0xfb78000` via XSDT `0xfb7d0e8`: 1 enabled CPU in `-smp 1` runs, 2 with `-smp 2`, 4 with `-smp 4`, 1 IOAPIC, 5 interrupt overrides); extra MADT CPUs are started via LAPIC INIT/SIPI | Verified for RSDP/XSDT/MADT | Serial logs and APIC/per-CPU/AP startup/AP interrupt/IPI suites; no AML (DSDT/SSDT) or MCFG parsing |
| PCI inventory | Legacy configuration mechanism #1 (`0xCF8`/`0xCFC`), bus/slot/function scan; QEMU q35: 5 devices (host bridge `8086:29c0`, stdvga `1234:1111`, ISA bridge `8086:2918`, SATA `8086:2922`, SMBus `8086:2930`) | Verified read-only inventory | `YEEYEEOS_PCI` markers and `hw` command output in `serial-0.3.0.log`; no BAR/MMIO mapping or driver binding |
| Exception path | Kernel `UD2` vector 6 panic; ring-3 page faults; stack canary panic handler; guard/W^X/canary fault injection | Verified | Panic and user-fault tests in `boot_test.py`; hardening fault tests in `hardening_test.py` |

## 2. Untested or unimplemented hardware and platform features

| Component | 0.3.0 status | Notes |
| --- | --- | --- |
| Physical PCs / laptops | Not tested | No physical hardware validation has been done |
| Other UEFI firmware (AMI, Insyde, Phoenix, EDK II builds) | Not tested | Only OVMF 2024.02 was used |
| AMD x86-64 CPUs | Not tested | Uses generic x86-64 CPUID and architectural instructions |
| CPUs without NX or SYSCALL/SYSRET | Not verified | NX is required for user NX checks and kernel data NX; without NX, CR0.WP still protects RX text and read-only rodata. Kernel checks CPUID at boot |
| CPUs with/without SMEP/SMAP | Enabled when CPUID reports them | Verified on the tested KVM host (`smep=on smap=on`); a CPU without them runs without those protections and prints `off` in `YEEYEEOS_CPU_STATE` |
| CPUs without FXSR/SSE | Not supported for the hardening test | Boot reports `fpu=none`/`sse=off`; task SSE state save and the SSE demo require FXSR+SSE |
| XSAVE / AVX YMM state | Enabled when CPUID leaf 1 and 0xD allow; verified on the tested KVM host | CR4.OSXSAVE and XCR0 = x87\|SSE\|AVX; 4096-byte per-task areas save/restore YMM0–15 (`pid=1,2 avx=ok`); AVX-512 stays disabled |
| CPUs without XSAVE or AVX | Falls back to FXSAVE/FXRSTOR | Boot reports `fpu=fxsave ... avx=off`; task XMM state still saved, demo logs `avx=skip`; fallback runtime path was not exercised on the KVM host |
| AVX-512 / XSAVE compaction / other XCR0 states | Not implemented | Only x87, SSE, and AVX YMM state are enabled and saved; user code must not use AVX-512 |
| Kernel double-fault path (IST1) | Not tested | Guarded IST1 stacks are prepared for the BSP and every AP; `fault ist` tests the BSP guard; no test triggers a double fault |
| QEMU TCG (no KVM) | Not verified for 0.3.0 | Recorded 0.3.0 evidence uses KVM; test falls back to `-cpu qemu64` when KVM is absent |
| KASLR / ASLR, huge-page identity maps | Not implemented | Kernel linked at fixed `0x100000`; 4 GiB identity map uses 4 KiB pages (2,048 page-table pages, 8 MiB) |
| Guard overflow beyond one page / allocation rollback faults | Not tested | Each stack has one 4 KiB guard page; rollback paths are not fault-injected |
| Secure Boot / shim / key enrolment | Not implemented | Images are unsigned |
| MADT/APIC failure fallback | Implemented, not exercised on the tested host | QEMU q35 exposes MADT, LAPIC, and IOAPIC; fallback keeps PIC/PIT if LAPIC start, calibration, or the post-switch tick check fails. AP startup requires APIC mode; with extra MADT CPUs and PIC/PIT fallback the AP self-test fails (not exercised) |
| APIC / IOAPIC / x2APIC / MSI | Partially implemented | xAPIC LAPIC timer (BSP and per-AP) + one IOAPIC GSI1 keyboard route to the BSP verified; x2APIC disabled (xAPIC MMIO used); no MSI/MSI-X; MADT records up to 4 IOAPICs but only the matching first route is used |
| SMP / multiple CPUs | Partial: INIT/SIPI AP startup, per-AP TSS/IST1, per-AP LAPIC timer/idle loops, vector 48 IPI/TLB shootdown, and a cross-CPU spinlock contention probe verified on QEMU q35 `-smp 2` and `-smp 4` | APs enter long mode, load their own GDT/TSS/IST1 and the shared IDT, verify APIC ID/GS, start their own LAPIC periodic timer, run an interrupt-enabled `sti; hlt` idle loop, and service their own timer IRQs and vector 48 IPIs with zero context switches. Vector 48 IPIs provide single-address TLB shootdown initiated by the BSP and a boot-time cross-CPU spinlock contention probe. No multi-CPU scheduling or AP task execution; no reschedule/call IPI, shootdown range, or AP-initiated shootdown; no AP exception/double-fault injection; no sustained cross-CPU lock or memory-ordering stress. Kernel reserves GS base in ring 0/3 (no `swapgs`), so user-mode GS/TLS is unsupported |
| ACPI AML (DSDT/SSDT), MCFG/PCIe ECAM, shutdown/power management | Not implemented | RSDP → RSDT/XSDT → MADT parsing exists (table above); no AML interpreter, MCFG, or power management |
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
- x86-64 CPU with long mode, SYSCALL/SYSRET, NX, and FXSR/SSE for the ring-3
  demo (plus XSAVE/AVX for the AVX check, and SMEP/SMAP for the full CPU-state
  hardening check). Without SYSCALL the scheduler demo will not spawn; without
  NX the NX-stack test fails; without XSAVE/AVX the demo falls back to FXSAVE
  and logs `avx=skip`; without SMEP/SMAP the hardening check reports `off` and
  the QA suite expects `on` on its KVM target.
- ACPI MADT with a local APIC and IOAPIC is required for the verified APIC
  path; without a valid MADT/APIC the kernel falls back to 8259 PIC/PIT, but
  that fallback path was not exercised by the 0.3.0 tests on QEMU q35. AP
  startup also requires APIC mode; a multi-CPU boot that falls back to PIC/PIT
  fails the AP self-test.
- At least 64 MiB RAM is needed by the kernel's low-memory bitmap/static
  structures and 128 KiB heap; 256 MiB is the tested configuration. Each user
  process needs its image pages (up to 16 pages), 4 stack pages, page-table
  pages, and a 4-page kernel stack plus a 4 KiB guard page. The kernel W^X split
  needs 2,048 page-table pages (8 MiB). Each started AP needs a 4-page stack
  plus an unmapped guard page (5 PMM pages) and an 8 KiB static GDT/TSS/IST1
  region.
- PS/2 keyboard for the shell and user `read(0, ...)` (no USB HID yet); COM1
  serial output for full diagnostics mirroring and for user `write` output.
- For a system without a legacy PS/2 keyboard, the kernel still boots but the
  shell receives no input. User-mode GS/TLS is not supported yet because the
  kernel reserves GS base for per-CPU state. The bootstrap CPU runs the
  scheduler, system timer, and keyboard; each started AP runs its own LAPIC
  timer, vector 48 TLB shootdown IPIs, and an interrupt-enabled `sti; hlt` idle
  loop, and APs do not run scheduler tasks.

This database will gain entries only when a specific machine, firmware, or
device passes documented tests. Planned driver roadmap: UEFI framebuffer
(done), keyboard (PS/2 done; USB planned), mouse, PCI inventory (read-only
done; BAR/MMIO and drivers planned), storage (SATA/NVMe), USB, Ethernet,
graphics acceleration, audio, Wi-Fi.
