# YeeYeeOS Development Roadmap

Version numbers reflect actual progress, not planned features. The current
release is **0.3.0 Developer Preview** (2026-12-28). Previous releases were
0.2.0 (ring-3, syscalls, scheduler) and 0.1.0 (bootable foundation).

| Phase | Target version | Scope | Current status (0.3.0) |
| --- | --- | --- | --- |
| 1. Bootable foundation | 0.1.0 | Repo, toolchain, UEFI loader, kernel entry, framebuffer, diagnostics, QEMU/OVMF image | **Done in QEMU/OVMF.** Secure Boot and physical hardware not done. |
| 2. Kernel | 0.2.0–0.3.0 | Virtual memory hardening, interrupts/APIC, scheduler, threads, processes, syscalls, IPC | **Substantially implemented; partial.** 0.3.0 adds priority scheduling with aging, idle + kworker threads, sleep/wait states, `fork`/`exec`/`waitpid`, strict ELF64 loader, per-task fds, pipes, message queues, `brk`, 16 syscalls, a compiler stack canary, kernel stack/IST guard pages, kernel W^X, ACPI MADT parsing, a calibrated 100 Hz LAPIC timer, IOAPIC keyboard and PS/2 mouse routing with PIC/PIT fallback, spinlocks, GS-based per-CPU state with MADT CPU slots, INIT/SIPI AP startup with a low-memory trampoline, per-AP GDT/TSS/IST1 tables, per-AP LAPIC timers calibrated on each AP against the 100 Hz system tick, vector 48 IPI/TLB shootdown, a cross-CPU spinlock contention probe, multi-CPU scheduling where APs pull and run READY ring-3 user tasks with per-CPU syscall/TSS state, vector 49 reschedule IPIs that wake idle APs, vector 50 synchronous call-function IPIs with the `callipi` QA command, shared identity-map lock coverage (`g_vmm_lock`), a bounded cross-CPU `stress` command/suite, an opt-in AP kernel-task dispatch path (`sched_set_ap_kernel_dispatch()`) with the `ktasks` QA command that runs kworker on APs, and fault-injection tests (48/48 boot + 5/5 APIC + 5/5 per-CPU + 6/6 AP startup + 6/6 AP interrupt (`-smp 4`) + 5/5 IPI (`-smp 4`) + 6/6 SMP scheduler (`-smp 4`) + 5/5 stress (`-smp 4`) + 5/5 kernel-task AP (`-smp 4`) + 5/5 call-IPI (`-smp 4`) + 22/22 desktop preview + 10/10 hardening QEMU checks = 128). **Still missing:** default-on kernel-task AP dispatch beyond opt-in kworker (shell/global idle stay CPU0), cross-CPU kernel preemption, continuous stress/fuzzing, x2APIC/MSI, KASLR/ASLR, AVX-512 state, general kernel-thread API, signals, timeouts, shared memory. |
| 3. Hardware | 0.3.x–0.4.x | PCI, ACPI, timers, storage, USB, Ethernet | **Partial.** Read-only legacy PCI inventory + `hw`; ACPI RSDP/XSDT/RSDT/MADT parser; LAPIC 100 Hz timer + IOAPIC keyboard with PIC/PIT fallback. No PCIe resource assignment, ACPI AML/MCFG, storage, USB, or network drivers. |
| 4. Graphics | 0.4.0 | Compositor, window manager, YeeYee Shell, Launcher, Explorer, Settings | **In progress (preview + pointer + window controls + damage-region rasterization + pointer input + pointer depth).** Kernel-mode software compositor and keyboard-and-mouse window manager behind the `desktop` command: 4 MiB PMM-backed pixel backbuffer, damage-rectangle tracking and per-rectangle clipped scene rasterization through a shared `YeeScreen` clip, top bar, dock, dynamic z-order, and four static preview windows (YeeYee Shell, Launcher, Explorer, Settings); PS/2 mouse driver on IRQ12 (IOAPIC GSI12 → vector 34) with IntelliMouse probe (IMEX/IMPS/standard), wheel and side-button decoding, 12x19 arrow cursor, click-to-focus/raise, title-bar drag, dock-tile clicks, and body clicks without drag; wheel scrolling of the 16-row Explorer (max_scroll=7) and Settings (max_scroll=8) preview lists with scrollbars; back/forward side-button focus history with 16-entry back/forward stacks; selectable cursor acceleration curves (`desktop accel=off|burst|linear` and `C` cycling, 160 ms burst window); 12x12 title-bar minimize, maximize/restore, and close buttons, bottom-right corner-grip resize with per-kind minimum sizes, dock-tile reopen of minimized/closed windows with dimmed dock tiles, focus handoff to the topmost visible window, and an exit FNV-1a checksum check against a full-scene redraw; TAB/1-4 focus, WASD move, ESC exit; 22-check QEMU suite and screendump palette checks. Full desktop applications, persisted acceleration sensitivity, wheel scrolling outside the static Explorer/Settings lists, USB mouse/touchpad, real application close/termination, per-window clipping/occlusion culling, user-space UI toolkit, filesystem-backed Explorer, and Launcher/Settings behavior are not built. The kernel console UI remains a diagnostic interface. |
| 5. Native ecosystem | 0.4.0–0.5.0 | YEF spec, loader, SDK, packaging, YeeYee Store | Partial: YEF 1.0-draft spec + host tool 0.1.0 + 17 tests, minimal `user/sdk/yee_user.h` and static ELF64 `exec`. No in-OS YEF loader, full SDK, or store. |
| 6. Security | 0.5.0 | YeeYee Defender, scanning, quarantine, behavior monitoring, permissions, secure updates | Not started. |
| 7. Compatibility | 0.6.0 / 0.7.0 | Linux ABI/runtime; Wine-based Windows layer; unified Bridge UI | Not started. ELF loading alone is not Linux compatibility. |
| 8. Installation/release | 0.8.0–1.0.0 | Installer, recovery, updates, hardware validation, docs, stable release | Not started. No installer, recovery environment, or update system. |

## Implemented in 0.3.0 (verified 48/48 boot + 5/5 APIC + 5/5 per-CPU + 6/6 AP startup + 6/6 AP interrupt + 5/5 IPI + 6/6 SMP scheduler + 5/5 stress + 5/5 kernel-task AP + 5/5 call-IPI + 22/22 desktop preview + 10/10 hardening checks in QEMU/OVMF KVM)

- **Scheduler depth:** priority scheduler with aging (+1 effective priority per
  4 waiting ticks, capped at +5) over 12 slots (shell, idle, kworker, 9 user).
  `setprio` (1..9), sleep with 100 Hz system-tick wake, console/IPC/child-wait/sleep wait
  states, dedicated idle task, built-in kworker kernel thread, and a `sched`
  shell command. Shell and global idle stay on CPU0; the opt-in
  `sched_set_ap_kernel_dispatch()` path (`ktasks` command/suite) lets APs run
  kworker as an AP-eligible kernel task. Kernel tasks are not preempted; an
  AP can preempt its current ring-3 task at slice end. One global scheduler
  spinlock covers task/descriptor/IPC/keyboard/console state and is held across
  context switches, with leaf locks for serial, log, PMM, heap, IPC pools, IPI/TLB,
  and shared identity-map mutators (`g_vmm_lock`).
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
  keyboard through IOAPIC GSI1 to vector 33 and the PS/2 mouse through IOAPIC
  GSI12 to vector 34, masks the 8259 PIC in APIC mode (PIC IRQ1/IRQ12 stay
  unmasked for fallback), and runs vector 32 at 100 Hz. Keeps PIC/PIT as a fallback if startup, calibration, or
  the post-switch tick check fails. Stores up to 16 enabled CPU APIC IDs for
  per-CPU slot registration. Bootstrap CPU runs the timer and keyboard/mouse IRQ routes; `apic`
  shell command reports MADT/LAPIC/IOAPIC state.
- **SMP groundwork:** test-and-set spinlocks (`xchgl`, pause backoff,
  `spin_trylock`, owner CPU ID, irqsave/irqrestore) protect the 100 Hz tick
  counter, and a timer-IRQ probe observes real single-CPU contention. GS-based
  per-CPU state (`IA32_GS_BASE`, 16 slots, self pointer at `%gs:0`, 192 bytes
  of fields with 192-byte stride) tracks CPU and APIC IDs, online/present
  flags, kernel stack top, IRQ count, context-switch count, per-CPU timer
  ticks, IPI count, TLB acknowledgement sequence, user dispatch count, last
  dispatched PID, current task slot, per-CPU syscall stack top/temp RSP
  (offsets 16/24), loaded TSS selector, AP idle-wait flag, reschedule IPI
  count, reschedule-wake count, per-CPU LAPIC calibration (`timer_per_tick`,
  `timer_calib_counts`, `timer_calib_ticks`, `timer_calib_ok`), and kernel
  dispatch count / last kernel-task slot (`kernel_dispatches`,
  `last_kernel_slot`, `call_ipis`, and `call_seq`). MADT CPUs
  are registered as slots; boot self-tests, shell `percpu` (including `tss`,
  `ist1`, `ist1_guard`, `ipis`, `tlb_seq`, `resched_ipis`, `resched_wakes`,
  `timer_per_tick`, `timer_calib_ticks`, `timer_calib_counts`,
  `timer_calib_ok`, `kernel_dispatches`, `last_kernel_slot`, `call_ipis`, and
  `call_seq`), and the
  `status` CPU-slot line
  are implemented. An IRQ-safe `g_vmm_lock` also covers the shared identity-map
  mutators (`vmm_guard_page`, `vmm_unguard_page`, `vmm_make_identity_rx`,
  `vmm_harden_kernel_image`), and the shell `stress` command runs a bounded
  cross-CPU lock/PMM/heap/TLB workload (see below). No `swapgs`; user-mode
  GS/TLS is reserved and unsupported.
- **AP startup:** a 139-byte trampoline linked at `0x8000` is copied to
  reserved low page `0x8000` (mapped RX, read-only; no W+X); parameters live in
  reserved RW/NX page `0x9000` (kernel PML4, stack, CPU slot, EFER bits, GDTR,
  entry). The BSP sends LAPIC INIT (`0x4500`) and SIPI vector `0x08` (up to two
  SIPI tries) to each offline MADT AP. Each AP gets 4 PMM stack pages plus an
  unmapped guard page and an 8 KiB per-AP GDT/TSS/IST1 region (4 KiB unmapped
  guard plus 4 KiB stack), enters protected and long mode (CR0.WP, CR4.PAE,
  EFER.LME plus NXE when supported), loads the shared IDT, its own GDT/TSS
  (`ltr 0x28`), calibrates its own LAPIC timer against 10 system ticks of the
  100 Hz tick, starts its periodic LAPIC timer at the measured rate, loads
  SYSCALL MSRs, verifies its CPUID APIC ID and `%gs:0` self pointer, stores its
  stack top and TSS selector, sets its own slot online, and enters the
  scheduler idle loop that pulls READY user tasks (and AP-eligible kernel
  tasks when opt-in AP kernel dispatch is enabled), woken by a vector 49
  reschedule IPI or its own timer tick. QEMU `-smp 2`: 6/6 AP startup checks;
  `percpu` reports 2 online of 2 with CPU1 APIC 1 stack `0xae4000`, IST1
  `0x12f000`, TSS `0x28`, zero switches before user tasks exist, its own
  measured rate (`per_tick=602380` from 6,128,026 counts over 10 ticks vs BSP
  `602501`), and timer ticks advancing 106 → 216; QEMU `-smp 4` brings CPU1–3 online with `present=4 online=4
  aps_started=3 ap_timers=3`.
- **AP interrupts and per-AP TSS/IST1:** the BSP prepares a per-AP GDT copy, a
  per-AP 64-bit TSS (RSP0 = AP stack top; IST1 = top of its own 4 KiB stack
  with an unmapped 4 KiB guard page below it), and unmaps the guard before
  SIPI. Each AP loads its own table and runs `ltr 0x28`; enables its LAPIC
  (TPR 0, SVR vector 47, LINT0/LINT1/error masked, timer divide-by-16, periodic
  vector 32 at its own calibrated per-tick count from 10 system ticks) after
  confirming LAPIC ID equals CPUID APIC ID; marks its slot online; and loops
  `sti; hlt`. Vector 32 on an AP increments its `irq_count`/`timer_ticks`,
  sends its own LAPIC EOI, and calls `sched_timer_irq(regs)`; only CPU0 calls
  `timer_tick()`, wakes sleepers, and ages waiters, while an AP timer IRQ can
  preempt its ring-3 task at slice end. QEMU `-smp 4`: 6/6 AP interrupt
  checks; CPUs 1–3 online with stacks `0xae4000`/`0xae9000`/`0xaee000`
  and IST1 stacks `0x12f000`/`0x131000`/`0x133000` (CPU0 stack `0x1c6000`, IST1
  `0x14e000`), all TSS `0x28`, all IST1 guards unmapped; each AP measured its
  own rate (`per_tick=601052`/`601062`/`600989` from counts
  6,099,386/5,978,562/5,992,968 over 10 ticks vs BSP `601179`); in the pre-demo
  AP interrupt suite each AP's timer ticks/IRQs advance by 146/146/147 over ~0.6 s with
  `switches=0` while the BSP scheduler switches (17 → 38); `hardening` reports
  `ap_ist1=unmapped`.
- **Cross-CPU IPIs, TLB shootdown, and cross-CPU lock contention:** vector 48
  is an IDT-installed fixed-delivery LAPIC IPI (`apic_send_ipi()`). The BSP
  serializes one request under an IRQ-safe spinlock, publishes a sequence number
  and virtual address, sends vector 48 to every other online CPU, and waits for
  each per-CPU `tlb_seq` acknowledgement (a timeout panics). AP handlers run
  `invlpg`, optionally run the spinlock probe, increment `ipi_count`,
  release-store the sequence, and send EOI. `vmm_guard_page()` and
  `vmm_unguard_page()` hold the IRQ-safe `g_vmm_lock` across the PTE change and
  `smp_tlb_shootdown()`; `vmm_make_identity_rx()` and
  `vmm_harden_kernel_image()` also take `g_vmm_lock`.
  Boot logs `YEEYEEOS_SMP_IPI_SELFTEST result=PASS cpus=4 acked=3 ipis=3 seq=5`
  and `YEEYEEOS_SPINLOCK_XCPU_CONTENTION busy=3 acquired=3 checks=6 cpus=4` on
  `-smp 4` (`cpus=2 acked=1 ipis=1 seq=1` and `busy=1 acquired=1 checks=2
  cpus=2` on `-smp 2`; `cpus=1 acked=0 ipis=0` and `skipped=1` on `-smp 1`).
  On `-smp 4`, AP `ipis` are 7/5/3 with shared `tlb_seq=7` after boot; the user
  demo adds 14 shootdowns (`tlb_seq=21`, total IPI delivery +42: AP deltas
  +12/+14/+14, BSP +2, AP totals 19/19/17), and AP context switches are frozen
  at 6/2/7 during idle (BSP switches 62 → 82, AP timer ticks +135/136/136,
  reschedule counters frozen). Any CPU can initiate a shootdown and CPUs waiting for the IPI lock keep
  interrupts enabled so they can still answer. Limits: one address per request,
  no range shootdown; vector 50 call IPIs are separate.
- **Reschedule IPI (vector 49):** wake paths that make a user task READY
  (spawn, fork, batch release, sleep/IPC/console/parent wake) send vector 49
  to idle APs, whose idle loop sets `idle_waiting` under the scheduler lock;
  the lock-free handler increments `resched_ipis`/`resched_wakes` and returns
  to the pull loop. On `-smp 4` after the demo AP `resched_ipis`/`resched_wakes`
  are 7/1/4 and 7/1/4 (BSP 0), frozen during idle. Limits: wakeup only, no
  preemption of a running task; vector 50 call IPIs are separate.
- **Multi-CPU scheduling (`sched.c`, `switch.S`, `syscall_entry.S`, `smp.c`,
  `gdt.c`, `cpu.c`, `percpu.c`):** APs call `sched_ap_start()` and pull READY
  ring-3 user tasks round-robin from the shared run queue; per-CPU TSS RSP0,
  syscall stacks, and FPU state are updated on switch;
  `cpu_enable_ap_features()`/`syscall_init()` run on each AP; spawn/fork/reap do
  PMM/VMM/guard work outside the scheduler lock. On `-smp 4`, after the `user`
  demo APs report `user_dispatches=3/1/4` (total 8), `switches=6/2/7`, last
  PIDs 5/2/1, and return to idle stacks with `tlb_seq=21`; over 0.5 s idle AP
  switches/dispatches, IPIs, and reschedule counters stay frozen while AP timer
  ticks advance by 134/135/135 and BSP switches 82 → 135. Limits: AP kernel
  dispatch is opt-in (shell/global idle stay CPU0), one global scheduler lock
  held across switches, no cross-CPU kernel preemption (vector 50 call IPIs run
  bounded callbacks in interrupt context).
- **VMM lock coverage and cross-CPU stress (`vmm.c`, `stress.c`, `smp.c`,
  `shell.c`):** an IRQ-safe `g_vmm_lock` serializes the shared identity-map
  mutators (`vmm_guard_page`, `vmm_unguard_page`, `vmm_make_identity_rx`,
  `vmm_harden_kernel_image`); lock order is `g_vmm_lock` → `g_ipi_lock` →
  `g_stress_lock`/`g_pmm_lock`/`g_kheap_lock`. The `stress` shell command runs
  32 rounds; each round broadcasts vector 48 to make every online CPU run 24
  worker iterations (shared spinlock increment, PMM page allocate/write/verify/
  free, 64-byte heap allocate/write/verify/free) before acknowledging, then
  guards and unguards a scratch page twice. On `-smp 4` it reports
  `YEEYEEOS_SMP_STRESS result=PASS cpus=4 rounds=32 lock_ops=3072 pmm_ops=3072
  heap_ops=3072 guard_ops=128 fail=0`; `tlb_seq` advances 7 → 167 (+160 = 32
  barriers + 128 guard shootdowns), AP IPI deltas are +160 each with BSP delta
  0, AP switches stay 0, PMM free pages return to 61,467, and the heap returns
  to 0 KB in 0 blocks. `tests/stress_test.py` checks these values plus
  hardening, `percpu`, and shell health. Limits: bounded shell-triggered QA
  workload, not a continuous fuzzer; per-process page-table mutations are not
  covered by `g_vmm_lock`.
- **Kernel tasks on APs (`sched.c`, `percpu.c`, `shell.c`, `ktask_test.py`):**
  `sched_set_ap_kernel_dispatch()` enables an off-by-default AP path for READY
  kernel tasks other than the CPU0 shell and global idle task; the built-in
  kworker is the first user. The `ktasks` command enables it while the shell
  keeps CPU0 busy, waits for three kworker dispatches on APs, disables it, and
  reports `YEEYEEOS_AP_KTASK result=PASS cpus=4 ap_dispatches=3 ap_cpus=1
  owner_cpu=1 loops_before=6 loops_after=9` plus per-AP kernel/user dispatch
  deltas. CPU1 receives all three kworker dispatches and reports
  `kernel_dispatches=3`, `switches=6`; CPU2 and CPU3 receive none and all
  three CPUs have zero user dispatches; idle stacks/TSS restore, kworker
  returns to CPU0 after disable, and a
  later `user` demo still runs on all APs with AP kernel dispatches frozen at
  [3,0,0]. Limits: opt-in QA path, kworker only non-user task,
  shell/global idle stay CPU0, kernel tasks not preempted.
- **Synchronous call-function IPI (`smp.c`, `isr.S`, `idt.c`, `callipi.c`,
  `percpu.c`, `shell.c`, `callipi_test.py`):** vector 50 is an IDT-installed
  fixed-delivery LAPIC IPI. `smp_call_function_all(fn, arg)` and
  `smp_call_function_cpu(cpu_id, fn, arg)` serialize requests under
  `g_call_lock`, publish callback/argument plus a release sequence, wait for
  per-CPU `call_seq` acknowledgements (panic on timeout), and return -1 on
  invalid requests/send failure. `smp_call_irq()` increments `call_ipis`, runs
  the callback once for a newer sequence, release-stores `call_seq`, and sends
  EOI. Callbacks run in interrupt context with interrupts disabled, must be
  short and non-blocking, and must not call call-IPI APIs or wait on
  initiator-held locks. `CpuState` adds `call_ipis`/`call_seq` and stays 192
  bytes. The `callipi` QA command runs 16 broadcasts plus one single-target call
  per AP: `YEEYEEOS_SMP_CALLIPI result=PASS cpus=4 aps=3 broadcasts=16
  singles=3 callbacks=51 seq_delta=19 bad=0 rejected=4`; AP `call_ipis` are
  17/17/17 with `call_seq` deltas 17/18/19, CPU0 and legacy vector 48/49
  counters stay unchanged, and `tests/callipi_test.py` checks 5 results on
  `-smp 4` including idle counters and a later user demo. Limits: one bounded
  callback per request, no asynchronous queue, nested call IPI, or cross-CPU
  kernel preemption.
- **YeeYee Desktop preview, PS/2 mouse, window controls, damage-region
  rasterization, pointer input, and pointer depth (`desktop.c`, `shell.c`, `keyboard.c`,
  `mouse.c`, `shared/yeedraw.h`, `desktop_test.py`, `boot_test.py`):** the 0.4.0
  graphics work has six increments. The `desktop` command allocates a 4,096,000-byte
  PMM-backed 32-bit pixel backbuffer for 1280x800, tracks damage rectangles
  (clip, merge overlaps/touches, 32-rectangle cap), rasterizes the scene only
  inside those rectangles, and flushes only damaged pixels in a matte
  black/charcoal/electric green/metallic gold YeeYee scene
  with a top bar, dock with four tiles, and four preview windows (YeeYee Shell,
  Launcher, Explorer, Settings) in dynamic `g_zorder[4]` order. The PS/2 mouse
  driver (`kernel/drivers/mouse.c`) uses 8042 aux IRQ12 (IOAPIC GSI12 → vector
  34 in APIC mode; PIC IRQ12 → vector 44 fallback), probes IntelliMouse
  sample-rate sequences for IMEX (device ID 4: 4-byte packets with wheel and
  side buttons) or IMPS (ID 3: wheel only) with standard 3-byte fallback, and
  feeds a 32-event queue under `g_mouse_lock`; boot logs `YEEYEEOS_MOUSE
  detected=1 protocol=imex|imps|standard`. The preview draws a 12x19 arrow cursor into the backbuffer,
  wakes on keyboard or mouse IRQs, and handles left clicks by z-order
  hit-testing: title-bar/body click focuses and raises, dock-tile click focuses
  and raises the matching window, and a title-bar drag moves the window inside
  the work area; body clicks do not drag and right/middle buttons are unused.
  The window-controls increment adds per-window state (`minimized`,
  `maximized`, `closed`, saved normal geometry) and three 12x12 title-bar
  buttons (minimize, maximize/restore, close) plus a bottom-right corner resize
  grip. Minimize/close hide the window and keep focus unless it owned focus,
  when focus moves to the topmost remaining visible window; hidden-window dock
  tiles render dimmed, and clicking one reopens, focuses, and raises the
  window. Maximize fills the work area (8,42,1264,684) and the same button
  restores the saved geometry; title drag and WASD move are ignored while
  maximized. Resize clamps to per-kind minimums (Shell 340x190, Launcher
  240x190, Explorer 420x190, Settings 320x190) and the work area; hidden
  windows are skipped by hit-testing, TAB focus, and WASD. New markers are
  `..._MINIMIZE`, `..._MAXIMIZE`, `..._RESTORE`, `..._CLOSE`, `..._OPEN`, and
  `..._RESIZE`, and the result line appends `minimizes`, `maximizes`,
  `restores`, `closes`, `opens`, `resizes`, `raster_pixels`, and
  `rastercheck`. The damage-rasterization increment adds clip fields to
  `YeeScreen` in `shared/yeedraw.h` (`yee_set_clip()`/`yee_clear_clip()`;
  pixel, fill-rect, line, rect, hex, emblem, and text drawing all clip, and
  `yee_screen_init()` resets to the full framebuffer); the preview sets the
  clip to each damage rectangle and re-renders the scene once per rectangle
  (`desktop_raster_damage()`, accumulating `raster_pixels`) instead of
  redrawing the full backbuffer. Focus changes also damage the Launcher window
  (its tiles mark the focused window), and cursor motion always damages the
  old and new arrow rectangles so the cursor cannot leave stale pixels outside
  the resize-grip rectangle. At exit an FNV-1a checksum of the incrementally
  rasterized backbuffer must match a full-scene redraw (`rastercheck=ok`).
  The pointer-input increment updates the mouse driver and
  `desktop_mouse_apply()`: 4-byte IMEX/IMPS packets carry a signed wheel
  delta and (IMEX only) 4th/5th side buttons. Wheel notches scroll the topmost
  visible window under the cursor; windows without lists report `max_scroll=0`
  with zero damage, and horizontal tilt is ignored. Cursor acceleration groups
  consecutive motion events within a 16-tick (160 ms) window of the 100 Hz
  `pit_ticks()` clock; a pause longer than the window, a wheel event, or a
  button change resets the burst. The pointer-depth increment adds three
  behaviours: (1) a generic `window_max_scroll()` helper plus a scrollable
  16-row Settings list (8 visible rows, `max_scroll=8`; Explorer keeps its
  16-row list, 9 visible rows, `max_scroll=7`), both with a LINE track and GOLD
  thumb and one-row-per-notch clamped scrolling; (2) selectable acceleration
  curves via `desktop accel=off|burst|linear` (default `burst` = 1x/1x/2x/2x/3x+,
  `linear` = 1x/2x/3x+, `off` = always 1x) with `C` cycling
  burst→linear→off→burst, resetting the burst and updating the Settings ACCEL
  CURVE row when visible; (3) side-button back/forward focus history with
  16-entry back and forward stacks — new explicit focus clears forward, back
  pops the previous still-visible window and pushes the current focus onto the
  forward stack (and vice versa), and an empty stack logs `target=none` with
  zero damage and no click. New markers are `YEEYEEOS_DESKTOP_WHEEL
  target=... scroll=... max_scroll=... delta=... frame=... damage_rects=...
  flushed_pixels=... wheels=... scrolls=...`, `YEEYEEOS_DESKTOP_SIDE
  button=back|forward target=... frame=... damage_rects=... flushed_pixels=...
  sides=... hist_back=... hist_forward=...`, and `YEEYEEOS_DESKTOP_ACCEL
  prev=... current=... frame=... damage_rects=... flushed_pixels=...
  accel_cycles=...`; `YEEYEEOS_DESKTOP_ENTER` appends `accel=...`,
  `YEEYEEOS_DESKTOP_MOUSE` appends `raw_dx`, `raw_dy`, `gain`, and `wheel`, and
  the result line appends `wheels`, `scrolls`, `sides`, `accel_events`,
  `max_gain`, `curve`, and `accel_cycles`. TAB/1-4 change focus, WASD moves the
  focused window by 16 pixels, and ESC frees the backbuffer and restores the
  console. The `-smp 1` suite passes
  22/22 checks in one boot: keyboard session (initial full-screen
  rasterization and flush 1,024,000 pixels/one rectangle; TAB focus 4
  rectangles/446,492 pixels; merged one-rectangle moves of 149,732/151,380
  pixels to (656,124)/(656,140); ESC PASS 4 frames, 2 moves, 1 focus change, 7
  rectangles total, 1,771,604 flushed/rasterized   pixels, rastercheck=ok, free pages 61,506 → 61,506, bad=0, mouse_events=0,
  wheels=0, scrolls=0, sides=0, accel_events=0, max_gain=0), mouse session (cursor starts
  at (640,400); move 60x40 to (700,440) with 2 rectangles/456 pixels; Explorer
  title click focuses/raises with 4 rectangles/593,797 pixels; drag 64x32 moves
  Explorer to (204,402) with 1 rectangle/167,211 pixels; Settings dock click
  focuses/raises with 3 rectangles/653,082 pixels; body click zero damage and
  no drag; ESC PASS 16 frames, 0 moves, 2 focus changes, 32 rectangles total,
  2,443,543 flushed/rasterized pixels, rastercheck=ok, free pages 61,506 →
  61,506, bad=0, mouse_events=21 clicks=4 drags=1, wheels=0, scrolls=0, sides=0,
  accel_events=0, max_gain=1), window-controls
  session (minimize unfocused Explorer with 2 rectangles/224,395 pixels; dock
  reopen/focus with 4 rectangles/593,797 pixels; maximize and restore each 1
  rectangle/864,576 pixels; close focused Explorer → focus Settings with 4
  rectangles/546,079 pixels; dock reopen closed Explorer with 4
  rectangles/546,079 pixels; corner drag resizes Explorer to
  (140,370,459,235) with 1 rectangle/140,390 pixels; ESC PASS 30 frames, 0
  moves, 3 focus changes, 61 rectangles total, 4,813,792 flushed/rasterized
  pixels, rastercheck=ok, free pages 61,506 → 61,506, bad=0, mouse_events=37
  clicks=7 drags=0 minimizes=1 maximizes=1 restores=1 closes=1 opens=2
  resizes=1, wheels=0, scrolls=0, sides=0, accel_events=0, max_gain=1), and
  pointer-depth session (cursor moves to Explorer at (300,450); eight
  wheel-down notches scroll the list 0→7 with 1 rectangle/132,235 pixels each
  and the ninth clamps at 7 with zero damage; eight wheel-up notches scroll
  7→0 and the ninth clamps at 0; Settings scrolls 0→8 and back to 0 with 1
  rectangle/109,940 pixels per changed notch (`max_scroll=8`) and zero-damage
  clamps on the ninth notch in each direction; keys 2/3/1 focus Launcher,
  Explorer, and Shell; QMP side back presses pop Explorer, Launcher, and Shell
  (4 rectangles each; 593,797, 422,575, 446,492 pixels), a fourth back logs
  `target=none` with zero damage, one forward returns to Launcher, key 4
  focuses Settings and clears the forward stack, a forward press logs
  `target=none`, and two back presses return to Launcher (3 rectangles/413,844
  pixels) and Shell (4 rectangles/446,492 pixels), with no clicks; six QMP
  +10 motion events in one burst report gains [1, 1, 2, 2, 3, 3] and dx
  [10, 10, 20, 20, 30, 30], then gain 1 after a 0.4 s pause; ESC PASS 56
  frames, 0 moves, 10 focus changes, 96 rectangles total, 9,287,456
  flushed/rasterized pixels, rastercheck=ok, free pages 61,506 → 61,506, bad=0,
  mouse_events=65, clicks=0, drags=0, wheels=34, scrolls=30, sides=8,
  accel_events=4, max_gain=3, curve=burst, accel_cycles=0), and
  acceleration-curve session (`desktop accel=linear`: gains [1, 2, 3, 3, 3, 3]
  with dx [10, 20, 30, 30, 30, 30], pause resets gain to 1; `C` → off with
  all-1x moves (`YEEYEEOS_DESKTOP_ACCEL prev=linear current=off frame=9
  damage_rects=1 flushed_pixels=109940 accel_cycles=1`); `C` → burst with
  gains [1, 1, 2, 2, 3, 3] (`prev=off current=burst frame=16 ...
  accel_cycles=2`); ESC PASS 23 frames, 0 moves, 0 focus changes, 32
  rectangles total, 1,252,582 flushed/rasterized pixels, rastercheck=ok, free
  pages 61,506 → 61,506, bad=0, mouse_events=20, clicks=0, drags=0,
  wheels=0, scrolls=0, sides=0, accel_events=9, max_gain=3, curve=burst,
  accel_cycles=2); the twenty-second check confirms `raster_pixels ==
  flushed_pixels < frames * 1,024,000` and `rastercheck=ok` in all five
  sessions; screendump palette/window/mouse/wheel/side/curve checks pass.
  Limits: preview only (static demo content; wheel scrolling affects only the
  Explorer and Settings preview lists, horizontal tilt is ignored, side
  buttons only navigate the preview focus history over the four preview
  windows, and acceleration curves apply only during the preview with no
  persisted sensitivity or per-axis curve; there is no tablet, USB
  mouse/touchpad, hotplug, real applications, filesystem-backed Explorer,
  user-space toolkit, GPU acceleration, or framebuffer cache attributes);
  closing a preview window keeps its dock tile and reopens the same static
  preview; each damage rectangle re-renders the whole scene under one clip (no
  per-window clip, occlusion culling inside a damage rectangle, scroll
  blitting, or layer cache).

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
- **QA:** 48 QEMU boot checks in 14.45 s, 5 QEMU APIC checks in 5.78 s, 5 QEMU
  per-CPU checks in 6.16 s (`-smp 2`), 6 QEMU AP startup checks in 7.57 s
  (`-smp 2`), 6 QEMU AP interrupt checks in 7.85 s (`-smp 4`), 5 QEMU IPI checks
  in 10.6 s (`-smp 4`), 6 QEMU SMP scheduler checks in 12.87 s (`-smp 4`),
  5 QEMU stress checks in 11.45 s (`-smp 4`), 5 QEMU kernel-task AP checks in
  17.84 s (`-smp 4`), 5 QEMU call-IPI checks in 15.01 s (`-smp 4`), 22 QEMU desktop
  preview checks in 57.81 s (`-smp 1`), and 10 QEMU hardening checks in 41.17 s
  (128 QEMU checks total); reproducible clean build;
  evidence files under `documentation/test-evidence/` and
  `documentation/screenshots/`.
- **Not included in 0.3.0:** platform/SMP items still open (default-on
  kernel-task AP dispatch beyond the opt-in `ktasks` path for kworker;
  shell/global idle stay CPU0; cross-CPU kernel preemption (vector 50 call IPIs
  run only bounded interrupt-context callbacks), continuous stress/fuzzing
  beyond the bounded `stress` command, x2APIC/MSI, ACPI AML/MCFG),
  KASLR/ASLR, AVX-512, shared memory,
  signals/timeouts, allocation rollback fault injection,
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
  per-CPU syscall/TSS state and SMP locks; the reschedule-IPI increment adds
  vector 49 idle-AP wakeups and expands that suite to 6 checks; the per-AP
  timer calibration increment calibrates each AP's LAPIC timer against the
  100 Hz system tick and expands the AP startup and AP interrupt suites to 6
  checks each; the VMM lock and cross-CPU stress increment adds IRQ-safe
  `g_vmm_lock` coverage for shared identity-map mutators and a bounded `stress`
  command with a 5-check `-smp 4` suite; the kernel-task AP increment adds
  opt-in `sched_set_ap_kernel_dispatch()` and the `ktasks` command with a
  5-check `-smp 4` suite where APs run kworker and then resume the user demo;
  the call-IPI increment adds vector 50 synchronous call-function IPIs,
  per-CPU `call_ipis`/`call_seq`, the `callipi` command, and a 5-check `-smp 4`
  suite; the desktop preview increment adds the `desktop` command, software
  compositor/window-manager preview, damage tracking, and a 5-check `-smp 1`
  suite; the pointer increment adds the PS/2 mouse driver, on-screen cursor,
  click-to-focus/raise, title-bar drag, dock clicks, dynamic z-order, and five
  more desktop checks (10 total); the window-controls increment adds title-bar
  minimize/maximize/restore/close buttons, a corner resize grip, hidden-window
  dock reopen with dimmed dock tiles, focus handoff, and six more desktop
  checks (16 total); the damage-rasterization increment adds the shared
  `YeeScreen` clip, per-damage-rectangle scene rasterization, Launcher-highlight
  and resize-grip cursor damage fixes, an exit full-redraw checksum check, and
  one more desktop check (17 total); the pointer-input increment adds
  IntelliMouse wheel/side-button decoding, Explorer-list wheel scrolling,
  side-button focus stepping, burst cursor acceleration, QMP support in
  `boot_test.py`, and three more desktop checks (20 total); the pointer-depth
  increment adds selectable acceleration curves (`desktop accel=off|burst|linear`,
  `C` cycling), a scrollable 16-row Settings list, side-button back/forward
  focus history, and two more desktop checks (22 total; 128 QEMU checks
  total).

## Next milestone — close the 0.3.x gaps and move to 0.4.0

1. **Kernel memory hardening (largely done in the 0.3.0 hardening increment):**
   the identity map is split into 4 KiB pages with kernel W^X, guard pages sit
   below all kernel stacks and IST1, and fault-injection tests cover guards,
   W^X, and the canary on the tested KVM host. Remaining: evaluate KASLR
   (requires position-independent kernel work), restore huge-page performance
   where safe, and add allocation-rollback fault injection.
2. **Platform and SMP (AP startup, per-AP TSS/IST1, and per-AP timer
   calibration/idle loops done on QEMU `-smp 2` and `-smp 4`):** ACPI MADT
   parsing, LAPIC timer, IOAPIC keyboard routing, spinlocks, GS-based per-CPU
   state, INIT/SIPI AP startup, per-AP GDT/TSS/IST1 tables, and per-AP LAPIC
   timers calibrated against the 100 Hz system tick are implemented. Started
   APs run their own calibrated timer, vector 48/49/50 IPIs (TLB shootdown,
   lock probing, idle reschedule, and synchronous call function), and pull
   READY ring-3 tasks from the shared
   run queue; ring-3 tasks are scheduled and preempted on APs. Shared
   identity-map lock coverage (`g_vmm_lock`) and a bounded cross-CPU stress
   command/suite are done, an opt-in `ktasks` path now runs kworker kernel
   tasks on APs, and vector 50 call-function IPIs run bounded callbacks. Next
   extend stress toward continuous and fault-injection coverage and
   per-process page-table paths, consider making kernel-task AP dispatch
   default-on with load balancing, then cross-CPU kernel preemption.
3. **Process and IPC depth:** COW fork, `exec` from filesystem/memory with
   arguments, shared memory, signals, read timeouts, nonblocking console input,
   fd duplication, general kernel-thread creation API.
4. **Hardening and hardware:** continuous syscall/ELF fuzzing, framebuffer cache
   attributes, QEMU TCG test run, physical UEFI PC boot report in
   [HARDWARE_COMPATIBILITY.md](HARDWARE_COMPATIBILITY.md).
5. **0.4.0 Graphics (preview + pointer + window controls + damage-region
   rasterization + pointer input + pointer depth done; apps still open):** the
   kernel-mode software compositor/window-manager preview is implemented and
   tested: pixel backbuffer with damage tracking, per-damage-rectangle clipped
   scene rasterization through the shared `YeeScreen` clip with an exit
   checksum against a full-scene redraw, YeeYee visual palette, multi-window
   scene with dynamic z-order, keyboard focus/move, PS/2 mouse cursor,
   IntelliMouse wheel/side-button decoding, Explorer-list and Settings-list
   wheel scrolling with scrollbars, side-button back/forward focus history,
   selectable burst/linear/off cursor acceleration curves, click-to-focus/raise,
   title-bar drag, dock-tile clicks, title-bar minimize/maximize/restore/close
   buttons, corner-grip resize, dock-tile reopen of minimized/closed windows,
   and focus handoff. Next:
   USB mouse/touchpad, persisted sensitivity or per-axis acceleration settings,
   real ring-3/user-space desktop applications (YeeYee Shell, Launcher,
   Explorer, Settings) with real application close/termination, per-window
   clipping and occlusion culling inside damage rectangles, scroll blitting or
   layer caches, framebuffer cache attributes, and a filesystem-backed
   Explorer.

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
