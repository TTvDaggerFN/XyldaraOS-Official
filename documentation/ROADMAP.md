# YeeYeeOS Development Roadmap

Version numbers reflect actual progress, not planned features. The current
release is **0.3.0 Developer Preview** (2026-12-27). Previous releases were
0.2.0 (ring-3, syscalls, scheduler) and 0.1.0 (bootable foundation).

| Phase | Target version | Scope | Current status (0.3.0) |
| --- | --- | --- | --- |
| 1. Bootable foundation | 0.1.0 | Repo, toolchain, UEFI loader, kernel entry, framebuffer, diagnostics, QEMU/OVMF image | **Done in QEMU/OVMF.** Secure Boot and physical hardware not done. |
| 2. Kernel | 0.2.0–0.3.0 | Virtual memory hardening, interrupts/APIC, scheduler, threads, processes, syscalls, IPC | **Substantially implemented; partial.** 0.3.0 adds priority scheduling with aging, idle + kworker threads, sleep/wait states, `fork`/`exec`/`waitpid`, strict ELF64 loader, per-task fds, pipes, message queues, `brk`, 16 syscalls, a compiler stack canary, kernel stack/IST guard pages, kernel W^X, ACPI MADT parsing, a calibrated 100 Hz LAPIC timer, IOAPIC keyboard routing with PIC/PIT fallback, spinlocks, GS-based per-CPU state with MADT CPU slots, INIT/SIPI AP startup with a low-memory trampoline, per-AP GDT/TSS/IST1 tables, per-AP LAPIC timers, vector 48 IPI/TLB shootdown, a cross-CPU spinlock contention probe, multi-CPU scheduling where APs pull and run READY ring-3 user tasks with per-CPU syscall/TSS state, and fault-injection tests (48/48 boot + 5/5 APIC + 5/5 per-CPU + 5/5 AP startup + 5/5 AP interrupt (`-smp 4`) + 5/5 IPI (`-smp 4`) + 5/5 SMP scheduler (`-smp 4`) + 10/10 hardening QEMU checks). **Still missing:** kernel tasks pinned to CPU0, reschedule IPI, cross-CPU kernel preemption, x2APIC/MSI, KASLR/ASLR, AVX-512 state, general kernel-thread API, signals, timeouts, shared memory. |
| 3. Hardware | 0.3.x–0.4.x | PCI, ACPI, timers, storage, USB, Ethernet | **Partial.** Read-only legacy PCI inventory + `hw`; ACPI RSDP/XSDT/RSDT/MADT parser; LAPIC 100 Hz timer + IOAPIC keyboard with PIC/PIT fallback. No PCIe resource assignment, ACPI AML/MCFG, storage, USB, or network drivers. |
| 4. Graphics | 0.4.0 | Compositor, window manager, YeeYee Shell, Launcher, Explorer, Settings | Not started. Kernel console UI is only a diagnostic interface. |
| 5. Native ecosystem | 0.4.0–0.5.0 | YEF spec, loader, SDK, packaging, YeeYee Store | Partial: YEF 1.0-draft spec + host tool 0.1.0 + 17 tests, minimal `user/sdk/yee_user.h` and static ELF64 `exec`. No in-OS YEF loader, full SDK, or store. |
| 6. Security | 0.5.0 | YeeYee Defender, scanning, quarantine, behavior monitoring, permissions, secure updates | Not started. |
| 7. Compatibility | 0.6.0 / 0.7.0 | Linux ABI/runtime; Wine-based Windows layer; unified Bridge UI | Not started. ELF loading alone is not Linux compatibility. |
| 8. Installation/release | 0.8.0–1.0.0 | Installer, recovery, updates, hardware validation, docs, stable release | Not started. No installer, recovery environment, or update system. |

## Implemented in 0.3.0 (verified 48/48 boot + 5/5 APIC + 5/5 per-CPU + 5/5 AP startup + 5/5 AP interrupt + 5/5 IPI + 5/5 SMP scheduler + 10/10 hardening checks in QEMU/OVMF KVM)

- **Scheduler depth:** priority scheduler with aging (+1 effective priority per
  4 waiting ticks, capped at +5) over 12 slots (shell, idle, kworker, 9 user).
  `setprio` (1..9), sleep with 100 Hz system-tick wake, console/IPC/child-wait/sleep wait
  states, dedicated idle task, built-in kworker kernel thread, and a `sched`
  shell command. Kernel tasks stay pinned to CPU0 and are not preempted; an
  AP can preempt its current ring-3 task at slice end. One global scheduler
  spinlock covers task/descriptor/IPC/keyboard/console state and is held across
  context switches, with leaf locks for serial, log, PMM, heap, and IPC pools.
- **Process lifecycle:** `fork` clones address space, heap pages, fds, priority,
  and live FPU state; child returns 0 through the copied syscall frame. `exec(1)`
  replaces the image with the embedded static ELF64 child and keeps fds.
  `waitpid` blocks, copies 32-bit status, and reaps the zombie. `exit` and faults
  close descriptors. `brk` grows/shrinks a per-process RW/NX heap with guard
  rejection. 16-entry per-task fd table (console 0/1/2).
- **ELF64 loader:** strict header/phdr validation, x86-64 ET_EXEC only, five
  PT_LOAD page limits, page congruence, no overlap, entry in executable segment,
  RW/RX mapping, zeroed BSS, 16 KiB RW/NX stack with guard, 64 KiB image window.
  Malformed-header self-test at boot.
- **IPC:** 8 pipes (256-byte buffers, blocking read/write, EOF, fd refcounts,
  `close`), 8 keyed message queues (4 x 64-byte messages each, blocking send and
  receive), `TASK_BLOCKED_IPC` wake on state change.
- **CPU state and isolation:** x87/SSE/AVX XSAVE/XRSTOR (FXSAVE fallback),
  SMEP/SMAP, checked user copies, RX/NX user mappings, compiler stack canary
  (`-fstack-protector-strong`, global guard seeded by RDTSC before the first C
  frame, `__stack_chk_fail` panics).
- **Platform interrupts (`acpi.c`, `apic.c`):** validates the ACPI RSDP,
  RSDT/XSDT, and MADT checksums/lengths; records enabled CPUs, BSP APIC ID,
  LAPIC base, IOAPICs, and IRQ source overrides. Calibrates the LAPIC periodic
  timer against five PIT ticks while LINT0 remains ExtINT, routes the PS/2
  keyboard through IOAPIC GSI1 to vector 33, masks the 8259 PIC, and runs
  vector 32 at 100 Hz. Keeps PIC/PIT as a fallback if startup, calibration, or
  the post-switch tick check fails. Stores up to 16 enabled CPU APIC IDs for
  per-CPU slot registration. Bootstrap CPU runs the timer/keyboard; `apic`
  shell command reports MADT/LAPIC/IOAPIC state.
- **SMP groundwork:** test-and-set spinlocks (`xchgl`, pause backoff,
  `spin_trylock`, owner CPU ID, irqsave/irqrestore) protect the 100 Hz tick
  counter, and a timer-IRQ probe observes real single-CPU contention. GS-based
  per-CPU state (`IA32_GS_BASE`, 16 slots, self pointer at `%gs:0`, 108 bytes
  of fields with 128-byte stride) tracks CPU and APIC IDs, online/present
  flags, kernel stack top, IRQ count, context-switch count, per-CPU timer
  ticks, IPI count, TLB acknowledgement sequence, user dispatch count, last
  dispatched PID, current task slot, per-CPU syscall stack top/temp RSP
  (offsets 16/24), and the loaded TSS selector. MADT CPUs
  are registered as slots; boot self-tests, shell `percpu` (including `tss`,
  `ist1`, `ist1_guard`, `ipis`, and `tlb_seq`), and the `status` CPU-slot line
  are implemented. No `swapgs`; user-mode GS/TLS is reserved and unsupported.
- **AP startup:** a 139-byte trampoline linked at `0x8000` is copied to
  reserved low page `0x8000` (mapped RX, read-only; no W+X); parameters live in
  reserved RW/NX page `0x9000` (kernel PML4, stack, CPU slot, EFER bits, GDTR,
  entry). The BSP sends LAPIC INIT (`0x4500`) and SIPI vector `0x08` (up to two
  SIPI tries) to each offline MADT AP. Each AP gets 4 PMM stack pages plus an
  unmapped guard page and an 8 KiB per-AP GDT/TSS/IST1 region (4 KiB unmapped
  guard plus 4 KiB stack), enters protected and long mode (CR0.WP, CR4.PAE,
  EFER.LME plus NXE when supported), loads the shared IDT, its own GDT/TSS
  (`ltr 0x28`), enables its own LAPIC periodic timer, verifies its CPUID APIC
  ID and `%gs:0` self pointer, stores its stack top and TSS selector, sets its
  own slot online, and enters the scheduler idle loop that pulls READY user
  tasks. QEMU `-smp 2`: `percpu` reports 2 online of 2 with CPU1 APIC 1 stack
  `0xad6000`, IST1 `0x122000`, TSS `0x28`, zero switches before user tasks
  exist, and timer IRQs advancing while the BSP timer keeps running (`ticks`
  266 → 357); QEMU `-smp 4` brings CPU1–3 online with `present=4 online=4
  aps_started=3 ap_timers=3`.
- **AP interrupts and per-AP TSS/IST1:** the BSP prepares a per-AP GDT copy, a
  per-AP 64-bit TSS (RSP0 = AP stack top; IST1 = top of its own 4 KiB stack
  with an unmapped 4 KiB guard page below it), and unmaps the guard before
  SIPI. Each AP loads its own table and runs `ltr 0x28`; enables its LAPIC
  (TPR 0, SVR vector 47, LINT0/LINT1/error masked, timer divide-by-16, periodic
  vector 32 at the calibrated per-tick count) after confirming LAPIC ID equals
  CPUID APIC ID; marks its slot online; and loops `sti; hlt`. Vector 32 on an AP
  increments its `irq_count`/`timer_ticks`, sends its own LAPIC EOI, and calls
  `sched_timer_irq(regs)`; only CPU0 calls `timer_tick()`, wakes sleepers, and
  ages waiters, while an AP timer IRQ can preempt its ring-3 task at slice end.
  QEMU `-smp 4`: CPUs 1–3 online with stacks `0xad6000`/`0xadb000`/`0xae0000`
  and IST1 stacks `0x122000`/`0x124000`/`0x126000` (CPU0 stack `0x1b8000`, IST1
  `0x141000`), all TSS `0x28`, all IST1 guards unmapped; in the pre-demo AP
  interrupt suite each AP's timer ticks/IRQs advance by 135 over ~0.6 s with
  `switches=0` while the BSP scheduler switches (17 → 39); `hardening` reports
  `ap_ist1=unmapped`.
- **Cross-CPU IPIs, TLB shootdown, and cross-CPU lock contention:** vector 48
  is an IDT-installed fixed-delivery LAPIC IPI (`apic_send_ipi()`). The BSP
  serializes one request under an IRQ-safe spinlock, publishes a sequence number
  and virtual address, sends vector 48 to every other online CPU, and waits for
  each per-CPU `tlb_seq` acknowledgement (a timeout panics). AP handlers run
  `invlpg`, optionally run the spinlock probe, increment `ipi_count`,
  release-store the sequence, and send EOI. `vmm_guard_page()` and
  `vmm_unguard_page()` call `smp_tlb_shootdown()` after their local `invlpg`.
  Boot logs `YEEYEEOS_SMP_IPI_SELFTEST result=PASS cpus=4 acked=3 ipis=3 seq=5`
  and `YEEYEEOS_SPINLOCK_XCPU_CONTENTION busy=3 acquired=3 checks=6 cpus=4` on
  `-smp 4` (`cpus=2 acked=1 ipis=1 seq=1` and `busy=1 acquired=1 checks=2
  cpus=2` on `-smp 2`; `cpus=1 acked=0 ipis=0` and `skipped=1` on `-smp 1`).
  On `-smp 4`, AP `ipis` are 7/5/3 with shared `tlb_seq=7` after boot; the user
  demo adds 14 shootdowns (`tlb_seq=21`, total IPI delivery +42: AP deltas
  +14/+13/+14, BSP +1), and AP context switches are frozen at 3/11/2 during
  idle. Any CPU can initiate a shootdown and CPUs waiting for the IPI lock keep
  interrupts enabled so they can still answer. Limits: one address per request,
  no reschedule IPI or range shootdown.
- **Multi-CPU scheduling (`sched.c`, `switch.S`, `syscall_entry.S`, `smp.c`,
  `gdt.c`, `cpu.c`, `percpu.c`):** APs call `sched_ap_start()` and pull READY
  ring-3 user tasks round-robin from the shared run queue; per-CPU TSS RSP0,
  syscall stacks, and FPU state are updated on switch;
  `cpu_enable_ap_features()`/`syscall_init()` run on each AP; spawn/fork/reap do
  PMM/VMM/guard work outside the scheduler lock. On `-smp 4`, after the `user`
  demo APs report `user_dispatches=5/3/2` (total 10), `switches=8/5/4`, last
  PIDs 5/1/2, and return to idle stacks with `tlb_seq=21`; over 0.5 s idle AP
  switches/dispatches and IPIs stay frozen while AP timer ticks advance by 125
  and BSP switches 71 → 121. Limits: kernel tasks pinned to CPU0, one global
  scheduler lock held across switches, no reschedule IPI or cross-CPU kernel
  preemption, no per-AP timer calibration.
- **Kernel memory hardening:** unmapped 4 KiB guard pages below the shell stack,
  idle and kworker stacks, IST1 stack, and each user kernel stack (guard PTE
  restored before PMM reuse). The 4 GiB identity map is split into 4 KiB pages:
  `.text` RX, `.rodata` read-only NX, `.data`/`.bss` and other supervisor RAM
  RW/NX; CR0.WP always set. Shell `hardening` and `fault` QA commands; 10
  fault-injection checks cover guard writes (`0x2`), read-only writes (`0x3`),
  NX execution (`0x11`), and a real local-buffer overflow caught by the stack
  canary.
- **User demo:** 6 initial processes; PID 1 forks/execs PID 7, exchanges pipe
  and message data, reaps status 7; PID 5 blocks on console read; PID 6 tests
  `brk`, priority, sleep; PIDs 3/4 fault alone. 7 spawned, 5 exited, 2 faults.
- **QA:** 48 QEMU boot checks in 17.65 s, 5 QEMU APIC checks in 7.33 s, 5 QEMU
  per-CPU checks in 6.80 s (`-smp 2`), 5 QEMU AP startup checks in 7.99 s
  (`-smp 2`), 5 QEMU AP interrupt checks in 7.64 s (`-smp 4`), 5 QEMU IPI checks
  in 10.32 s (`-smp 4`), 5 QEMU SMP scheduler checks in 12.37 s (`-smp 4`), and
  10 QEMU hardening checks in 39.28 s; reproducible clean build;
  evidence files under `documentation/test-evidence/` and
  `documentation/screenshots/`.
- **Not included in 0.3.0:** platform/SMP items still open (kernel tasks pinned
  to CPU0, reschedule IPI, cross-CPU kernel preemption, sustained cross-CPU
  stress, x2APIC/MSI, ACPI AML/MCFG),
  KASLR/ASLR, AVX-512, shared memory,
  signals/timeouts, allocation rollback fault injection, continuous fuzzing,
  huge-page identity maps, framebuffer cache attributes, physical hardware
  validation. See
  [PROJECT_STATUS.md](../PROJECT_STATUS.md) for the full gap list.

## History

- **0.1.0:** bootable UEFI kernel foundation, PMM/heap, framebuffer, diagnostics,
  build and QEMU/OVMF test.
- **0.2.0:** TSS/IST, per-process user page tables, ring-3 mode, 5 syscalls,
  round-robin scheduler, fault isolation, zombie reaping, 29 checks.
- **Post-0.2.0 increments:** read-only PCI inventory; FXSAVE/SMEP/SMAP and
  checked copies; blocking console `read`; XSAVE/AVX state switching (36 checks).
- **0.3.0:** scheduler/process/ELF/IPC/heap/syscall-platform work and stack
  canary described above; a later 0.3.0 hardening increment adds kernel stack/IST
  guard pages, kernel W^X, and fault-injection tests; the platform-interrupt
  increment adds ACPI MADT parsing, the LAPIC timer, and IOAPIC keyboard routing;
  the SMP-groundwork increment adds spinlocks, GS-based per-CPU state, MADT CPU
  slots, and the 5-check `-smp 2` suite; the AP startup increment adds the
  low-memory trampoline, INIT/SIPI bring-up, guarded AP stacks, and a second
  5-check `-smp 2` suite; the AP interrupt increment adds per-AP GDT/TSS/IST1
  tables, guarded AP IST1 stacks, per-AP LAPIC periodic timers, interrupt-enabled
  AP idle loops, and a 5-check `-smp 4` suite; the IPI/TLB increment adds vector
  48 fixed IPIs, TLB shootdown on shared kernel guard changes, a cross-CPU
  spinlock contention probe, and a 5-check `-smp 4` IPI suite; the multi-CPU
  scheduling increment lets APs pull and run READY ring-3 user tasks with
  per-CPU syscall/TSS state and SMP locks, plus a 5-check `-smp 4` SMP
  scheduler suite.

## Next milestone — close the 0.3.x gaps and move to 0.4.0

1. **Kernel memory hardening (largely done in the 0.3.0 hardening increment):**
   the identity map is split into 4 KiB pages with kernel W^X, guard pages sit
   below all kernel stacks and IST1, and fault-injection tests cover guards,
   W^X, and the canary on the tested KVM host. Remaining: evaluate KASLR
   (requires position-independent kernel work), restore huge-page performance
   where safe, and add allocation-rollback fault injection.
2. **Platform and SMP (AP startup, per-AP TSS/IST1, and per-AP timer/idle
   loops done on QEMU `-smp 2` and `-smp 4`):** ACPI MADT parsing, LAPIC timer,
   IOAPIC keyboard routing, spinlocks, GS-based per-CPU state, INIT/SIPI AP
   startup, per-AP GDT/TSS/IST1 tables, and per-AP LAPIC timers are implemented.
   Started APs run their own timer, vector 48 IPIs (TLB shootdown and lock
   probing), and pull READY ring-3 tasks from the shared run queue; ring-3
   tasks are scheduled and preempted on APs. Next add a reschedule IPI,
   per-AP timer calibration, broader lock coverage and sustained cross-CPU
   stress, allow kernel tasks to run on APs, then consider cross-CPU kernel
   preemption and load balancing.
3. **Process and IPC depth:** COW fork, `exec` from filesystem/memory with
   arguments, shared memory, signals, read timeouts, nonblocking console input,
   fd duplication, general kernel-thread creation API.
4. **Hardening and hardware:** continuous syscall/ELF fuzzing, framebuffer cache
   attributes, QEMU TCG test run, physical UEFI PC boot report in
   [HARDWARE_COMPATIBILITY.md](HARDWARE_COMPATIBILITY.md).
5. **0.4.0 Graphics:** real compositor and window manager using the YeeYee visual
   identity, pixel backbuffer with damage tracking, keyboard/mouse abstraction,
   multi-window shell.

## Later phase gates

- **0.4.0–0.5.0 Native ecosystem:** kernel YEF loader with strict validation,
  developer-mode trust switch, ring-3 native apps, SDK headers/templates,
  package signing with a vetted Ed25519 implementation, Store metadata checks.
- **0.5.0 Security:** YeeYee Defender services, harmless test-file detection
  framework, quarantine with explicit restore, behavior observation, permission
  prompts, audit log, signed update manifests. Claims must remain bounded.
- **0.6.0 Linux ABI:** Linux syscall translation, runtime dependencies, package
  adapters where feasible. ELF loading alone is not compatibility.
- **0.7.0 Windows layer:** Bridge launcher and runtime management with
  Wine-based components where suitable; no universal compatibility claim.
- **0.8.0 Installer/recovery:** bootable installer, destructive-action approval,
  YeeYeeFS creation, boot entry install, user creation, recovery, rollback
  updates.
- **0.9.0 Stabilization:** hardware compatibility, fuzzing, performance/power,
  documentation and SBOM completion.
- **1.0.0:** stable release only after the above is implemented, tested, and
  documented.

## Parallel tracks when interfaces are stable

- YeeYeeFS research and host-side format tooling.
- YeeYee Desktop visual language and UI toolkit design.
- Threat modeling, documentation, hardware database maintenance.
- YEF specification evolution and SDK tooling (host tool remains 0.1.0 until
  signatures and loader contract are designed).
