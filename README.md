# YeeYee Development — YeeYeeOS and YeeYee AI

This repository contains two proprietary products developed by YeeYeeDevelopment:

- **YeeYee AI 0.2.0** — the core AI engine and a working local AI connection in
  [`YeeYeeAI/`](YeeYeeAI/README.md): real llama.cpp inference with a pinned
  Qwen2.5-0.5B model, CLI, read-only tools with permissions, advisory planning,
  a deterministic capability-limit guard, an opt-in OpenAI-compatible cloud
  provider with `local-only` / `auto` / `cloud-preferred` routing, and an
  original black/gold/white local web interface. Verified with 90 unit tests,
  7/7 live local tests, `yyai doctor` 10/10, and real-browser review. The cloud
  adapter is stub-tested only (no live external cloud test); OS keychain
  storage, consent dialog, complexity/cost routing, in-UI switching, persistent
  memory, voice, files, image generation, AutoPilot, and OS control are **not**
  in 0.2.0. See the
  [implementation checklist](YeeYeeAI/docs/IMPLEMENTATION_CHECKLIST.md),
  [test evidence](YeeYeeAI/docs/TEST_EVIDENCE.md), and
  [roadmap](YeeYeeAI/docs/ROADMAP.md).
- **YeeYeeOS 0.3.0 Developer Preview** — the original x86-64 UEFI operating
  system below. Version 0.3.0 adds priority scheduling with aging, idle and
  kworker kernel tasks, timer sleep and wait states, `fork`/`exec`/`waitpid`,
  a strict ELF64 loader for static programs, per-task file descriptors, pipes,
  message queues, `brk`, 16 system calls, and a compiler stack canary, building
  on XSAVE/AVX, SMEP/SMAP, PCI/ACPI inventory, and blocking console input.
  Kernel hardening adds unmapped guard pages for every kernel stack and the IST
  stack, kernel W^X (RX text, read-only NX rodata, RW/NX data), and fault-injection
  tests for guards, W^X, and the canary. The platform-interrupt increment parses
  ACPI MADT (RSDP → RSDT/XSDT → MADT), calibrates a 100 Hz LAPIC timer, and
  routes the PS/2 keyboard through the IOAPIC, with 8259 PIC/PIT fallback. The
  SMP-groundwork increment adds test-and-set spinlocks and GS-based per-CPU
  state and protects the 100 Hz tick counter with a spinlock. The AP startup
  increment adds a low-memory trampoline and INIT/SIPI bring-up so a second CPU
  enters long mode, installs its own GS per-CPU slot and guarded stack, and
  marks itself online. The AP interrupt increment adds a per-AP GDT/TSS with a
  guarded IST1 double-fault stack, a per-AP LAPIC periodic timer (vector 32),
  and an idle loop with interrupts enabled (`sti; hlt`); APs service their own
  timer IRQs without context switches while the scheduler stays on the bootstrap
  CPU. Four CPUs were verified on QEMU `-smp 4`. The IPI/TLB shootdown
  increment adds vector 48 inter-processor interrupts, TLB shootdowns when
  shared kernel guard pages change, and a real cross-CPU spinlock contention
  self-test. The multi-CPU scheduling increment lets application processors
  pull and run READY ring-3 user tasks from a shared run queue, with per-CPU
  syscall stacks/TSS and SMP spinlocks around the scheduler, PMM, heap, IPC,
  console, keyboard, serial, and log paths. The reschedule-IPI increment adds
  vector 49 so scheduler wake paths wake idle APs at once instead of waiting
  for their next timer tick. The per-AP timer calibration increment gives each
  AP its own measured LAPIC rate against the 100 Hz system tick. The lock and
  stress increment adds an IRQ-safe `g_vmm_lock` around shared identity-map
  mutators and a `stress` shell command that runs sustained multi-CPU lock,
  PMM, heap, and TLB-guard work through vector 48 IPIs. The kernel-task AP
  increment adds an opt-in scheduler path (`sched_set_ap_kernel_dispatch()`)
  and the `ktasks` QA command so application processors can run READY
  non-shell kernel tasks such as kworker while the shell and global idle task
  stay on CPU0. The call-IPI increment adds vector 50 synchronous call-function
  IPIs (`smp_call_function_all()`, `smp_call_function_cpu()`) and the `callipi`
  QA command so the BSP can run a short callback on all APs or one AP and wait
  for acknowledgement. The graphics-preview increment opens the first 0.4.0
  desktop work: the `desktop` shell command runs a kernel-mode software
  compositor and keyboard window manager with a 4 MiB PMM-backed pixel
  backbuffer, damage-rectangle tracking, a top bar, a dock, and four preview
  windows (YeeYee Shell, Launcher, Explorer, Settings); TAB changes focus, WASD
  moves the focused window, and ESC returns to the console. The pointer-desktop
  increment adds a PS/2 mouse driver on IRQ12 (IOAPIC GSI12 → vector 34, PIC
  IRQ12 fallback), an on-screen arrow cursor, click-to-focus/raise, title-bar
  dragging, dock-tile clicks, and dynamic z-order. The window-controls increment
  adds title-bar minimize, maximize/restore, and close buttons, a bottom-right
  corner resize grip, hidden-window dock reopen, and focus handoff. The
  damage-rasterization increment adds a draw clip to the shared graphics
  helpers, rasterizes only damaged rectangles instead of redrawing the full
  scene, fixes Launcher focus-highlight and resize-grip cursor damage, and
  checks at exit that the incrementally rasterized backbuffer matches a
  full-scene redraw, extending the desktop suite to 17 checks. The
  pointer-input increment adds IntelliMouse wheel and side-button decoding in
  the PS/2 mouse driver, wheel scrolling of the Explorer preview list,
  back/forward side-button focus stepping through visible windows, and
  burst-based cursor acceleration (1x/2x/3x), extending the desktop suite to
  20 checks. The pointer-depth increment adds selectable cursor acceleration
  curves (`desktop accel=off|burst|linear` and `C` cycling), side-button
  back/forward focus history, and wheel scrolling for the new 16-row
  scrollable Settings list, extending the desktop suite to 22 checks. The
  automated QEMU
  tests pass **48/48 boot checks, 5/5 APIC
  checks, 5/5 per-CPU checks, 6/6 AP startup checks, 6/6 AP interrupt checks,
  5/5 IPI checks, 6/6 SMP scheduler checks, 5/5 stress checks, 5/5 kernel-task
  AP checks, 5/5 call-IPI checks, 22/22 desktop preview checks, and 10/10 hardening
  checks** (128 QEMU checks total); remaining
  multi-CPU limits and other items are listed in
  [PROJECT_STATUS.md](PROJECT_STATUS.md).

---

## YeeYeeOS

**Codename: Down South** · **Version 0.3.0 Developer Preview** · **Architecture: x86-64 UEFI**

YeeYeeOS is an original, proprietary operating system project. It is not a Linux
distribution, a Windows theme, a web simulator, or a modified existing system.
The 0.3.0 Developer Preview adds priority scheduling, kernel threads, process
lifecycle calls (`fork`/`exec`/`waitpid`), ELF64 loading, pipes/messages, `brk`,
and stack canaries on top of the 0.2.0 ring-3 foundation.

The project is still early. It has a kernel-mode 0.4.0 desktop preview
(software compositor, damage tracking, and a keyboard-and-mouse window-manager
demo with an arrow cursor, click-to-focus/raise, title-bar drag, dock clicks,
dynamic z-order, minimize, maximize/restore, close/reopen, corner resize, Explorer and Settings wheel scrolling, side-button focus history, and selectable cursor acceleration curves),
but it does **not** yet contain full YeeYee Desktop applications,
YeeYeeFS, a YEF application loader, YeeYee Defender, YeeYee Bridge, YeeYee
Store, an installer, or networking. See [PROJECT_STATUS.md](PROJECT_STATUS.md)
for the exact, tested state and known limits.

![YeeYeeOS ring-3 scheduler demo](documentation/screenshots/kernel-processes.png)

## What works in 0.3.0

All items below are implemented and tested in QEMU with OVMF unless marked
otherwise:

- **Original UEFI bootloader** (`boot/uefi/boot.c`): a self-contained PE32+
  UEFI application. It initialises GOP graphics, draws the YeeYeeOS boot screen,
  reads `boot.cfg`, validates and loads the ELF64 kernel at `0x100000`, captures
  the UEFI memory map and ACPI RSDP, exits boot services, and passes a versioned
  `BootInfo` structure using the System V AMD64 calling convention.
- **Original kernel** (`kernel/`): C17 + x86-64 assembly, linked at `0x100000`.
  It copies the boot handoff, builds its own 4-level page tables, and runs
  independently of the firmware page tables.
- **Memory management and kernel hardening**: UEFI-map-backed physical page
  bitmap allocator for the low 4 GiB, a 128 KiB kernel heap with self-tests,
  and per-process page tables. Each user process gets a private 2 MiB user
  region at 512 GiB: code is mapped read-only and executable (RX), the stack is
  mapped writable and non-executable (RW/NX) with an unmapped guard page below
  it. The low 4 GiB kernel identity map is supervisor-only and split into 4 KiB
  pages with W^X: `.text` is RX, `.rodata` is read-only NX, and `.data`/`.bss`
  plus all other supervisor RAM is RW/NX. Every kernel stack (shell, idle,
  kworker, per-user task stacks) and the IST1 double-fault stack has a 4 KiB
  unmapped guard page. Dynamic guard mappings are restored before the physical
  page returns to the PMM. Shared identity-map guard/unguard, trampoline RX,
  and W^X mutation paths take an IRQ-safe `g_vmm_lock`.
- **CPU, TSS, and interrupts**: new GDT with ring-3 selectors, a 64-bit TSS with
  the RSP0 kernel stack and guarded IST1 double-fault stack, 256-entry IDT, ACPI
  MADT parser, test-and-set spinlocks, GS-based per-CPU state, 100 Hz LAPIC
  timer (calibrated from five PIT ticks), spinlock-protected tick counter,
  INIT/SIPI application-processor startup with a low-memory trampoline,
  per-AP GDT/TSS/IST1 tables, guarded AP stacks, per-AP LAPIC timers calibrated
  on each AP against the 100 Hz system tick with interrupt-enabled idle loops,
  multi-CPU scheduling of READY ring-3 tasks, an IRQ-safe shared-identity-map
  lock (`g_vmm_lock`),   per-CPU syscall stacks and TSS RSP0, vector 48 IPI/TLB shootdown, vector 49
  reschedule IPI for idle APs, vector 50 synchronous call-function IPI, IOAPIC
  keyboard route (GSI1 to vector 33) and PS/2 mouse route (GSI12 to vector 34),
  8259 PIC/PIT fallback, `SYSCALL`/`SYSRET`
  MSRs, EFER.NXE, CR0.WP, and a panic screen.
  When CPUID reports them, the kernel enables FXSR/SSE (CR0.EM/TS cleared,
  CR4.OSFXSR/OSXMMEXCPT set), XSAVE/AVX (CR4.OSXSAVE, XCR0 = x87|SSE|AVX), SMEP
  (CR4.SMEP), and SMAP (CR4.SMAP). The boot log reports
  `YEEYEEOS_CPU_STATE fpu=xsave sse=on smep=on smap=on avx=on` on the tested
  host; CPUs without XSAVE/AVX fall back to FXSAVE.
- **Scheduler (multi-CPU)**: preemptive priority scheduler with aging (+1 per 4
  waiting ticks, cap +5; 2-tick slice; 12 slots: shell, idle, kworker, 9 user).
  The shell and the global idle task stay on CPU0; the shell owns the console
  and CPU0 owns the system tick/keyboard. Each application processor runs
  `sched_ap_start()`'s idle loop and pulls READY ring-3 user tasks
  round-robin from the shared run queue, including migration at scheduling
  points. An opt-in AP kernel-task path (`sched_set_ap_kernel_dispatch()`,
  exercised by the `ktasks` QA command) also lets APs pick READY non-shell
  kernel tasks such as kworker; it is off by default, so boot, user-demo and
  idle checks keep deterministic user-only AP scheduling. Each AP has its own
  idle context and TSS/syscall-stack/FPU state updates on switch. One IRQ-safe
  global scheduler spinlock covers the task table, descriptors, IPC state,
  keyboard queue, and console/blocking wait coordination; it is held across a
  context switch and released by the task that runs next. An AP timer IRQ
  can preempt its current user task at slice end; kernel tasks are not
  preempted. When a user task (or, with AP kernel dispatch enabled, the
  kworker sleep wake) becomes READY, wake paths send vector 49 reschedule
  IPIs to idle APs, which pull the new work at once instead of waiting for
  their next timer tick. Built-in idle and kworker kernel threads; the kworker
  sleeps on 100 Hz system ticks and logs `YEEYEEOS_KTHREAD name=kworker
  ready`. Separate wait states for console, IPC, child wait, and sleep. The
  `sched` shell command prints `SCHEDULER (multi-CPU, priority + aging)`,
  per-CPU lines with `switches`, `user_dispatches`, `last_pid`,
  `resched_ipis`, `resched_wakes`, `kernel_dispatches`, and `last_kernel_slot`,
  `YEEYEEOS_SCHED` markers, kworker `cpu=`, and the task list. A user-task
  batch gate keeps APs from pulling demo tasks until all six PIDs exist so
  role-by-PID mapping stays deterministic. Each AP's LAPIC timer uses its own
  measured rate instead of the BSP count. Limits: AP kernel dispatch is opt-in
  (shell/global idle remain CPU0); call-IPI callbacks run in interrupt context
  and are bounded to short non-blocking work; no cross-CPU kernel
  preemption. Each task has a
  64-byte-aligned 4096-byte XSAVE area reset on spawn and switched with
  XSAVE/XRSTOR (FXSAVE fallback).
- **Process lifecycle and ELF64 loading**: `fork` clones user pages (including
  heap), descriptors, priority, and FPU state; `exec(1)` loads the embedded
  static ELF64 child through a strict loader (header/phdr bounds, RX/RW mapping,
  entry check, zero-filled BSS, fresh RW/NX stack with guard); `waitpid` blocks,
  copies the 32-bit exit status, and reaps the child. `exit`/faults close
  descriptors and leave zombies. `brk` grows/shrinks a per-process RW/NX heap
  bounded by the stack guard page. See [documentation/SYSCALLS.md](documentation/SYSCALLS.md).
- **System calls (16, numbers 0..15)**: `exit`, `write`, `read`, `yield`,
  `getpid`, `ticks`, `setprio`, `sleep`, `fork`, `exec`, `waitpid`, `brk`,
  `pipe`, `close`, `msg_send`, `msg_recv`. Pointers, lengths, descriptors, keys,
  and ELF headers are validated; copies use `copy_from_user`/`copy_to_user`
  with `stac`/`clac` under SMAP. A user helper is in `user/sdk/yee_user.h`.
- **IPC**: 8 pipes (256-byte buffers, blocking read/write, EOF, fd refcounts,
  pipe-only `close`) and 8 keyed message queues (keys 1..8, 4 messages of up to
  64 bytes each, blocking send/receive). Per-task 16-entry fd table with
  console 0/1/2 preinstalled; `fork` inherits fds and `exec` keeps them.
- **Ring-3 demo command** (`user` in the shell): starts six processes from an
  embedded 3.8 KiB (3,880-byte) flat demo image. PID 1 forks PID 7, which
  sleeps 2 ticks so the parent deterministically blocks reading the empty
  pipe, then execs the embedded static ELF64 child (5,104 bytes), passes
  `hello-pipe` through the pipe and `hello-msg` through queue key 1, and exits
  7; the parent verifies both, reaps it with `waitpid`, then exercises SSE/AVX
  steps. PID 5 blocks in console `read`, echoes `hi`, PID 6 checks `brk`,
  `setprio`, and `sleep`, and PIDs 3/4 trigger isolated RX-write and NX-stack
  faults. Result on `-smp 1`: 7 spawned, 5 exited, 2 faults, 61,506 free pages
  after reaping (the 4 GiB W^X split uses 2,048 page-table pages); on `-smp 4`
  the same demo reports `free_pages=61467` and tasks run on the APs. The
  automated test drives the keyboard and checks all markers.
- **Stack canary**: the kernel is compiled with `-fstack-protector-strong` and
  a global guard seeded from RDTSC in `arch.S` before the first C frame;
  `__stack_chk_fail` panics with `kernel stack canary corrupted`. A
  fault-injection probe overflows a real 16-byte local buffer, triggers
  `YEEYEEOS_STACK_GUARD_FAIL`, and verifies the panic.
- **Hardening QA commands**: `hardening` reports W^X leaf permissions and guard
  state; `fault <stack|ist|kstack|text|rodata|nx|canary>` injects one fault for
  each test run. The separate `tests/hardening_test.py` boots eight fresh QEMU
  sessions and checks 10 results, including #PF CR2/error codes (`0x2` guard
  write, `0x3` read-only write, `0x11` NX execute) and the canary panic.
- **Hardware-discovery increment** (`hw` command): read-only legacy PCI
  configuration-space inventory (ports `0xCF8`/`0xCFC`, up to 64 functions)
  plus CPU, RAM, framebuffer, and ACPI RSDP facts. Boot and `hw` emit
  `YEEYEEOS_HW_*` / `YEEYEEOS_PCI` serial markers. QEMU q35 reports 5 PCI devices.
  This is inventory only, not a driver framework.
- **Platform-interrupt increment** (`acpi.c`, `apic.c`, `apic` command): the
  ACPI parser validates the RSDP, walks RSDT/XSDT, and parses MADT checksums and
  lengths for enabled CPUs, the LAPIC base, IOAPICs, and IRQ source overrides.
  On QEMU q35 it finds 1 CPU, 1 IOAPIC, 5 overrides, LAPIC `0xfee00000`, and
  IOAPIC `0xfec00000`; enabled CPU APIC IDs are stored (up to 16) for per-CPU
  slot registration. The LAPIC periodic timer runs at 100 Hz (vector 32) and
  the keyboard uses IOAPIC GSI1 to vector 33. The PIC is masked in APIC mode;
  the timer is calibrated against five PIT ticks while LINT0 stays ExtINT. A
  failed LAPIC start, calibration, or timer check falls back to PIC/PIT. The
  bootstrap CPU runs the scheduler timer and keyboard; each started AP runs
  its own LAPIC timer and idle loop (see below). `apic` emits `YEEYEEOS_APIC`,
  and boot emits `YEEYEEOS_ACPI` and `YEEYEEOS_INTERRUPTS`.
- **SMP groundwork increment** (`spinlock.c`, `percpu.c`, `percpu` command):
  real test-and-set spinlocks (`xchgl`, pause backoff, `spin_trylock`, owner
  CPU ID diagnostics, `spin_lock_irqsave`/`spin_unlock_irqrestore`) protect the
  100 Hz tick counter, and a timer-IRQ probe observes real single-CPU
  contention. Per-CPU state uses `IA32_GS_BASE` pointing to a 64-byte-aligned
  16-slot array (192 bytes of fields, 192-byte stride); offset 0 is a self
  pointer, and `percpu_current()` reads `%gs:0`. Fields hold CPU/APIC IDs,
  presence/online flags, kernel stack top, IRQ count, context-switch count,
  per-CPU timer ticks, IPI count, TLB acknowledgement sequence, user dispatch
  count, last dispatched PID, current task slot, per-CPU syscall stack top and
  temporary user RSP (offsets 16/24, read by `syscall_entry.S` via `%gs`), the
  loaded TSS selector, the AP idle-wait flag, reschedule IPI count,
  reschedule-wake count, per-CPU LAPIC calibration (`timer_per_tick`,
  `timer_calib_counts`, `timer_calib_ticks`, `timer_calib_ok`), and kernel
  dispatch count / last kernel-task slot (`kernel_dispatches`,
  `last_kernel_slot`). Boot registers every MADT CPU as a slot
  (only the bootstrap CPU is online before AP startup). The `percpu` shell
  command and `status` report CPU slots; boot self-tests check the GS
  self-pointer, slot lifecycle, trylock, IRQ-state save/restore, and timer-IRQ
  contention (`YEEYEEOS_PERCPU_SELFTEST`, `YEEYEEOS_SPINLOCK_SELFTEST`,
  `YEEYEEOS_SPINLOCK_CONTENTION`); `percpu` and `YEEYEEOS_PERCPU_CPU` also
  report `kernel_dispatches` and `last_kernel_slot`. No `swapgs` handling
  exists, and user-mode GS/TLS is reserved and unsupported.
- **AP startup increment** (`smp.c`, `ap_trampoline.S`, `-smp 2` tests): the
  bootstrap CPU copies a 139-byte standalone-linked trampoline to reserved low
  page `0x8000`, maps that page RX (read-only executable, no W+X), writes the
  kernel PML4, stack, CPU slot, EFER bits, GDTR, and entry point into reserved
  RW/NX page `0x9000`, and sends LAPIC INIT (`0x4500`) plus SIPI vector `0x08`
  (with one retry) to each offline MADT CPU. Each AP gets a 4-page PMM stack
  with an unmapped guard page, enters protected and long mode with CR0.WP,
  CR4.PAE, and EFER.LME (plus NXE when supported), loads its own GDT/TSS and
  the shared IDT, calibrates its own LAPIC timer with a one-shot count over 10
  system ticks (measured rate stored per CPU), starts its periodic timer at
  that rate, verifies its CPUID APIC ID and `%gs:0` self pointer, sets its own
  stack top and online flag, and enters the scheduler idle loop, which pulls
  READY user tasks (and, when AP kernel dispatch is enabled, AP-eligible kernel
  tasks). With QEMU `-smp 2`, `percpu` reports 2 online of 2: CPU0
  (APIC 0, stack `0x1c6000`, IST1 `0x14e000`) and CPU1 (APIC 1, stack `0xae4000`,
  IST1 `0x12f000`, zero switches before any user task exists) while both timers
  run; `YEEYEEOS_AP_TRAMPOLINE`, `YEEYEEOS_AP_ONLINE`, `YEEYEEOS_AP_CALIBRATION`
  (`cpu=1 per_tick=602380 counts=6023807 ticks=10 bsp_per_tick=602501`),
  `YEEYEEOS_AP_TIMER`, and `YEEYEEOS_SMP_SELFTEST result=PASS present=2
  online=2 aps_started=1 ap_timers=1` record the boot result. **Limits:** each
  AP calibrates against the shared 100 Hz system tick, not a per-AP PIT; idle
  APs wake on a vector 49 reschedule IPI when user work becomes READY, or on
  their own timer tick; QEMU `-smp 2` and `-smp 4` are tested.
- **AP interrupt increment** (`gdt.c`, `apic.c`, `smp.c`, `-smp 4` test): each
  AP gets its own GDT copy (same code/data selectors), its own 64-bit TSS, and
  its own 4 KiB IST1 double-fault stack with an unmapped 4 KiB guard page below
  it; the bootstrap CPU prepares the table and unmaps the guard before SIPI.
  The AP loads its table (`gdt_ap_install()`), runs `ltr 0x28`, enables its LAPIC
  (`apic_ap_start()`, TPR 0, SVR vector 47), confirms its LAPIC ID matches CPUID,
  calibrates its own LAPIC rate against 10 system ticks, and starts its
  periodic LAPIC timer on vector 32 at that rate, then enters the scheduler
  idle loop (`sti; hlt` when no eligible task is ready). Vector 32 on every CPU calls `sched_timer_irq(regs)` after incrementing
  the per-CPU IRQ/timer counters and sending EOI; only CPU0 advances the system
  tick and wakes sleepers. With QEMU `-smp 4`, `YEEYEEOS_SMP_SELFTEST
  result=PASS present=4 online=4 aps_started=3 ap_timers=3`: APIC 1–3 use
  stacks `0xae4000`, `0xae9000`, `0xaee000` and IST1 stacks `0x12f000`,
  `0x131000`, `0x133000` (CPU0 stack `0x1c6000`, IST1 `0x14e000`); each AP
  calibrated its own rate (`per_tick=601052`/`601062`/`600989` vs BSP `601179`);
  in the pre-demo AP interrupt suite each AP's timer ticks and IRQs advance by
  146/146/147 over 0.6 s with   `switches=0` while the BSP scheduler switches
  (17 → 38); `hardening` reports `ap_ist1=unmapped`. APs switch and run tasks once user
  tasks exist (see the multi-CPU scheduler increment below). **Limits:** only
  xAPIC mode is supported; user-mode GS/TLS is unsupported. Vector 50 runs
  bounded call-function callbacks in interrupt context (see below).
- **IPI/TLB shootdown increment** (`apic.c`, `smp.c`, `vmm.c`, `spinlock.c`,
  `isr.S`, `idt.c`, `-smp 4` test): vector 48 is a fixed-delivery LAPIC IPI
  (`apic_send_ipi()`). The BSP sends it to every other online CPU with a TLB
  request (sequence number plus virtual address); each AP handler runs `invlpg`,
  records the sequence in its per-CPU `tlb_seq`, increments `ipi_count`, and
  sends EOI. `vmm_guard_page()`/`vmm_unguard_page()` request a shootdown after
  changing shared kernel guard PTEs. A boot IPI barrier
  (`YEEYEEOS_SMP_IPI_SELFTEST result=PASS cpus=4 acked=3 ipis=3 seq=5`) and a
  cross-CPU spinlock contention test (`YEEYEEOS_SPINLOCK_XCPU_CONTENTION
  busy=3 acquired=3 checks=6 cpus=4`) run before the shell. `percpu` reports
  per-CPU `ipis`, `tlb_seq`, `resched_ipis`, and `resched_wakes`: after boot
  APs 1–3 have `ipis=7/5/3` with `tlb_seq=7`; the `user` demo on `-smp 4`
  triggers 14 more shootdowns (`tlb_seq=21`, total delivery +42: AP deltas
  +12/+14/+14, BSP +2, AP totals 19/19/17), after which AP switches are frozen
  at 6/2/7, AP timer ticks advance by 135/136/136, and the BSP scheduler
  switches (62 → 82). Shared identity-map
  mutation paths (`vmm_guard_page`, `vmm_unguard_page`, `vmm_make_identity_rx`,
  `vmm_harden_kernel_image`) take an IRQ-safe `g_vmm_lock` (lock order:
  `g_vmm_lock` → `g_ipi_lock` → `g_stress_lock`/`g_pmm_lock`/`g_kheap_lock`).
  Any CPU can initiate a shootdown; CPUs waiting for the IPI lock
  keep interrupts enabled with a trylock/sti/pause/cli loop so they can still
  answer. **Limits:** one address per request; no shootdown range. The separate
  vector 50 call IPI covers synchronous bounded callbacks.
- **Multi-CPU scheduler increment** (`sched.c`, `switch.S`, `syscall_entry.S`,
  `syscall.c`, `ipc.c`, `keyboard.c`, `serial.c`, `log.c`, `pmm.c`, `kheap.c`,
  `smp.c`, `gdt.c`, `cpu.c`, `percpu.c`, `-smp 4` test): APs call
  `sched_ap_start()` and pull READY ring-3 user tasks from the shared run
  queue; per-CPU TSS RSP0, syscall stacks, and FPU save/restore are updated on
  every switch, and `cpu_enable_ap_features()`/`syscall_init()` run on each AP.
  New leaf spinlocks protect serial, log, PMM, heap, and the shared scheduler/
  fd/IPC/keyboard/console state; spawn/fork/reap reserve or detach task slots
  under the scheduler lock and do PMM/VMM/guard work outside it. The
  **reschedule-IPI increment** (`smp.c`, `sched.c`, `isr.S`, `idt.c`,
  `percpu.c`, `kernel.h`, `-smp 4` test) adds vector 49: READY-user-task wake
  paths send it to APs waiting in their idle loop, so new work is picked up at
  once instead of on the next timer tick. Idle APs count received reschedule
  IPIs and idle wakes in `CpuState`. On QEMU `-smp 4`, after the `user` demo
  APs report `user_dispatches=3/1/4` (total 8), `switches=6/2/7`, last PIDs
  5/2/1, `resched_ipis=7/1/4` with matching `resched_wakes=7/1/4` (BSP 0), and
  return to their idle stacks with `tlb_seq=21`; over a 0.5 s idle interval AP
  switches/dispatches, IPIs, and reschedule counters stay frozen while AP timer
  ticks advance by 134/135/135 and the BSP keeps switching (82 → 135).
  **Limits:** AP kernel dispatch is opt-in and off by default; shell/global idle
  stay on CPU0; one global scheduler lock is held across context switches; no
  cross-CPU kernel preemption (vector 50 call IPIs run bounded callbacks in
  interrupt context).
- **VMM lock coverage and cross-CPU stress increment** (`vmm.c`, `stress.c`,
  `smp.c`, `shell.c`, `stress_test.py`, `-smp 4` test): an IRQ-safe
  `g_vmm_lock` serializes the shared identity-map mutators (`vmm_guard_page`,
  `vmm_unguard_page`, `vmm_make_identity_rx`, `vmm_harden_kernel_image`). The
  `stress` shell command runs 32 rounds; in each round a vector 48 IPI makes
  every online CPU run 24 worker iterations (shared spinlock increment,
  page allocate/write/verify/free, 64-byte heap allocate/write/verify/free)
  before acknowledging, then the BSP guards and unguards a scratch page twice.
  On QEMU `-smp 4` the command reports `YEEYEEOS_SMP_STRESS result=PASS cpus=4
  rounds=32 lock_ops=3072 pmm_ops=3072 heap_ops=3072 guard_ops=128 fail=0`;
  the shared `tlb_seq` advances 7 → 167 (32 stress barriers + 128 guard
  shootdowns), every AP receives 160 more IPIs, the BSP receives none, AP
  switches stay 0, PMM free pages return to 61,467, and the heap returns to
  0 KB in 0 blocks. `tests/stress_test.py` checks these values and that
  hardening, `percpu`, and the shell stay healthy. **Limits:** bounded,
  shell-triggered QA workload, not a continuous fuzzer; per-process page-table
  mutations are not covered by `g_vmm_lock`.
- **Kernel-task AP dispatch increment** (`sched.c`, `percpu.c`, `shell.c`,
  `kernel.h`, `ktask_test.py`, `-smp 4` test): `sched_set_ap_kernel_dispatch()`
  enables an opt-in AP scheduling path for READY kernel tasks other than the
  CPU0 shell and global idle task; the built-in kworker is the first user.
  Default off keeps normal boot, user-demo and idle behavior deterministic.
  The `ktasks` shell command enables the path while the shell keeps CPU0 busy,
  waits for three kworker dispatches on APs, disables it, and reports
  `YEEYEEOS_AP_KTASK result=PASS cpus=4 ap_dispatches=3 ap_cpus=1 owner_cpu=1
  loops_before=6 loops_after=9` plus per-AP dispatch deltas. AP1 reports
  `kernel_dispatches=3` and `switches=6`, while AP2 and AP3 report zero, all
  with zero user dispatches; idle stacks are restored, kworker returns to CPU0 after the
  path is disabled, and a later `user` demo still runs on all APs with AP
  kernel dispatches frozen. **Limits:** opt-in QA path only (off by default),
  shell/global idle stay on CPU0, kernel tasks are not preempted.
- **Synchronous call-function IPI increment** (`smp.c`, `isr.S`, `idt.c`,
  `callipi.c`, `percpu.c`, `shell.c`, `kernel.h`, `callipi_test.py`, `-smp 4`
  test): vector 50 is an IDT-installed fixed-delivery LAPIC call IPI.
  `smp_call_function_all(fn, arg)` targets every other online CPU and
  `smp_call_function_cpu(cpu_id, fn, arg)` targets one CPU (self, offline,
  out-of-range, or null callback rejected). Requests serialize under the
  IRQ-safe `g_call_lock` with a publish/release sequence, callback, and
  argument; every target runs the callback once and release-stores its
  `call_seq`; the initiator waits for all acknowledgements and panics with
  `Call IPI timeout` if a target does not answer. Callbacks run in interrupt
  context with interrupts disabled: they must be short, non-blocking, and must
  not call call-IPI APIs or wait on a lock held by the initiator. Per-CPU
  `call_ipis` counts vector 50 arrivals and `call_seq` records the last global
  call sequence delivered to that CPU; both are printed by `percpu` alongside
  the existing `ipis`/`tlb_seq` counters, and `CpuState` stays 192 bytes. The
  `callipi` QA command sends 16 broadcasts to all APs plus one single-target
  call per AP and reports `YEEYEEOS_SMP_CALLIPI result=PASS cpus=4 aps=3
  broadcasts=16 singles=3 callbacks=51 seq_delta=19 bad=0 rejected=4`; AP
  `call_ipis` are 17/17/17 and final `call_seq` deltas are 17/18/19 (single-target
  requests advance the global sequence), while CPU0 and legacy vector 48/49
  counters stay unchanged. `tests/callipi_test.py` checks 5 results on
  `-smp 4`: boot baseline, the QA marker/callback counts, exact per-AP
  call-IPI counters and sequences, frozen counters with advancing AP timers
  and a responsive shell, and a later `user` demo with healthy hardening and
  status. **Limits:** callback scope is one bounded function per request and
  runs in interrupt context; there is no cross-CPU kernel preemption, no
  asynchronous queue, and no nested call IPI.
- **0.4.0 desktop preview, pointer, window-controls, damage-rasterization, pointer-input, and pointer-depth increments** (`desktop.c`, `shell.c`,
  `keyboard.c`, `mouse.c`, `kernel.h`, `shared/yeedraw.h`, `desktop_test.py`, `boot_test.py`, `-smp 1` test): the
  `desktop` command opens a kernel-mode software compositor and keyboard-and-mouse
  window manager. It allocates a 4,096,000-byte (4 MiB) PMM-backed 32-bit pixel
  backbuffer, renders a matte black desktop with a subtle grid, a charcoal top
  bar with the YeeYee emblem and focus label, a dock with four app tiles, and
  four preview windows (YeeYee Shell, Launcher, Explorer, Settings) in dynamic
  z-order. A PS/2 mouse driver (`kernel/drivers/mouse.c`) uses the 8042
  auxiliary port on IRQ12 (IOAPIC GSI12 → vector 34 in APIC mode; PIC IRQ12 →
  vector 44 fallback), probes the IntelliMouse sample-rate sequences (200, 200,
  80 → IMEX device ID 4 with wheel plus 4th/5th side buttons; otherwise 200,
  100, 80 → IMPS device ID 3 with wheel; otherwise standard 3-byte packets),
  decodes 3-byte or 4-byte packets into an IRQ-safe 32-event queue, and logs
  `YEEYEEOS_MOUSE detected=1 protocol=imex|imps|standard`. The preview draws a 12x19 arrow
  cursor into the backbuffer and wakes on keyboard or mouse IRQs. Left clicks
  hit-test windows top-down by z-order: clicking a title bar or body focuses and
  raises that window, clicking a dock tile focuses and raises the matching
  window, and dragging a title bar moves the window inside the work area. Body
  clicks do not drag; right/middle buttons are tracked but unused. The
  window-controls increment adds three 12x12 title-bar buttons per window
  (minimize, maximize/restore, close) and a bottom-right corner resize grip.
  Minimize hides a window and leaves focus unchanged unless it owned focus,
  when focus moves to the topmost remaining visible window; close hides the
  window the same way. Clicking the dock tile of a minimized or closed window
  reopens it, focuses and raises it, and emits `YEEYEEOS_DESKTOP_OPEN`.
  Maximize fills the work area (8,42,1264,684 at 1280x800) and the same button
  restores the saved normal geometry; resizing clamps to per-kind minimum
  sizes (Shell 340x190, Launcher 240x190, Explorer 420x190, Settings 320x190)
  and the work area. Title-bar drag and WASD move are ignored while a window
  is maximized; hidden windows are skipped by hit-testing, TAB focus, and
  WASD. Dock tiles for minimized/closed windows render with a black fill, dim
  outline, and dim label. New markers are `YEEYEEOS_DESKTOP_MINIMIZE`,
  `..._MAXIMIZE`, `..._RESTORE`, `..._CLOSE`, `..._OPEN`, and `..._RESIZE`;
  the result line appends `minimizes`, `maximizes`, `restores`, `closes`,
  `opens`, and `resizes`. Damage
  rectangles are clipped, merged when they overlap or touch, capped at 32, and
  only damaged regions are copied from the backbuffer to the GOP framebuffer
  with pixel-format conversion. The damage-rasterization increment adds clip
  fields to `YeeScreen` (`yee_set_clip()`/`yee_clear_clip()`) so every shared
  draw helper (pixel, fill, rect, line, hex, emblem, text) respects a screen
  clip rectangle; the preview now sets the clip to each damage rectangle and
  re-renders the scene once per rectangle instead of redrawing the whole
  backbuffer. Focus changes also damage the Launcher window (its tiles mark the
  focused window), and cursor movement always damages the old and new arrow
  rectangles so a cursor at the resize grip cannot leave stale pixels. At exit
  the preview compares an FNV-1a checksum of the incrementally rasterized
  backbuffer with a full-scene redraw and reports `raster_pixels` and
  `rastercheck=ok|fail` at the end of the result line. The pointer-input
  increment adds mouse wheel, side-button, and cursor-acceleration handling in
  `desktop_mouse_apply()`. Wheel events scroll the topmost visible window under
  the cursor: only Explorer scrolls (a 16-row preview file list with 9 visible
  rows, `max_scroll=7`, one row per wheel notch, clamped at 0 and 7, with a
  track and gold thumb on the right); other windows report `max_scroll=0` and
  produce zero damage. Cursor acceleration groups consecutive motion events
  inside a 16-tick (160 ms) burst window from the 100 Hz `pit_ticks()` clock:
  burst events 0–1 use 1x gain, 2–3 use 2x, and 4+ use 3x on the raw deltas; a
  pause longer than the window, a wheel event, or a button change resets the
  burst, so single moves after a pause stay 1:1. The pointer-depth increment
  adds three things. (1) Selectable acceleration curves: `desktop
  accel=off|burst|linear` (default `burst`) chooses the gain curve — `burst`
  keeps 1x/1x/2x/2x/3x+, `linear` uses 1x/2x/3x+ on burst events 0, 1, 2+,
  and `off` keeps 1x for every event; the `C` key cycles `burst` → `linear` →
  `off` → `burst`, logs `YEEYEEOS_DESKTOP_ACCEL prev=... current=...
  frame=... damage_rects=... flushed_pixels=... accel_cycles=...`, resets the
  burst, and damages the Settings window when visible (its ACCEL CURVE row
  shows the active curve). (2) A generic `window_max_scroll()` helper plus a
  scrollable 16-row Settings list (16 x 21 px rows, 8 visible at the default
  height, LINE track and GOLD thumb): wheel events over Settings scroll rows
  0..8 (`max_scroll=8`) one row per notch, clamped at both ends; other windows
  without lists remain a zero-damage no-op. (3) Side-button focus history: the
  4th (back) and 5th (forward) side buttons navigate a history instead of
  stepping z-order. Each explicit focus change (TAB, keys 1-4, click, dock
  open, focus handoff) pushes the previous focused window onto a 16-entry back
  stack and clears the forward stack; back pops the previous still-visible
  window, focuses and raises it, and pushes the current focus onto the forward
  stack; forward does the reverse; a press with an empty target stack logs
  `target=none` with zero damage and no frame. Side-button presses never count
  as clicks. New markers: `YEEYEEOS_DESKTOP_WHEEL target=%s scroll=%d
  max_scroll=%d delta=%d frame=%llu damage_rects=%d flushed_pixels=%llu
  wheels=%llu scrolls=%llu`, `YEEYEEOS_DESKTOP_SIDE button=back|forward
  target=%s frame=%llu damage_rects=%d flushed_pixels=%llu sides=%llu
  hist_back=%d hist_forward=%d`, and `YEEYEEOS_DESKTOP_ACCEL prev=%s
  current=%s frame=%llu damage_rects=%d flushed_pixels=%llu accel_cycles=%llu`;
  `YEEYEEOS_DESKTOP_ENTER` appends `accel=<curve>`, `YEEYEEOS_DESKTOP_MOUSE`
  appends `raw_dx`, `raw_dy`, `gain`, and `wheel`, and the result line appends
  `wheels`, `scrolls`, `sides`, `accel_events`, `max_gain`, `curve`, and
  `accel_cycles`. TAB or keys 1-4 change focus, the top-bar hint reads
  `WHEEL LISTS  SIDES HISTORY  C ACCEL  TAB  ESC`, WASD moves the focused
  window in 16-pixel steps inside the desktop work area, and ESC exits, frees
  the backbuffer, and restores the kernel console. The final QEMU run reports a keyboard session with an initial
  full-screen raster/flush of 1,024,000 pixels in one rectangle, a TAB focus
  flush of 446,492 pixels in four rectangles, merged one-rectangle moves of
  149,732 and 151,380 pixels, and a PASS result with free pages 61,506 →
  61,506, `bad=0`, `raster_pixels=1771604`, `rastercheck=ok`,
  `wheels=0 scrolls=0 sides=0 accel_events=0 max_gain=0 curve=burst
  accel_cycles=0`; a second
  session checks the PS/2 mouse (mouse move 60x40 to (700,440) with 2 damage
  rectangles and 456 pixels, Explorer title click focusing/raising with 4
  rectangles and 593,797 pixels, title-bar drag 64x32 moving Explorer to
  (204,402) with 1 rectangle and 167,211 pixels, Settings dock click
  focusing/raising with 3 rectangles and 653,082 pixels, a body click with zero
  damage and no drag, and the final `mouse_events=21 clicks=4 drags=1` PASS
  result with `rects_total=32`, `flushed_pixels=2443543`,
  `raster_pixels=2443543`, `rastercheck=ok`, `wheels=0 scrolls=0 sides=0
  accel_events=0 max_gain=1 curve=burst accel_cycles=0`). A third session checks window
  controls: minimizing the unfocused Explorer button hides it with 2
  rectangles/224,395 pixels and dims its dock tile; a dock click reopens and
  focuses it with 4 rectangles/593,797 pixels; maximize fills (8,42,1264,684)
  with 1 rectangle/864,576 pixels and restore returns (140,370,499,265) with 1
  rectangle/864,576 pixels; closing focused Explorer moves focus to Settings
  with 4 rectangles/546,079 pixels; a dock click reopens the closed window with
  4 rectangles/546,079 pixels; a corner-grip drag shrinks Explorer to
  (140,370,459,235) with 1 merged rectangle/140,390 pixels; ESC exits with PASS
  frames=30 rects_total=61 flushed_pixels=4813792 mouse_events=37 clicks=7
  drags=0 minimizes=1 maximizes=1 restores=1 closes=1 opens=2 resizes=1
  raster_pixels=4813792 rastercheck=ok wheels=0 scrolls=0 sides=0
  accel_events=0 max_gain=1 curve=burst accel_cycles=0. A fourth session checks
  pointer depth: the cursor moves to Explorer at (300,450), eight wheel-down
  notches scroll the Explorer list from 0 to 7 (each 1 rectangle/132,235
  pixels) and the ninth clamps with zero damage, then eight wheel-up notches
  scroll back to 0 and the ninth clamps (`desktop-wheel-scroll.png`,
  `desktop-wheel-top.png`); a wheel over Settings scrolls its 16-row list
  through rows 1..8 (`max_scroll=8`, each 1 rectangle/109,940 pixels), a ninth
  notch clamps, nine wheel-up notches scroll back and clamp
  (`desktop-settings-scroll.png` shows the thumb at the bottom); keys 2/3/1
  then focus Launcher, Explorer, and Shell; QMP side back presses walk that
  history back through Explorer, Launcher, and Shell (4 rectangles each;
  593,797, 422,575, and 446,492 pixels), a fourth back with an empty back stack
  logs `target=none` with zero damage and no frame, one forward returns to
  Launcher (`sides=5 hist_back=1 hist_forward=2`), key 4 focuses Settings and
  clears the forward stack, a forward press logs `target=none` with
  `hist_forward=0`, and two back presses return to Launcher (3 rectangles/
  413,844 pixels) and Shell (4 rectangles/446,492 pixels) — eight side
  presses in total, no clicks (`desktop-side-back.png`,
  `desktop-side-forward.png`); six QMP relative-motion events of +10 inside
  one burst produce gains [1, 1, 2, 2, 3, 3] (dx 10, 10, 20, 20, 30, 30),
  and a move after a 0.4 s pause uses gain 1 again; ESC exits with `PASS
  windows=4 frames=56 moves=0 focus_changes=10 rects_total=96
  flushed_pixels=9287456 full_pixels=1024000 free_before=61506 free_after=61506
  pixcheck=ok bad=0 mouse_events=65 clicks=0 drags=0 minimizes=0 maximizes=0
  restores=0 closes=0 opens=0 resizes=0 raster_pixels=9287456 rastercheck=ok
  wheels=34 scrolls=30 sides=8 accel_events=4 max_gain=3 curve=burst
  accel_cycles=0`. A fifth session runs `desktop accel=linear`: six rapid +10
  moves report gains [1, 2, 3, 3, 3, 3] (dx 10, 20, 30, 30, 30, 30) and a move
  after a 0.4 s pause uses gain 1; `C` switches to `off`
  (`YEEYEEOS_DESKTOP_ACCEL prev=linear current=off frame=9 damage_rects=1
  flushed_pixels=109940 accel_cycles=1`), six +10 moves all use gain 1, `C`
  switches to `burst` (`prev=off current=burst frame=16 damage_rects=1
  flushed_pixels=109940 accel_cycles=2`), six +10 moves report gains [1, 1, 2,
  2, 3, 3], and ESC exits with `PASS windows=4 frames=23 moves=0
  focus_changes=0 rects_total=32 flushed_pixels=1252582 full_pixels=1024000
  free_before=61506 free_after=61506 pixcheck=ok bad=0 mouse_events=20 clicks=0
  drags=0 minimizes=0 maximizes=0 restores=0 closes=0 opens=0 resizes=0
  raster_pixels=1252582 rastercheck=ok wheels=0 scrolls=0 sides=0
  accel_events=9 max_gain=3 curve=burst accel_cycles=2`; the console is
  restored and the shell answers `echo accel alive`. Across the five sessions the rasterized area
  equals the flushed damage area and is far below one full screen per frame.
  **Limits:** preview only (static demo content; wheel scrolling affects only
  the Explorer and Settings preview lists, horizontal wheel/tilt is ignored,
  side buttons only navigate the preview's focus history over the four preview
  windows, acceleration curves apply only during the preview with no persisted
  configuration or sensitivity setting, and there is no absolute tablet, USB
  mouse/touchpad, hotplug, real applications, filesystem behind Explorer,
  user-space toolkit, GPU acceleration, or framebuffer cache attributes); each
  damage rectangle rasterizes the whole scene under one clip rectangle (no
  occlusion culling inside the rectangle or per-window clipping), and only the
  initial frame covers the full screen; closing a window keeps its dock tile
  and reopens the same static preview rather than terminating an application.

- **CPU-state hardening increment**: CPUID leaf 1/7 and 0xD checks; per-task
  XSAVE/XRSTOR areas (FXSAVE fallback) for x87, SSE, and AVX YMM state;
  CR4.OSXSAVE and XCR0 = x87|SSE|AVX when supported; SMEP and SMAP enabled when
  supported; checked `copy_from_user`/`copy_to_user` helpers with `stac`/`clac`;
  SSE and AVX preservation checks in the ring-3 demo; `YEEYEEOS_CPU_STATE`,
  `sse=ok`, and `avx=ok` serial markers. The kernel C code remains built with
  `-mno-sse -mno-mmx`. AVX-512 is not enabled.
- **Blocking console input**: `read(0, buf, len)` blocks in
  `TASK_BLOCKED_CONSOLE` until a keyboard IRQ marks the reader ready and copies
  up to 256 queued bytes with `copy_to_user`; the shell task blocks with
  `TASK_BLOCKED_CONSOLE` while waiting for input when no user task needs the CPU
  (the idle task runs `sti; hlt`). Markers include `YEEYEEOS_TASK_BLOCK`,
  `YEEYEEOS_TASK_WAKE`, `read-wait`, and `read=ok`. No read timeout,
  nonblocking mode, line editing, or signal interruption.
- **YEF host tool** (`yef/tools/yef.c`, tool version 0.1.0): creates, inspects,
  verifies, and extracts YeeYee Executable Format containers (`.yee`). The
  format and digest rules are in
  [yef/specification/YEF-1.0-draft.md](yef/specification/YEF-1.0-draft.md).
  Signatures are specified but **not yet verified**; signed images are refused
  by `yef verify`. There is no in-OS YEF loader yet.
- **Build and QA**: reproducible source build with Make, a FAT12 El Torito boot
  image inside an ISO, 48 automated QEMU/OVMF boot checks, 5 QEMU/OVMF APIC
  checks, 5 QEMU/OVMF per-CPU checks and 6 QEMU/OVMF AP startup checks (`-smp 2`), 6 QEMU/OVMF AP interrupt checks (`-smp 4`), 5 QEMU/OVMF IPI
  checks (`-smp 4`), 6 QEMU/OVMF SMP scheduler checks (`-smp 4`), 5 QEMU/OVMF
  stress checks (`-smp 4`), 5 QEMU/OVMF kernel-task AP checks (`-smp 4`), 5 QEMU/OVMF call-IPI checks (`-smp 4`),
  22 QEMU/OVMF desktop preview checks, 10 QEMU/OVMF hardening fault-injection
  checks, and 17 host YEF checks (128 QEMU checks total).

## Not built yet

Do not expect these in 0.3.0:

- Full user-space YeeYee Desktop applications, USB mouse/touchpad input,
  user-space UI toolkit, GPU acceleration, and `.yee` application loading
  (the kernel-mode desktop preview provides only a software compositor and
  keyboard-and-mouse window-manager demo with dynamic z-order, preview window
  controls, Explorer and Settings wheel scrolling, side-button focus history,
  and selectable cursor acceleration curves scoped to the preview)
- YeeYeeFS, block devices, SATA/NVMe/USB storage, partitions, installer, recovery
- KASLR/ASLR, demand paging, swap, kernel preemption, huge-page identity mappings
- Remaining multi-CPU limits, x2APIC, MSI, multi-IOAPIC routing, ACPI
  AML/DSDT/MCFG, and power management (ring-3 user tasks now run on APs via
  the shared run queue with per-CPU syscall/TSS state; AP kernel-task dispatch
  is opt-in (off by default) and runs only kworker through the `ktasks` QA
  command while shell/global idle stay on CPU0; one global scheduler lock is
  held across switches; the cross-CPU stress command is bounded and
  shell-triggered rather than continuous; vector 50 call IPIs run only bounded
  interrupt-context callbacks and there is no cross-CPU kernel preemption; and
  user-mode GS/TLS is unsupported)
- AVX-512, XSAVE compaction, or other XCR0 states (x87/SSE/AVX YMM0-15 only)
- General kernel-thread creation API (only built-in idle and kworker tasks)
- Timeouts, signals, nonblocking or line-edited input, shared memory, fd
  duplication, `open`/file-backed descriptors (close is pipe-only)
- Copy-on-write `fork`, path/argv-based `exec`, dynamic linking, in-OS YEF
  loader, or user programs with writable data/BSS
- Continuous syscall/ELF fuzzing, framebuffer cache-attribute setup, QEMU TCG
  0.3.0 verification, physical PC validation, Secure Boot
- PCI/PCIe drivers, BAR/MMIO assignment, MSI/MSI-X, USB mouse/touchpad, USB, Ethernet,
  TCP/IP, Wi-Fi, audio, GPU acceleration
- YeeYee Defender, YeeYee Bridge, YeeYee Store, update system

The kernel console is **not** YeeYee Desktop. It is a diagnostic interface; the
`desktop` command opens only the kernel-mode 0.4.0 preview described above.

## Screenshots from the automated test

| UEFI boot screen | Kernel console |
| --- | --- |
| ![UEFI boot screen](documentation/screenshots/boot-splash.png) | ![Kernel console](documentation/screenshots/kernel-console.png) |

| Interactive shell (`hw`, `sched`) | Ring-3 lifecycle/scheduler demo |
| --- | --- |
| ![Interactive shell](documentation/screenshots/kernel-shell.png) | ![Ring-3 scheduler demo](documentation/screenshots/kernel-processes.png) |

| Kernel panic path | 0.4.0 desktop preview (`desktop` command) |
| --- | --- |
| ![Kernel panic](documentation/screenshots/kernel-panic.png) | ![Desktop preview](documentation/screenshots/desktop-preview.png) |

| Desktop mouse: initial cursor | Mouse move damage |
| --- | --- |
| ![Desktop mouse initial](documentation/screenshots/desktop-mouse-initial.png) | ![Desktop mouse move](documentation/screenshots/desktop-mouse-move.png) |

| Click Explorer title (focus + raise) | Title-bar drag |
| --- | --- |
| ![Desktop mouse focus](documentation/screenshots/desktop-mouse-focus.png) | ![Desktop mouse drag](documentation/screenshots/desktop-mouse-drag.png) |

| Settings dock click |
| --- | --- |
| ![Desktop mouse dock](documentation/screenshots/desktop-mouse-dock.png) |

| Desktop controls: initial | Minimize button |
| --- | --- |
| ![Desktop controls initial](documentation/screenshots/desktop-controls-initial.png) | ![Desktop minimize](documentation/screenshots/desktop-controls-minimize.png) |

| Dock reopen minimized Explorer | Maximize button (work area) |
| --- | --- |
| ![Desktop reopen](documentation/screenshots/desktop-controls-reopen.png) | ![Desktop maximize](documentation/screenshots/desktop-controls-maximize.png) |

| Restore previous geometry | Close button (focus moves to Settings) |
| --- | --- |
| ![Desktop restore](documentation/screenshots/desktop-controls-restore.png) | ![Desktop close](documentation/screenshots/desktop-controls-close.png) |

| Dock reopen closed Explorer | Corner-grip resize |
| --- | --- |
| ![Desktop reopen closed](documentation/screenshots/desktop-controls-reopen-closed.png) | ![Desktop resize](documentation/screenshots/desktop-controls-resize.png) |

| Explorer wheel scroll (row 7) | Explorer wheel back at top |
| --- | --- |
| ![Desktop wheel scroll](documentation/screenshots/desktop-wheel-scroll.png) | ![Desktop wheel top](documentation/screenshots/desktop-wheel-top.png) |

| Side button back: focus returns to Explorer | Side button forward: focus returns to Launcher |
| --- | --- |
| ![Desktop side back](documentation/screenshots/desktop-side-back.png) | ![Desktop side forward](documentation/screenshots/desktop-side-forward.png) |

| Settings list wheel scroll (row 8) | Acceleration curve set to linear |
| --- | --- |
| ![Desktop settings scroll](documentation/screenshots/desktop-settings-scroll.png) | ![Desktop accel linear](documentation/screenshots/desktop-accel-linear.png) |

All twenty-five images are real QEMU screendumps from `tests/boot_test.py` and
`tests/desktop_test.py` (the five mouse frames come from the desktop mouse
session, the eight `desktop-controls-*` frames come from the window-controls
session, the four `desktop-wheel-*`/`desktop-side-*` frames come from the
pointer-depth session, and `desktop-settings-scroll.png`/`desktop-accel-linear.png`
come from the pointer-depth checks). They were regenerated by the clean-build
test run but were not visually inspected in this pointer-depth increment.

## Build, run, and test

On Ubuntu 24.04 or a similar Debian-based host:

```bash
sudo apt-get update
sudo apt-get install -y build-essential gcc-mingw-w64-x86-64 dosfstools mtools \
    xorriso qemu-system-x86 ovmf python3
make check-tools
make image
make test-all
make run        # interactive QEMU window with serial output in the terminal
```

Outputs:

- `build/YeeYeeOS-0.3.0-devpreview-x86_64.iso` — UEFI bootable ISO
- `build/efiboot.img` — FAT12 El Torito boot image (bootloader + kernel + config)
- `build/kernel.elf` — kernel ELF64 image (with demo flat image, child ELF, and AP trampoline embedded)
- `build/ap_trampoline.bin` — 139-byte low-memory AP startup trampoline (copied to `0x8000`)
- `build/BOOTX64.EFI` — UEFI bootloader
- `build/user/demo.elf`, `build/user/demo.bin` — ring-3 demo ELF and flat binary
- `build/user/child.elf` — static ELF64 child program loaded by `exec(1)`
- `build/yef` — host YEF packager/validator tool
- `build/test-artifacts/` — boot suite serial/QEMU logs, screenshots, JSON results
- `build/apic-artifacts/`, `build/percpu-artifacts/`, `build/smp-artifacts/`, `build/apirq-artifacts/`, `build/ipi-artifacts/`, `build/smp-sched-artifacts/`, `build/stress-artifacts/`, `build/ktask-artifacts/`, `build/callipi-artifacts/`, and `build/desktop-artifacts/` — APIC, per-CPU, AP startup, AP interrupt, IPI/TLB shootdown, SMP scheduler, stress, kernel-task AP, call-IPI, and desktop preview serial logs, screenshots, and JSON results
- `build/hardening-artifacts/` — per-case hardening serial logs and JSON results

See [documentation/BUILD.md](documentation/BUILD.md) for details and tool versions.

## Repository map

```text
boot/uefi/          Original UEFI bootloader and its minimal UEFI ABI header
boot/boot.cfg       Bootloader configuration
shared/             BootInfo and syscall contracts, drawing helpers, formatter, font
kernel/arch/x86_64/ Entry assembly, GDT/TSS (per-AP TSS/IST1), CPUID/XSAVE/AVX/FXSAVE/SMEP/SMAP, stack canary seed, uaccess, AP trampoline and INIT/SIPI startup
kernel/core/        Kernel main, log ring, panic, canary, spinlocks, stress self-test, per-CPU state, hardening, desktop compositor/window-manager preview, string runtime, UI, shell
kernel/memory/      VMM, user address spaces, ELF64 loader, physical allocator, kernel heap
kernel/ipc/         Pipes and keyed message queues
kernel/interrupts/  IDT and PIC dispatch
kernel/scheduler/   Tasks, priority+aging scheduler, idle/kworker, wait states, fork/exec/wait/brk, context switch asm
kernel/syscalls/    SYSCALL entry/exit and 16-call dispatcher
kernel/drivers/     Serial, framebuffer, PIT, PS/2 keyboard, PS/2 mouse, read-only PCI inventory
user/               Ring-3 demo, static ELF64 child, linker script, minimal SDK header
yef/specification/  YEF 1.0-draft binary format specification
yef/tools/          YEF create / inspect / verify / extract host tool
tests/              Automated QEMU+OVMF boot/process, APIC, per-CPU, AP startup, AP interrupt, IPI/TLB, SMP scheduler, stress, kernel-task AP, call-IPI, desktop preview/PS/2 mouse/window controls, hardening fault-injection, and YEF tests
scripts/            QEMU launcher and toolchain check
documentation/      Architecture, build, syscalls, security, licensing, hardware
PROJECT_STATUS.md   Evidence-based status, limitations, and next milestone
```

## Documentation

- [Architecture](documentation/ARCHITECTURE.md)
- [Build guide](documentation/BUILD.md)
- [System call interface](documentation/SYSCALLS.md)
- [Project status](PROJECT_STATUS.md)
- [YEF 1.0-draft specification](yef/specification/YEF-1.0-draft.md)
- [Security model and gaps](documentation/SECURITY.md)
- [Hardware compatibility database](documentation/HARDWARE_COMPATIBILITY.md)
- [Roadmap](documentation/ROADMAP.md)
- [Licensing](documentation/LICENSING.md) and [third-party inventory](THIRD_PARTY.md)

## Related product: YeeYee AI

YeeYee AI 0.2.0 is a separate product in [YeeYeeAI/](YeeYeeAI/README.md). It
runs as a local user-space process on the development host today; it is **not**
yet a YeeYeeOS kernel service and has no OS control. Local inference stays the
default; an OpenAI-compatible cloud provider is used only when explicitly
enabled with an environment key (stub-tested, not live-tested). Its default
local cache is `YeeYeeAI/.cache/` (git-ignored) and its own license is
[YeeYeeAI/LICENSE](YeeYeeAI/LICENSE). YeeYeeOS provides a read-only PCI/hardware
inventory foundation (`hw` command and `YEEYEEOS_HW_*` serial markers) that a
future AutoPilot integration can use.

## License and ownership

Original YeeYeeOS code and documentation are proprietary. See [LICENSE](LICENSE)
and [documentation/LICENSING.md](documentation/LICENSING.md). YeeYee AI code has
its own proprietary license at [YeeYeeAI/LICENSE](YeeYeeAI/LICENSE). The bundled
8x8 bitmap font is public domain and is listed in
[THIRD_PARTY.md](THIRD_PARTY.md), together with YeeYee AI's runtime/model
notices. YeeYeeOS does not include Linux, Windows NT, or XNU kernel code.

**YEEYEEOS — BUILT DIFFERENT. BUILT INDEPENDENT. BUILT TO LAST.**
