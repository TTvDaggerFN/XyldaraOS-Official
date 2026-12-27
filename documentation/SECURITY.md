# YeeYeeOS 0.3.0 Security Model and Verification Limits

Status date: 2026-12-27. This file states what the kernel enforces, what the
tests actually exercise, and what remains unverified. It is not a claim that
YeeYeeOS is secure against a determined attacker.

## Trust model

- Ring-3 user processes are untrusted. Syscall arguments, user pointers, lengths,
  file descriptors, ELF images passed to `exec`, and `waitpid` status pointers are
  validated by the kernel.
- Kernel code, the bootloader, and the embedded user demo/child images are
  trusted. The bootloader is unsigned; Secure Boot is not supported.
- Single-user, single-CPU-scheduling preview. There is no login, user account,
  permission system, MAC, or sandbox beyond ring-3 page protections and syscall
  checks. INIT/SIPI AP startup exists and each AP runs its own LAPIC timer and
  handles vector 48 TLB shootdown IPIs in an interrupt-enabled idle loop, but
  only the bootstrap CPU runs scheduler tasks, the system tick, and the
  keyboard.

## Controls implemented

- **Address-space isolation and kernel W^X:** each user task has a private PML4
  at 512 GiB, with RX image mappings, RW/NX stack, and guard page. The low 4 GiB
  kernel identity map is supervisor-only and split into 4 KiB pages: `.text` is
  RX, `.rodata` is read-only NX, and `.data`/`.bss` plus all other supervisor
  RAM is RW/NX. CR0.WP is always enabled; EFER.NXE is enabled when CPUID reports
  NX. No writable-executable supervisor alias remains on the tested host.
- **Kernel stack guards:** the shell (64 KiB), idle/kworker (16 KiB each), BSP
  IST1 (4 KiB), and per-user kernel stacks (16 KiB) each have a 4 KiB unmapped
  guard page below them. Each started AP has a 4-page stack (16 KiB) and a
  static 4 KiB IST1 stack, each with a 4 KiB unmapped guard page below it.
  Guard faults log a page fault panic; dynamic guard PTEs are restored to RW/NX
  identity mappings before PMM reuse. After APs are online, guard/unguard
  changes also send a vector 48 TLB shootdown IPI to every other online CPU; a
  missing acknowledgement panics. `hardening` reports the state, including
  `ap_ist1=unmapped`.
- **Checked user copies:** `vmm_user_range_ok` walks every touched page and
  requires present+user leaf entries (plus writable for write checks), rejects
  wrapping/out-of-region ranges and huge pages. `copy_from_user`/`copy_to_user`
  use `stac`/`clac` windows when SMAP is active. `write`, console/pipe `read`,
  `pipe`, `waitpid` status, and message calls use these checks before/after
  blocking.
- **CPU state:** CPUID leaf 1/7/0xD checks; CR0.EM/TS cleared, CR0.MP set;
  CR4.OSFXSR/OSXMMEXCPT, OSXSAVE, SMEP, SMAP enabled when reported. XCR0 is
  x87|SSE|AVX (AVX-512 disabled). Per-task 4096-byte, 64-byte-aligned XSAVE areas
  are reset on spawn (`XSTATE_BV=0x7`, zero registers) and saved/restored with
  XSAVE64/XRSTOR64 (FXSAVE/FXRSTOR fallback). `fork` copies the live FPU image to
  the child; `exec` resets it. Kernel C code is compiled `-mno-sse -mno-mmx`.
- **Stack canary:** kernel compiled with `-fstack-protector-strong` and
  `-mstack-protector-guard=global`. `arch.S` seeds `__stack_chk_guard` with RDTSC
  mixed with a constant before the first C frame. `__stack_chk_fail` logs
  `YEEYEEOS_STACK_GUARD_FAIL` and panics. The canary runtime file is compiled
  without stack-protector instrumentation. A fault-injection probe overflows a
  local 16-byte buffer and confirms `__stack_chk_fail` panics.
- **SMP and AP startup (APs service own LAPIC timer; scheduler single-CPU):**
  test-and-set spinlocks with owner diagnostics and IRQ-safe variants exist; the
  100 Hz tick counter is protected by `g_tick_lock`, and a boot probe observes
  real timer-IRQ contention on the bootstrap CPU. Per-CPU state is anchored
  through `IA32_GS_BASE` with a `%gs:0` self pointer and per-CPU IRQ,
  context-switch, timer-tick, IPI-count, and TLB-acknowledgement fields, plus
  the loaded TSS selector (`-smp 2` and `-smp 4` see all present CPUs online). The BSP copies a 139-byte
  trampoline to reserved low page `0x8000`, maps it RX (read-only; no writable
  alias), stores parameters and a temp GDT in RW/NX page `0x9000`, and sends
  LAPIC INIT + SIPI to each offline MADT AP. Each AP gets 4 stack pages plus an
  unmapped guard page and an 8 KiB per-AP GDT/TSS/IST1 region (4 KiB unmapped
  guard plus 4 KiB IST1 stack), enters long mode, loads the shared IDT, its own
  GDT and 64-bit TSS (`ltr 0x28`), enables its own LAPIC periodic timer (vector
  32 at the calibrated per-tick count) after confirming LAPIC ID equals CPUID,
  verifies its CPUID APIC ID and `%gs:0` self pointer, marks its own slot online,
  and loops in `sti; hlt`. Vector 32 on an AP only increments its own per-CPU
  counters and sends its own LAPIC EOI; it does not call `timer_tick()` or the
  scheduler. Vector 48 is a fixed-delivery LAPIC IPI used for TLB shootdowns
  (after shared kernel guard-page changes) and for the cross-CPU spinlock
  probe; each handler runs `invlpg`, records the request sequence, increments
  its own IPI count, and sends EOI. A boot IPI barrier
  (`YEEYEEOS_SMP_IPI_SELFTEST`) and a real cross-CPU contention probe (BSP
  holds a lock while AP IPI handlers fail trylock, then all acquire it after
  release; `YEEYEEOS_SPINLOCK_XCPU_CONTENTION`) verify the path. The kernel
  reserves GS base in ring 0 and ring 3; user-mode GS/TLS is unsupported. Most
  kernel structures are not yet SMP-safe.
- **Process lifecycle:** `fork` clones pages, fds (with pipe refcounts),
  priority, heap bounds, and FPU state; failure paths free allocations. `exec`
  validates ELF64 strictly before switching CR3 and frees the old address space
  only after the new one is active. `waitpid` validates the status range before
  blocking, reaps zombies, and returns status only after copy succeeds. `exit` and
  faults close descriptors and wake waiters. Zombie address spaces and kernel
  stacks are reclaimed by parent `waitpid` or shell reaping.
- **ELF64 loader:** little-endian x86-64 `ET_EXEC` only; exact header/phdr sizes;
  1..8 program headers; file range and table range overflow checks; `p_filesz <=
  p_memsz`; `vaddr` inside the 64 KiB image window; file/virtual offset page
  congruence; no overlapping segment pages; <=16 loaded page segments; entry
  inside an executable PT_LOAD; unmapped page flags rejected; RW/RX mapping by
  PF_W/PF_X; zero-filled tail/BSS; fresh RW/NX stack. Malformed-header self-test
  runs at boot.
- **User heap:** `brk` validates the address against heap bounds
  (`YEE_USER_BASE+64 KiB` .. stack guard page), rounds to pages, maps zeroed
  RW/NX pages, rolls back on failure, and unmaps/frees on shrink. Heap cannot
  reach the unmapped stack guard page.
- **Pipes/messages:** fixed pools (8 pipes, 8 queues) with bounds checks, ring
  indexes modulo capacity, reference counts, and `close`/exit cleanup. Blocking
  loops re-check EOF/closed state after wake.
- **Scheduler/resources:** fixed 12 slots (3 kernel + 9 user); spawn checks image
  size and caps; idle/kworker use static guarded stacks, user tasks use
  allocated guarded kernel stacks, and each started AP uses a 4-page stack plus
  an unmapped guard page and a static 8 KiB GDT/TSS/IST1 region with an unmapped
  IST1 guard. Most scheduler and syscall critical sections disable interrupts on
  the bootstrap CPU; started APs only service their own LAPIC timer and vector
  48 IPIs, and update their own per-CPU counters atomically, without touching
  shared scheduler, heap, VMM, or IPC structures. The tick counter and the IPI
  request path have spinlocks, while scheduler, heap, VMM, and IPC are not
  SMP-safe yet. User faults kill the faulting task only; RX write and NX
  execution are tested.
- **QA coverage:** 48 QEMU boot checks, 5 QEMU APIC checks, 5 QEMU per-CPU
  checks (`-smp 2`), 5 QEMU AP startup checks (`-smp 2`), 5 QEMU AP interrupt
  checks (`-smp 4`), 5 QEMU IPI checks (`-smp 4`), and 10 QEMU hardening
  checks. The boot suite covers malformed ELF headers, priority aging, negative
  pointer/call/fd checks, `brk` rejection, user fault isolation, the
  spinlock/per-CPU self-tests, the single-CPU SMP self-test and single-CPU
  IPI/XCPU skip markers, and the UD2 panic path. The APIC suite checks MADT
  parsing, active LAPIC/IOAPIC routing, keyboard input through IOAPIC GSI1, and
  timer ticks at 100 Hz. The per-CPU suite checks boot self-tests, timer-IRQ
  lock contention, both MADT CPU slots online with own stacks/TSS/IST1, GS
  stability, BSP and AP timer IRQ progress with AP switches=0, the IPI barrier
  and cross-CPU contention markers, and the `status` CPU-slot line. The AP
  startup suite checks the low trampoline markers, guarded AP stack and
  `online_by=ap` slot state, per-AP TSS/IST1, the per-AP LAPIC timer
  (`YEEYEEOS_AP_TIMER`), IPI/XCPU markers, and `status`. The AP interrupt suite
  boots four CPUs, checks per-AP TSS/IST1 (`tss=0x28`, distinct IST1 stacks,
  unmapped guards), per-AP timer tick rates, zero AP context switches with BSP
  scheduler switches, `hardening` reporting `ap_ist1=unmapped`, and `status`.
  The IPI suite boots four CPUs, checks the boot IPI barrier and cross-CPU
  spinlock contention markers, per-AP IPI counts and shared TLB sequence,
  runs the ring-3 user demo with all APs online and verifies that TLB
  shootdowns advance the shared sequence and every AP's IPI count while AP
  context switches stay zero, and checks `hardening` and `status`. The
  hardening suite checks `hardening` status and injects faults on the shell
  stack guard, IST1 guard, allocated user kernel-stack guard, RX text write, R/NX
  rodata write, RW/NX data execute, and a real stack-canary overflow. See
  [test-evidence/boot-test-results.json](test-evidence/boot-test-results.json),
  [test-evidence/apic-test-results.json](test-evidence/apic-test-results.json),
  [test-evidence/percpu-test-results.json](test-evidence/percpu-test-results.json),
  [test-evidence/smp-test-results.json](test-evidence/smp-test-results.json),
  [test-evidence/apirq-test-results.json](test-evidence/apirq-test-results.json),
  [test-evidence/ipi-test-results.json](test-evidence/ipi-test-results.json),
  and
  [test-evidence/hardening-test-results.json](test-evidence/hardening-test-results.json).

## What is not verified or not implemented

- **Not a security certification or audit.** No independent review, no
  continuous fuzzing, no coverage-guided fuzzing, no formal verification.
- **Malformed ELF coverage is limited:** only header-level malformed cases run in
  the boot self-test; full PT_LOAD corruption, overlap, and mapping-failure paths
  are exercised only by code review and one valid child image. No adversarial
  ELF corpus was fuzzed.
- **Rollback paths and broad memory corruption are not fuzzed.** One real local
  buffer overflow checks the canary failure path; spawn/fork/brk allocation
  rollback and every possible stack-overflow pattern are not exhaustively
  fault-injected.
- **Guard coverage is one page per stack and layout is fixed.** A stack overflow
  larger than one 4 KiB guard page can skip the guard; KASLR is not implemented,
  so stack and kernel addresses are fixed.
- **FXSAVE fallback was not exercised** because the KVM host supports XSAVE/AVX.
- **KASLR/ASLR and AVX-512 state are not implemented.** The kernel remains at a
  fixed layout (`0x100000`). W^X NX enforcement requires CPU NX support; on a CPU
  without NX, text/rodata write protection still applies, but data pages cannot
  be made non-executable.
- **Multi-CPU scheduling and cross-CPU safety are not implemented.** INIT/SIPI
  startup brings three APs online on QEMU `-smp 4` and one AP on `-smp 2`: each
  AP enters long mode, loads its own GDT/TSS (`ltr 0x28`) with a guarded IST1
  stack and the shared IDT, verifies APIC ID/GS, starts its own LAPIC periodic
  timer, marks its per-CPU slot online, and idles in `sti; hlt`. Only the
  bootstrap CPU schedules tasks and handles the system tick and keyboard; APs
  do not execute tasks or ring-3 code. Vector 48 fixed IPIs carry TLB
  shootdown requests initiated by the bootstrap CPU when shared kernel guard
  PTEs change, and one boot-time cross-CPU spinlock contention probe runs via
  those IPIs. Up to 16 slots are modeled, and only QEMU `-smp 2` and `-smp 4`
  were tested. Most kernel data structures still rely on disabling interrupts
  on the single CPU and are not SMP-safe. There is no sustained cross-CPU lock
  or memory-ordering stress test, no AP reschedule/call IPI, no shootdown
  range or AP-initiated shootdown, and AP exception/double-fault behavior is
  not fault-injected. AP startup needs APIC mode, and x2APIC and MSI are
  absent. The kernel reserves GS base in ring 0 and ring 3 and has no
  `swapgs`; user-mode GS/TLS is unsupported. The PIC/PIT fallback path is
  kept, but it was not exercised on the tested host.
- **IPC and lifecycle limits:** no shared memory, no signals, no timeouts, no
  nonblocking console input, no `open`, no fd duplication, no copy-on-write
  fork, `exec` only for embedded program id 1. Message queues persist without
  permission checks (any user can use keys 1..8). Pipes/message waits wake all
  IPC waiters (thundering-herd retry).
- **User-facing limits:** any user process can read the shared keyboard queue and
  use any pipe/message key if it guesses/opens fds; there is no per-user
  isolation beyond the process. `fork` eagerly copies pages (memory pressure can
  fail `fork`).
- **Running out of resources:** spawn/fork/pipe/brk failures return `-1`/old
  break; no OOM killer or swap. No test exhausts all slots, pipes, queues, or
  memory; rollback paths are not fault-injected.
- **Physical hardware, TCG, other CPUs/firmware, Secure Boot** are untested or
  unimplemented. Framebuffer cache attributes are not set.
- **Read/write caps:** 256 bytes per call; console input returns queued bytes with
  no line editing, echo, or newline translation beyond delivery.

## Hardening roadmap

1. **Done on tested KVM host:** SMEP, SMAP, NX/W^X user mappings and kernel W^X
   (RX text, read-only NX rodata, RW/NX data), checked copies, XSAVE/AVX state
   switching, disabled AVX-512, compiler stack canary, strict ELF64 header
   checks, negative syscall tests, fault isolation, reaping, kernel stack and
   IST guard pages, ACPI MADT parsing, LAPIC timer calibration, IOAPIC keyboard
   routing with PIC/PIT fallback, test-and-set spinlocks (tick counter
   protected), GS-based per-CPU state and MADT CPU slots, INIT/SIPI AP startup
   with a read-only RX trampoline, guarded AP stacks, per-AP GDT/TSS/IST1
   tables, per-AP LAPIC timer idle loops (up to 4 CPUs online on QEMU
   `-smp 4`), vector 48 IPI/TLB shootdown, and a boot-time cross-CPU spinlock
   contention probe, and fault-injection tests for guard writes, W^X
   violations, and a real stack-canary overflow. AP scheduling/task execution,
   broader SMP-safe locking, and sustained cross-CPU lock stress are still
   absent.
2. **Next:** fault-injection tests for allocation rollback paths; malformed ELF
   corpus/fuzzer; KASLR study/PIC work; huge-page identity-map optimization.
3. **Platform:** INIT/SIPI AP startup, per-AP TSS/IST1, per-AP LAPIC
   timer/idle loops, vector 48 IPI/TLB shootdown, and a cross-CPU spinlock
   contention probe are done on QEMU `-smp 2` and `-smp 4`; next come AP task
   scheduling and load balancing, broader spinlock coverage for kernel
   structures, sustained cross-CPU lock stress, x2APIC/MSI, and ACPI
   AML/MCFG; then evaluate kernel preemption.
4. **IPC/lifecycle:** COW fork, signals, timeouts, shared memory with explicit
   ownership, fd duplication, path-based `exec` with validated filesystem.
5. **0.5.0 product security:** YeeYee Defender, updates/signing, permissions as
   listed in [ROADMAP.md](ROADMAP.md).
