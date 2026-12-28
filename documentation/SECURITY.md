# YeeYeeOS 0.3.0 Security Model and Verification Limits

Status date: 2026-12-28. This file states what the kernel enforces, what the
tests actually exercise, and what remains unverified. It is not a claim that
YeeYeeOS is secure against a determined attacker.

## Trust model

- Ring-3 user processes are untrusted. Syscall arguments, user pointers, lengths,
  file descriptors, ELF images passed to `exec`, and `waitpid` status pointers are
  validated by the kernel.
- Kernel code, the bootloader, and the embedded user demo/child images are
  trusted. The bootloader is unsigned; Secure Boot is not supported.
- Single-user, multi-CPU-scheduling preview. There is no login, user account,
  permission system, MAC, or sandbox beyond ring-3 page protections and syscall
  checks. INIT/SIPI AP startup exists; each AP runs its own LAPIC timer, handles
  vector 48 TLB shootdown IPIs, and pulls READY ring-3 user tasks from the
  shared run queue. Each AP calibrates its own LAPIC timer against the 100 Hz
  system tick and reports the result in `percpu`. Shell and the global idle
  task stay on CPU0, which also owns the system tick, keyboard, and PS/2 mouse IRQ; the opt-in
  `sched_set_ap_kernel_dispatch()` path (`ktasks` QA command/suite) also lets
  APs run kworker while enabled (off by default).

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
  the child; `exec` resets it. `cpu_enable_ap_features()` applies the same
  CR0/CR4/XCR0/EFER feature settings on every AP and `syscall_init()` loads
  SYSCALL MSRs there. Kernel C code is compiled `-mno-sse -mno-mmx`.
- **Stack canary:** kernel compiled with `-fstack-protector-strong` and
  `-mstack-protector-guard=global`. `arch.S` seeds `__stack_chk_guard` with RDTSC
  mixed with a constant before the first C frame. `__stack_chk_fail` logs
  `YEEYEEOS_STACK_GUARD_FAIL` and panics. The canary runtime file is compiled
  without stack-protector instrumentation. A fault-injection probe overflows a
  local 16-byte buffer and confirms `__stack_chk_fail` panics.
- **SMP and AP startup (multi-CPU scheduling with per-CPU syscall/TSS state):**
  test-and-set spinlocks with owner diagnostics and IRQ-safe variants protect
  the 100 Hz tick counter (`g_tick_lock`), the shared scheduler/task/fd/IPC/
  keyboard/console state (`g_sched_lock`), serial and log output, the PMM
  bitmap/quotes, the kernel heap, the pipe/message pools, the IPI/TLB request
  path (`g_ipi_lock`), the shared identity-map mutators (`g_vmm_lock`), the
  stress worker counter (`g_stress_lock`), and the PS/2 mouse event queue
  (`g_mouse_lock`); lock order is `g_vmm_lock` →
  `g_ipi_lock` → `g_stress_lock`/`g_pmm_lock`/`g_kheap_lock`; boot probes
  observe real timer-IRQ and cross-CPU contention.
  Per-CPU state is anchored through `IA32_GS_BASE` with a `%gs:0` self pointer
  (192 bytes of fields, 192-byte stride, 64-byte aligned): per-CPU IRQ,
  context-switch, timer-tick, vector 48 IPI-count, TLB-acknowledgement,
  user-dispatch, last-PID, kernel-dispatch, last-kernel-slot, vector 49
  reschedule-IPI, reschedule-wake, and
  LAPIC timer calibration fields (`timer_per_tick`, `timer_calib_counts`,
  `timer_calib_ticks`, `timer_calib_ok`), the AP idle-wait flag, current task
  slot, syscall kernel-stack top and temporary user RSP at offsets 16/24 (read
  by `syscall_entry.S` through `%gs`), and the loaded TSS selector (`-smp 2`
  and `-smp 4` see all present CPUs online). The BSP copies a 139-byte trampoline to reserved low page `0x8000`,
  maps it RX (read-only; no writable alias), stores parameters and a temp GDT in
  RW/NX page `0x9000`, and sends LAPIC INIT + SIPI to each offline MADT AP. Each
  AP gets 4 stack pages plus an unmapped guard page and an 8 KiB per-AP
  GDT/TSS/IST1 region (4 KiB unmapped guard plus 4 KiB IST1 stack), enters long
  mode, applies CPU features, loads the shared IDT, its own GDT and 64-bit TSS
  (`ltr 0x28`), confirms LAPIC ID equals CPUID, calibrates its own LAPIC timer
  with a one-shot count over 10 system ticks (using the lock-free
  `pit_ticks_peek()`), computes and validates its own counts-per-tick rate, and
  starts its periodic vector 32 timer at that rate (the result is logged as
  `YEEYEEOS_AP_CALIBRATION` and recorded in its per-CPU slot); it then loads
  SYSCALL MSRs, verifies its CPUID APIC ID and `%gs:0` self pointer, marks its
  own slot online, and enters `sched_ap_start()`: it idles in `sti; hlt` when no
  READY eligible task exists and pulls ring-3 tasks (and AP-eligible kernel
  tasks such as kworker while opt-in AP kernel dispatch is enabled) from the
  shared run queue.
  Vector 32 on every CPU increments that CPU's counters, sends its LAPIC EOI,
  and calls `sched_timer_irq(regs)`; only CPU0 advances the system tick, wakes
  sleepers, and ages waiters, while an AP timer can preempt its current ring-3
  task at slice end. Every context switch updates that CPU's TSS RSP0 and
  syscall stack top to the target task's kernel stack. Vector 48 is a
  fixed-delivery LAPIC IPI used for TLB shootdowns (after shared kernel
  guard-page changes), the cross-CPU spinlock probe, and the bounded stress
  command. Shared identity-map mutators (`vmm_guard_page`, `vmm_unguard_page`,
  `vmm_make_identity_rx`, `vmm_harden_kernel_image`) take the IRQ-safe
  `g_vmm_lock`; guard and unguard hold it across the PTE change and vector 48
  shootdown. Any CPU can initiate a shootdown, CPUs waiting for the IPI lock
  keep interrupts enabled so they can answer, each handler runs `invlpg`,
  records the request sequence, runs `smp_stress_worker()` when the request
  carries stress iterations, increments its own IPI count, and sends EOI.
  Vector 49 is a fire-and-forget reschedule
  IPI sent under the scheduler lock to idle APs when a user task (or kworker
  with opt-in AP kernel dispatch enabled) becomes READY; its handler takes no
  locks, increments per-CPU reschedule counters,
  and sends EOI, so it can only wake the idle loop and cannot preempt a running
  task. Vector 50 is a synchronous call-function IPI: `smp_call_function_all()`
  and `smp_call_function_cpu()` serialize requests under `g_call_lock`, publish
  a callback/argument and release sequence, send vector 50, and wait for
  per-CPU `call_seq` acknowledgements (timeout panics with `Call IPI timeout`).
  The handler increments `call_ipis`, runs the callback once for a newer
  sequence, release-stores `call_seq`, and sends EOI. Callbacks run in
  interrupt context with interrupts disabled and must be short, non-blocking,
  and must not call call-IPI APIs or wait on locks held by the initiator;
  `callipi` and `tests/callipi_test.py` verify 16 broadcasts, single-target
  calls, rejected invalid requests, exact per-AP sequences, frozen idle
  counters, and a later user demo. A boot IPI barrier
  (`YEEYEEOS_SMP_IPI_SELFTEST`), a real cross-CPU contention probe
  (`YEEYEEOS_SPINLOCK_XCPU_CONTENTION`), the `-smp 4` scheduler suite, the
  `ktasks` command/kernel-task AP suite, and the `stress` command/suite verify
  AP task execution (including opt-in kworker kernel-task dispatch), per-CPU
  syscall stacks, and SMP locking. The `stress` command runs 32 rounds of 24 worker iterations per
  online CPU through vector 48 (shared spinlock increment, PMM page
  allocate/write/verify/free, 64-byte heap allocate/write/verify/free) with two
  guard/unguard cycles per round; on `-smp 4` it reports 3,072 lock/PMM/heap
  operations, 128 guard operations, zero failures, `tlb_seq` 7 → 167, AP IPI
  deltas +160 each, and PMM/heap back at baseline. The kernel reserves GS base
  in ring 0 and ring 3; user-mode GS/TLS is unsupported. Limits: one global
  scheduler lock is held across context switches; AP kernel dispatch is opt-in
  and kworker-only (shell/global idle stay CPU0); vector 49 reschedule IPIs
  wake idle APs but do not preempt running tasks; vector 50 call IPIs run
  bounded interrupt-context callbacks and cannot sleep or nest; there is no
  cross-CPU kernel preemption; the stress
  command is bounded and shell-triggered, not a continuous fuzzer; and
  `g_vmm_lock` covers only shared identity-map mutators, not per-process
  page-table mutations.
- **Desktop input and PS/2 mouse:** the PS/2 mouse IRQ12 handler validates
  packet alignment (sync bit in byte 0; 4-byte packets when the boot probe
  negotiated IntelliMouse IMEX (wheel + side buttons, ID 4) or IMPS (wheel
  only, ID 3), else 3-byte standard packets), drops overflow packets (X/Y
  overflow bits), masks unused button bits, decodes the signed wheel nibble
  (low nibble of byte 3, sign-extended; IE4.0 6-bit range handled), maps side
  buttons to bits 8/16, and writes only into a fixed 32-entry queue protected
  by the IRQ-safe `g_mouse_lock`; queue overflow drops new events. Shell
  commands ignore mouse events, and the desktop preview flushes stale events at
  entry and exit. Mouse input is kernel-internal hardware input:
  window/dock hit-testing, cursor/window clamping, acceleration curves, wheel
  scroll bounds, and focus-history stacks are bounded by screen/work-area
  coordinates, window counts, and 16-entry stack limits, with no user pointers
  or syscall surface. Left clicks
  hit-test topmost visible windows: title-bar/body clicks focus and raise,
  dock-tile clicks focus/raise visible windows and reopen minimized/closed
  ones, title-bar drags move windows, title-bar button clicks (minimize,
  maximize/restore, close) change only preview window state, and a bottom-right
  grip drag resizes the window clamped to the work area and per-kind minimum
  sizes; right/middle buttons only set marker bits and trigger no action.
  Minimize and close hide only the preview window (no process or task is
  terminated) and hand focus to the topmost remaining visible window; hidden
  windows are skipped by hit-testing, TAB focus, WASD, and focus history.
  Wheel input applies only to the topmost visible window under the cursor: the
  static Explorer list clamps its row offset to 0..7 and the static Settings
  list clamps its row offset to 0..8, each redrawing one damage rectangle,
  while windows without lists report `max_scroll=0` and produce no damage;
  horizontal scroll is ignored. Side-button presses navigate 16-entry
  back/forward focus-history stacks over visible preview windows: new explicit
  focus clears the forward stack, an empty stack is a zero-damage no-op, and
  side presses never count as clicks. Motion bursts use the raw relative delta
  with the selected acceleration curve (`burst` 1x/1x/2x/2x/3x+, `linear`
  1x/2x/3x+, `off` always 1x from `desktop accel=...`, default `burst`; `C`
  cycles the curve inside the preview) inside a 160 ms tick window and reset on
  pause, wheel, or button change.
  **Limits:** the driver assumes the QEMU-compatible 8042 auxiliary port and
  the IntelliMouse probe sequence; a device without wheel/side support falls
  back to 3-byte packets (not exercised in QEMU); PIC fallback is implemented
  but not tested; acceleration curves apply only during the preview with no
  persisted sensitivity or per-axis curve; wheel scrolling only affects the
  static Explorer and Settings lists; side buttons only navigate the preview
  focus history; there is no absolute tablet, USB pointer device, or hotplug.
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
  IST1 guard. `g_sched_lock` protects the task table, descriptor tables, IPC
  blocking state, keyboard queue, console waits, and context switches; spawn
  and fork reserve a slot/PID under the lock and do PMM/VMM/guard work outside
  it, and reaping detaches zombies under the lock and tears down outside it.
  Leaf locks protect serial, log, PMM, heap, and IPC data; context switches
  release the scheduler lock on the next task's entry path. User faults kill
  the faulting task only; RX write and NX execution are tested. Limits: the
  scheduler lock serializes scheduling and blocking syscalls across CPUs; AP
  kernel dispatch is opt-in and kworker-only (shell/global idle stay CPU0);
  there is no cross-CPU kernel preemption.
- **QA coverage:** 48 QEMU boot checks, 5 QEMU APIC checks, 5 QEMU per-CPU
  checks (`-smp 2`), 6 QEMU AP startup checks (`-smp 2`), 6 QEMU AP interrupt
  checks (`-smp 4`), 5 QEMU IPI checks (`-smp 4`), 6 QEMU SMP scheduler checks
  (`-smp 4`), 5 QEMU stress checks (`-smp 4`), 5 QEMU kernel-task AP checks
  (`-smp 4`), 5 QEMU call-IPI checks (`-smp 4`), 22 QEMU desktop preview checks
  (`-smp 1`), and 10 QEMU hardening checks (128 QEMU checks total). The boot suite covers malformed ELF headers, priority aging, negative
  pointer/call/fd checks, `brk` rejection, user fault isolation, the
  spinlock/per-CPU self-tests, the single-CPU SMP self-test and single-CPU
  IPI/XCPU skip markers, and the UD2 panic path. The APIC suite checks MADT
  parsing, active LAPIC/IOAPIC routing (keyboard GSI1 → vector 33 and PS/2 mouse
  GSI12 → vector 34), keyboard input through the IOAPIC, and timer ticks at
  100 Hz. The per-CPU suite checks boot self-tests, timer-IRQ
  lock contention, both MADT CPU slots online with own stacks/TSS/IST1, GS
  stability, BSP and AP timer IRQ progress with AP switches=0, the IPI barrier
  and cross-CPU contention markers, and the `status` CPU-slot line. The AP
  startup suite checks the low trampoline markers, guarded AP stack and
  `online_by=ap` slot state, per-AP TSS/IST1, per-AP timer calibration
  (`YEEYEEOS_AP_CALIBRATION`, matching `per_tick` in `AP_ONLINE`/`AP_TIMER`
  and `percpu`, within 10% of the BSP rate and `counts / ticks == per_tick`),
  the per-AP LAPIC timer (`YEEYEEOS_AP_TIMER`), IPI/XCPU markers, and `status`.
  The AP interrupt suite boots four CPUs, checks per-AP TSS/IST1 (`tss=0x28`,
  distinct IST1 stacks, unmapped guards), per-AP calibration markers and
  `percpu` calibration fields, per-AP timer tick rates, zero AP context switches
  with BSP scheduler switches, `hardening` reporting `ap_ist1=unmapped`, and
  `status`.
  The IPI suite boots four CPUs, checks the boot IPI barrier and cross-CPU
  spinlock contention markers, per-AP IPI counts and shared TLB sequence,
  runs the ring-3 user demo with all APs online and verifies that 14 TLB
  shootdowns advance the shared sequence to 21 and deliver 42 IPIs in total
  (AP deltas +12/+14/+14, BSP +2), and that during idle AP context switches
  (frozen at 6/2/7), AP IPI counts (frozen at 19/19/17), and stacks stay fixed
  while AP timer IRQs advance; it also checks `hardening` and `status`. The SMP scheduler suite
  boots four CPUs, checks zero AP switches/dispatches and zero reschedule
  counters at baseline, runs the ring-3 demo and verifies the blocking pipe
  read, faults, SSE/AVX, and all demo markers, checks that APs dispatch user
  tasks (`user_dispatches=3/1/4`, `switches=6/2/7`, last PIDs 5/2/1), that idle
  APs receive vector 49 reschedule IPIs that wake them from idle wait
  (`resched_ipis`/`resched_wakes` 7/1/4, BSP 0), that APs return to idle stacks
  with TSS `0x28` and unmapped guards, and that during idle AP
  switches/dispatches, IPIs, and reschedule counters freeze while AP timer ticks
  and BSP switching advance and the shell responds. The stress suite boots four
  CPUs, checks the baseline (`tlb_seq=7`, AP IPIs 7/5/3, zero AP switches), runs
  `stress` and verifies `lock_ops=3072`, `pmm_ops=3072`, `heap_ops=3072`,
  `guard_ops=128`, `fail=0`, `tlb_seq` 7 → 167, AP IPI deltas +160 each, BSP
  delta 0, AP switches 0, stable stacks/TSS/IST1 guards, unchanged PMM free
  pages (61,467) and heap (0 KB, 0 blocks), and healthy `hardening`, `percpu`,
  and shell commands. The kernel-task AP suite boots four CPUs, checks that AP
  kernel/user dispatch counters start at zero, runs `ktasks` and verifies
  `ap_dispatches=3 ap_cpus=1 owner_cpu=1 loops_before=6 loops_after=9`, AP
  kernel dispatches `[3,0,0]` with switches `[6,0,0]`, zero user dispatch
  deltas, frozen AP counters after disable, kworker back on CPU0, and that a
  later `user` demo runs on all APs with AP kernel dispatches frozen. The
  call-IPI suite boots four CPUs, checks zero call-IPI counters and clean
  legacy IPI state at baseline, runs `callipi` and verifies `result=PASS`,
  broadcasts=16, singles=3, callbacks=51, seq_delta=19, bad=0, rejected=4,
  AP `call_ipis` 17/17/17 and final `call_seq` deltas 17/18/19 with CPU0 and
  legacy counters unchanged, frozen call/legacy counters at idle with advancing
  AP timers and a responsive shell, and a later user demo with healthy
  hardening/status. The desktop preview suite boots one CPU, runs five `desktop` sessions
  in one boot (keyboard, PS/2 mouse, window controls, pointer depth, and
  acceleration curves), and
  verifies 22 checks. Every session result ends with `raster_pixels` and
  `rastercheck` (plus the pointer-input counters `wheels`, `scrolls`, `sides`,
  `accel_events`, and `max_gain`; the result also reports `curve` and
  `accel_cycles`):
  the compositor clips each damage rectangle and re-renders only those
  rectangles, and at exit an FNV-1a checksum of the incrementally rasterized
  backbuffer must match a full-scene redraw. The twenty-second check confirms
  `raster_pixels == flushed_pixels < frames * 1,024,000` and `rastercheck=ok`
  in all five sessions. The keyboard session checks entry, four preview
  windows, the 4,096,000-byte PMM backbuffer at `0xadf000`, the initial
  full-screen rasterization and flush (1 rectangle, 1,024,000 pixels, the only
  frame that covers the whole screen), TAB focus damage (4 rectangles,
  446,492 pixels), merged D/S move rectangles (149,732/151,380 pixels),
  backbuffer/framebuffer sample-pixel checks, freed backbuffer pages (61,506 →
  61,506), `bad=0`, mouse_events=0, `raster_pixels=1771604`, `rastercheck=ok`,
  `wheels=0 scrolls=0 sides=0 accel_events=0 max_gain=0`, restored console,
  and palette pixels in the screendump. The mouse session checks that the PS/2 mouse is ready, the
  initial cursor at (640,400) with white fill/black tip, a 60x40 move to
  (700,440) with 2 damage rectangles/456 pixels and restored old pixels, an
  Explorer title click at (300,385) focusing shell→explorer and raising with 4
  rectangles/593,797 pixels (including the Launcher focus highlight) plus
  title-bar colour changes, a 64x32 title-bar
  drag to (204,402) with 1 rectangle/167,211 pixels and restored old body
  pixels, a Settings dock click at (862,764) focusing explorer→settings with 3
  rectangles/653,082 pixels, a body click at (800,560) with zero damage and no
  drag, the final `mouse_events=21 clicks=4 drags=1 raster_pixels=2443543
  rastercheck=ok wheels=0 scrolls=0 sides=0 accel_events=0 max_gain=1` PASS
  result, freed
  backbuffer pages (61,506 → 61,506), `bad=0`, restored console, and the five
  mouse screendumps. The window-controls session checks the Explorer minimize
  button hiding the unfocused window with 2 rectangles/224,395 pixels, focus
  staying shell, and a dimmed dock tile; a dock click reopening/focusing it
  with 4 rectangles/593,797 pixels; maximize to (8,42,1264,684) and restore to
  (140,370,499,265), each with 1 rectangle/864,576 pixels; close moving focus
  explorer→settings with 4 rectangles/546,079 pixels; dock reopen of the closed
  window with 4 rectangles/546,079 pixels; a corner-grip press with zero
  damage and a (-40,-30) drag resizing Explorer to (140,370,459,235) with 1
  merged rectangle/140,390 pixels (the cursor footprint is included); the
  final PASS with frames=30, rects_total=61, flushed_pixels=4813792,
  raster_pixels=4813792, rastercheck=ok, mouse_events=37, clicks=7, drags=0,
  minimizes=1, maximizes=1, restores=1, closes=1, opens=2, resizes=1,
  wheels=0 scrolls=0 sides=0 accel_events=0 max_gain=1; freed
  backbuffer pages, restored console, and the eight window-control
  screendumps. The pointer-depth session boots with the mouse in IMEX mode
  (`YEEYEEOS_MOUSE detected=1 protocol=imex`) and `accel=burst`; it moves the
  cursor to Explorer and checks that eight wheel-down notches scroll rows 1
  through 7 with one rectangle/132,235 pixels each and a ninth notch clamps at
  row 7 with zero damage, eight wheel-up notches scroll back and a ninth clamps
  at row 0, and wheel turns over Settings scroll its 16-row list to rows 1..8
  (`max_scroll=8`, one rectangle/109,940 pixels each) with zero-damage clamps
  on the ninth notch in each direction; keys 2/3/1 focus Launcher, Explorer,
  and Shell, and QMP side-button presses walk that history back through
  Explorer, Launcher, and Shell (4 rectangles each; 593,797, 422,575, 446,492
  pixels), a fourth back with an empty back stack is a zero-damage
  `target=none`, one forward returns to Launcher, a new focus change (key 4 →
  Settings, 3 rectangles/413,844 pixels) clears the forward stack (forward is
  `target=none`), and two back presses return to Launcher (3
  rectangles/413,844 pixels) and Shell (4 rectangles/446,492 pixels), with
  zero clicks; a six-event QMP +10 motion burst reports gains [1, 1, 2, 2, 3,
  3] and dx [10, 10, 20, 20, 30, 30] before a 0.4 s pause resets the gain to 1.
  The final PASS has frames=56, moves=0, focus_changes=10, rects_total=96,
  flushed_pixels=9287456, raster_pixels=9287456, rastercheck=ok,
  mouse_events=65, clicks=0, drags=0, wheels=34, scrolls=30, sides=8,
  accel_events=4, max_gain=3, curve=burst, accel_cycles=0; freed backbuffer
  pages (61,506 → 61,506), restored console, and the four wheel/side
  screendumps. The acceleration-curve session runs `desktop accel=linear`
  (ENTER reports `accel=linear`), checks six rapid +10 moves with gains [1, 2,
  3, 3, 3, 3] and dx [10, 20, 30, 30, 30, 30] before a 0.4 s pause resets gain
  to 1, presses `C` to switch to `off` (`YEEYEEOS_DESKTOP_ACCEL prev=linear
  current=off frame=9 damage_rects=1 flushed_pixels=109940 accel_cycles=1`) and
  checks six +10 moves stay at 1x, presses `C` to switch to `burst` (`prev=off
  current=burst frame=16 damage_rects=1 flushed_pixels=109940 accel_cycles=2`)
  and checks gains [1, 1, 2, 2, 3, 3] before a paused move uses gain 1; the
  final PASS has frames=23, rects_total=32, flushed_pixels=1252582,
  raster_pixels=1252582, rastercheck=ok, mouse_events=20, clicks=0, drags=0,
  wheels=0, scrolls=0, sides=0, accel_events=9, max_gain=3, curve=burst,
  accel_cycles=2; freed backbuffer pages (61,506 → 61,506), restored console,
  and the two pointer-depth screendumps (`desktop-settings-scroll.png`,
  `desktop-accel-linear.png`).
  The hardening
  suite checks `hardening` status and injects faults on the shell
  stack guard, IST1 guard, allocated user kernel-stack guard, RX text write, R/NX
  rodata write, RW/NX data execute, and a real stack-canary overflow. See
  [test-evidence/boot-test-results.json](test-evidence/boot-test-results.json),
  [test-evidence/apic-test-results.json](test-evidence/apic-test-results.json),
  [test-evidence/percpu-test-results.json](test-evidence/percpu-test-results.json),
  [test-evidence/smp-test-results.json](test-evidence/smp-test-results.json),
  [test-evidence/apirq-test-results.json](test-evidence/apirq-test-results.json),
  [test-evidence/ipi-test-results.json](test-evidence/ipi-test-results.json),
  [test-evidence/smp-sched-test-results.json](test-evidence/smp-sched-test-results.json),
  [test-evidence/stress-test-results.json](test-evidence/stress-test-results.json),
  [test-evidence/ktask-test-results.json](test-evidence/ktask-test-results.json),
  [test-evidence/callipi-test-results.json](test-evidence/callipi-test-results.json),
  [test-evidence/desktop-test-results.json](test-evidence/desktop-test-results.json),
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
- **Multi-CPU scheduling exists with bounded cross-CPU safety.** INIT/SIPI
  startup brings three APs online on QEMU `-smp 4` and one AP on `-smp 2`; each
  AP enters long mode, applies CPU features, loads its own GDT/TSS (`ltr 0x28`)
  with a guarded IST1 stack and the shared IDT, loads SYSCALL MSRs, verifies
  APIC ID/GS, calibrates its own LAPIC timer against the 100 Hz system tick,
  starts its periodic timer at that rate, marks its slot online, and enters
  `sched_ap_start()`, which pulls READY ring-3 user tasks from the shared run
  queue and idles in `sti; hlt` when none is ready. Ring-3 tasks run on APs
  with per-CPU TSS RSP0, syscall stacks, and FPU state, and an AP timer can
  preempt its task at slice end. Shell and the global idle task remain on CPU0,
  which also owns the system tick, sleeper wakeups, aging, and keyboard; the
  opt-in `sched_set_ap_kernel_dispatch()` path (`ktasks`) lets APs also run
  READY non-shell kernel tasks such as kworker while enabled (off by default,
  kworker only). Vector 49 reschedule IPIs wake idle APs when user work (or
  kworker with AP kernel dispatch enabled) becomes READY (the handler takes no
  locks and does not preempt running tasks). Vector 50 call IPIs run bounded
  interrupt-context callbacks (short, non-blocking, no nested call IPI), and
  there is no cross-CPU kernel preemption. One global
  scheduler lock (`g_sched_lock`) is held across context switches, with leaf
  spinlocks for serial, log, PMM, heap, IPC pools, IPIs, and shared identity-map
  mutators (`g_vmm_lock`, lock order `g_vmm_lock` → `g_ipi_lock` →
  `g_stress_lock`/`g_pmm_lock`/`g_kheap_lock`); the bounded `stress`
  command/suite covers shared identity-map lock/unguard, PMM, heap, and IPI
  paths, but continuous cross-CPU stress/fuzzing, cross-CPU stress of
  per-process page-table mutations, and AP exception/double-fault fault
  injection are not covered. Up to 16 slots are modeled, and only QEMU `-smp 2` and `-smp 4` were
  tested. AP startup needs APIC mode, and x2APIC/MSI are absent. Each AP
  calibrates its LAPIC timer against the shared 100 Hz system tick, not against
  a per-AP PIT; boot-time calibration tolerates small rate differences but was
  not stress-tested under host load or long uptime. The kernel
  reserves GS base in ring 0 and ring 3 and has no `swapgs`; user-mode GS/TLS
  is unsupported. The PIC/PIT fallback path is kept, but it was not exercised
  on the tested host.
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
   tables, per-AP calibrated LAPIC timer idle loops (up to 4 CPUs online on
   QEMU `-smp 4`), vector 48 IPI/TLB shootdown, and a boot-time cross-CPU spinlock
   contention probe, per-CPU syscall/TSS state, multi-CPU scheduling of
   ring-3 tasks on APs, vector 49 reschedule IPIs that wake idle APs on new
   user work, and fault-injection tests for guard writes, W^X violations, and a
   real stack-canary overflow, shared identity-map lock coverage (`g_vmm_lock`),
   and the bounded cross-CPU `stress` command/suite, plus an opt-in
   kernel-task AP path (`sched_set_ap_kernel_dispatch()`, `ktasks` suite) where
   APs run kworker, plus vector 50 synchronous call-function IPIs with the
   `callipi` suite. Default-on kernel-task AP dispatch beyond that QA path,
   cross-CPU kernel preemption, and continuous cross-CPU stress/fuzzing are
   still absent; call IPIs are limited to bounded interrupt-context callbacks.
2. **Next:** fault-injection tests for allocation rollback paths; malformed ELF
   corpus/fuzzer; KASLR study/PIC work; huge-page identity-map optimization.
3. **Platform:** INIT/SIPI AP startup, per-AP TSS/IST1, per-AP timer
   calibration and LAPIC timer/idle loops, vector 48/49/50 IPIs (TLB shootdown,
   lock probing, idle reschedule, synchronous call function), a cross-CPU
   spinlock contention probe, and multi-CPU scheduling of ring-3 tasks are done
   on QEMU `-smp 2` and `-smp 4`; shared identity-map lock coverage
   (`g_vmm_lock`) and a bounded cross-CPU stress command/suite, an opt-in
   `ktasks` path that runs kworker kernel tasks on APs, and the `callipi`
   call-function QA command/suite are also done; next come continuous/fault-injection
   stress and per-process page-table coverage, default-on kernel-task AP
   dispatch with load balancing, x2APIC/MSI, and ACPI AML/MCFG;
   then evaluate cross-CPU kernel preemption.
4. **IPC/lifecycle:** COW fork, signals, timeouts, shared memory with explicit
   ownership, fd duplication, path-based `exec` with validated filesystem.
5. **0.5.0 product security:** YeeYee Defender, updates/signing, permissions as
   listed in [ROADMAP.md](ROADMAP.md).
