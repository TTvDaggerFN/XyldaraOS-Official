# YeeYeeOS System Call Interface (0.3.0)

The user/kernel contract for 0.3.0 lives in
[`shared/yee_syscall.h`](../shared/yee_syscall.h). This document describes the
implemented calls and the rules the kernel enforces. The interface is an early
preview and may change.

## Calling convention

YeeYeeOS uses the x86-64 `syscall` instruction:

| Item | Register |
| --- | --- |
| System call number | `rax` |
| Arguments 1–6 | `rdi`, `rsi`, `rdx`, `r10`, `r8`, `r9` |
| Return value | `rax` (negative values indicate an error) |
| Clobbered by `syscall`/`sysret` | `rcx` (user RIP), `r11` (user RFLAGS) |

- `FMASK` clears IF, TF, DF, and AC on entry. Interrupts are disabled while the
  kernel handles a call. A call yields the CPU by `yield`, `exit`, faulting,
  `sleep`, a blocking `read`, `waitpid`, or blocking IPC.
- The kernel uses `IA32_GS_BASE` for per-CPU state and does not swap GS on
  `syscall`/`sysret`. Entry reads the per-CPU syscall kernel-stack top and
  temporary user RSP through `%gs` (offsets 16/24), so the same syscall stub
  works on CPU0 and on every AP running ring-3 tasks. User-mode GS base is
  reserved; user programs must not use GS-based TLS yet.
- There is no `errno`. Failures return `-1`; most calls do not report partial
  success except pipe read/write as described below.
- A user helper header is at [`user/sdk/yee_user.h`](../user/sdk/yee_user.h).
  Static programs link at `YEE_USER_BASE` with `user/linker.ld` and currently
  must avoid writable `.data`/`.bss` (use the stack or `brk`).

## Calls (0..15)

| Number | Name | Signature | Return |
| ---: | --- | --- | --- |
| 0 | `YEE_SYS_EXIT` | `long exit(int status)` | Does not return |
| 1 | `YEE_SYS_WRITE` | `long write(long fd, const void *buf, size_t len)` | Bytes written, or `-1` |
| 2 | `YEE_SYS_YIELD` | `long yield(void)` | `0` |
| 3 | `YEE_SYS_GETPID` | `long getpid(void)` | Current PID (>= 1 for user tasks) |
| 4 | `YEE_SYS_TICKS` | `long ticks(void)` | 100 Hz system ticks since boot (LAPIC timer, or PIT fallback) |
| 5 | `YEE_SYS_READ` | `long read(long fd, void *buf, size_t len)` | Bytes read, `0` on pipe EOF, or `-1` |
| 6 | `YEE_SYS_SETPRIO` | `long setprio(int prio)` | `0` or `-1` |
| 7 | `YEE_SYS_SLEEP` | `long sleep(unsigned long ticks)` | `0` or `-1` |
| 8 | `YEE_SYS_FORK` | `long fork(void)` | Child PID to parent, `0` to child, or `-1` |
| 9 | `YEE_SYS_EXEC` | `long exec(long program_id)` | `0` on success (does not return to old image), or `-1` |
| 10 | `YEE_SYS_WAITPID` | `long waitpid(long pid, int *status, long options)` | Child PID, or `-1` |
| 11 | `YEE_SYS_BRK` | `unsigned long brk(unsigned long addr)` | Current/new page-aligned break |
| 12 | `YEE_SYS_PIPE` | `long pipe(int fds[2])` | `0` or `-1` |
| 13 | `YEE_SYS_CLOSE` | `long close(long fd)` | `0` or `-1` |
| 14 | `YEE_SYS_MSG_SEND` | `long msg_send(long key, const void *buf, size_t len)` | `len` or `-1` |
| 15 | `YEE_SYS_MSG_RECV` | `long msg_recv(long key, void *buf, size_t len)` | Bytes copied or `-1` |

`YEE_SYSCALL_COUNT` is 16. Unknown numbers log
`[SYSCALL] pid=<pid> unknown syscall <n>` and return `-1` without stopping the
process.

### Exit, yield, getpid, ticks

- `exit` stores the low 32 bits of `rdi` as the exit status, closes all pipe
  descriptors, marks the task a zombie, wakes a parent blocked in `waitpid` if it
  matches, wakes the shell if no user task remains, and schedules another task.
  Log: `YEEYEEOS_PROC_EXIT pid=<pid> status=<status> ticks=<ticks>`.
- `yield` marks the caller ready and lets the priority scheduler pick the next
  task. The slot's 2-tick slice resets.
- `getpid` returns the user PID (PIDs start at 1; pid 0 is the kernel shell).
- `ticks` returns the 64-bit 100 Hz system tick counter (LAPIC timer, or PIT
  fallback).

### Read and write (descriptor table)

Each user task has a 16-entry descriptor table. Spawn installs fd 0 = console
input and fd 1,2 = console output. Pipe ends installed by `pipe` or inherited
through `fork` occupy the lowest free slots.

- **Console output (`write` to FD_CONSOLE_OUT):** `len <= 256`, `copy_from_user`
  into a kernel buffer, then COM1 serial output. Range and SMAP checks apply.
- **Pipe write (`write` to FD_PIPE_WRITE):** copies up to 256 bytes into the
  kernel buffer and then into the pipe (256-byte ring). Blocks in
  `TASK_BLOCKED_IPC` (`wait=pipe-write`) while full; returns `-1` if no readers
  remain and no bytes were written, or a partial count otherwise.
- **Console read (`read` fd 0):** `len <= 256`; destination must be writable
  user memory before blocking. Blocks in `TASK_BLOCKED_CONSOLE` until keyboard
  IRQ input arrives, then returns up to `len` queued bytes (short read). No line
  editing, echo, timeout, or nonblocking mode.
- **Pipe read (`read` to FD_PIPE_READ):** blocks (`wait=pipe-read`) while empty
  and writers exist; returns available bytes as soon as data exists; returns `0`
  after all writers close and the buffer is drained. `copy_to_user` delivers the
  bytes with range re-validation.
- `len > 256` or invalid fd/range returns `-1`.
- Logs: `YEEYEEOS_TASK_BLOCK pid=<pid> wait=console|pipe-read|pipe-write|msg-send|msg-recv`
  and `YEEYEEOS_TASK_WAKE pid=<pid> wait=console` for console wake.

### Priorities and sleep

- `setprio` accepts 1..9 for the calling user task; 0 and values above 9 return
  `-1`. Default user priority is 5. Effective priority = base priority +
  min(waiting_ticks / 4, 5); idle is always 0. Ties are resolved round-robin
  across the shared run queue; a READY user task may run on CPU0 or any AP.
- `sleep(ticks)` accepts 0..60000. The task enters `TASK_SLEEPING` until the
  100 Hz system tick reaches `now + ticks`; `0` reschedules once. Larger values
  return `-1`.

### Fork, exec, waitpid

- **`fork` (8):** clones the caller's user address space (all present user
  pages, including heap, copied eagerly), 16-entry fd table (pipe refcounts
  incremented), priority, heap bounds, and live FPU/SSE/AVX state. The child's
  syscall frame has RAX = 0 and returns through the normal `sysret` path; the
  parent returns the child PID. The child's parent PID is the caller's PID. Fails
  with `-1` if no user slot, address-space page, or kernel stack is available.
  Log: `YEEYEEOS_PROC_FORK parent=<pid> pid=<pid>`.
- **`exec` (9):** only `program_id == 1` is supported (the embedded `user/child.c`
  static ELF64 image). The kernel loads it into a fresh address space with the
  strict loader, resets the heap, keeps file descriptors, resets FPU state, loads
  the new CR3, destroys the old address space, and returns to ring 3 at the ELF
  entry with the new stack. Fails with `-1` for other ids or invalid ELF.
  Log: `YEEYEEOS_PROC_EXEC pid=<pid> entry=0x<entry>`.
- **`waitpid` (10):** `pid > 0` waits for that child; `pid == -1` waits for any
  child; `pid == 0` or `< -1` returns `-1`; `options` must be `0`. If
  `status != NULL`, it must be a writable 4-byte user range checked before
  blocking. If no matching child exists, returns `-1`. If the child is already a
  zombie, its status is copied and the task is reaped immediately (address space
  and kernel stack returned to PMM). Otherwise the parent blocks in
  `TASK_BLOCKED_WAIT` until a matching child exits or faults, then copies the
  status and reaps. Faulted children have status `-1`; a clean child's status is
  its `exit` argument.

### brk

`brk(0)` returns the current break. A non-zero address must be within
`[YEE_USER_HEAP_START, YEE_USER_HEAP_LIMIT]`; the new break is rounded up to a
4 KiB page. Growth allocates zeroed pages and maps them user/RW/NX; shrink
unmaps and frees pages. On allocation or mapping failure, all new pages are
unmapped and the old break is returned. Out-of-range requests return the current
break unchanged. `YEE_USER_HEAP_START = YEE_USER_BASE + 64 KiB`,
`YEE_USER_HEAP_LIMIT = YEE_USER_STACK_TOP - 16 KiB - 4 KiB` (stack guard page).

### Pipes and close

- `pipe(fds)` checks the 8-byte destination range, allocates one of 8 pipes
  (256-byte ring buffer), installs a read end and write end in the lowest free
  descriptors, increments reader/writer counts, and copies `{read_fd, write_fd}`
  to user memory. Returns `0`, or `-1` (cleaning up on copy failure).
- `close(fd)` accepts pipe descriptors only (`fd >= 3`); closes the fd, drops the
  reader/writer count, wakes blocked IPC tasks, and frees the pipe when both
  counts reach zero. Closing fds 0..2 or non-pipe fences returns `-1`.

### Message queues

- Keys `1..8`; each queue holds 4 messages of 1..64 bytes and persists until
  kernel restart. `msg_send` copies from user memory and blocks in
  `TASK_BLOCKED_IPC` (`wait=msg-send`) while all 4 slots are full. `msg_recv`
  checks the destination range and blocks (`wait=msg-recv`) while empty; it
  copies up to `len` bytes and returns the copied byte count. Invalid key,
  zero/oversize length, or copy failure returns `-1`.

## User address space

| Constant | Value | Meaning |
| --- | --- | --- |
| `YEE_USER_BASE` | `0x0000008000000000` (512 GiB) | First byte of the user image region |
| `YEE_USER_REGION_SIZE` | `0x200000` (2 MiB) | User virtual region |
| `YEE_USER_STACK_TOP` | `0x0000008000200000` | One past the top of the user stack; initial RSP is 8 below |
| `YEE_USER_STACK_PAGES` | 4 | 16 KiB writable, non-executable stack |
| `YEE_USER_IMAGE_MAX` | `0x10000` (64 KiB) | Maximum flat image / ELF image window |
| `YEE_USER_HEAP_START` | `YEE_USER_BASE + 0x10000` | First heap page virtual address |
| `YEE_USER_HEAP_LIMIT` | `YEE_USER_STACK_TOP - 0x5000` | End of heap (stack guard page follows) |

- Image pages are user RX; stack and heap pages are user RW/NX. The page below
  the stack is unmapped; the heap cannot map it.
- The low 4 GiB kernel identity map is supervisor-only in user page tables.
- `vmm_user_range_ok(pml4, ptr, len, write)` rejects wrapping/outside ranges,
  walks every touched page, requires present+user leaf entries, and requires
  writable for write checks. `copy_from_user`/`copy_to_user` wrap this check and
  open a `stac`/`clac` window when SMAP is active.
- `fork` copies present user pages into a new PML4; `exec` creates a new address
  space from ELF segments plus a fresh stack; `vmm_unmap_page` clears and frees
  heap pages for `brk` shrink.

## Serial markers used by the QA suite

| Marker | Meaning |
| --- | --- |
| `YEEYEEOS_CPU_STATE fpu=xsave sse=on smep=on smap=on avx=on` | Active CPU state at boot (FXSAVE fallback prints `fpu=fxsave ... avx=off`) |
| `YEEYEEOS_ACPI madt=0x... root=xsdt@0x... cpus=... bsp_apic=... bsp_listed=... local_apic=0x... ioapics=... ioapic0=0x... overrides=...` | ACPI RSDP/RSDT/XSDT/MADT parsed; QEMU q35 reports MADT `0xfb78000`, XSDT `0xfb7d0e8`, 1 CPU, 1 IOAPIC, 5 overrides |
| `YEEYEEOS_INTERRUPTS mode=apic timer=lapic hz=100 vector=32 keyboard_gsi=1 keyboard_vector=33 lapic=0x... ioapic=0x... mouse_gsi=12 mouse_vector=34` | Active interrupt path at boot (fallback prints `mode=pic timer=pit`) |
| `YEEYEEOS_APIC ...` | `apic` shell command: ACPI MADT, LAPIC timer calibration, IOAPIC keyboard and PS/2 mouse routes (`mouse_gsi=... mouse_vector=...`), and fallback status |
| `YEEYEEOS_PERCPU_SELFTEST result=PASS` | Boot per-CPU state self-test passed (`%gs:0` self pointer, BSP fields, slot lifecycle) |
| `YEEYEEOS_SPINLOCK_SELFTEST result=PASS` | Boot spinlock self-test passed (trylock, owner, irqsave, timer-IRQ contention) |
| `YEEYEEOS_SPINLOCK_CONTENTION busy=... acquired=... checks=...` | Timer-IRQ probe observed the lock held (`busy`) then acquired (`acquired`); `checks = busy + acquired` |
| `YEEYEEOS_PERCPU present=... online=... max=16 gs_base=0x... current=0` | `percpu` command summary; on `-smp 2`: present=2, online=2, GS base `0x15eac0`; `-smp 4`: present=4, online=4 |
| `YEEYEEOS_PERCPU_CPU id=... apic=... online=... stack_top=0x... irqs=... switches=... timer_ticks=... tss=0x... ist1=0x... ist1_guard=... ipis=... tlb_seq=... resched_ipis=... resched_wakes=... timer_per_tick=... timer_calib_ticks=... timer_calib_counts=... timer_calib_ok=... kernel_dispatches=... last_kernel_slot=... call_ipis=... call_seq=...` | One `percpu` line per slot with per-CPU timer ticks, loaded TSS selector, IST1 stack top, guard state, vector 48 IPI count, TLB sequence, vector 49 reschedule IPI count, count of reschedule IPIs received while idle-waiting, this CPU's LAPIC calibration (counts per system tick, reference ticks, raw measured counts, and success flag), kernel-task dispatch count / last kernel slot, vector 50 call-IPI count, and last delivered global call sequence; on `-smp 2` CPU0 (APIC 0, stack `0x1c6000`, IST1 `0x14e000`) and CPU1 (APIC 1, stack `0xae4000`, IST1 `0x12f000`, zero switches before user tasks exist) are online and service timer IRQs; on `-smp 4` CPU0–3 are online with distinct stacks and IST1 stacks, each CPU has its own calibrated `timer_per_tick`, and the APs show non-zero `resched_ipis`/`resched_wakes` after the user demo; after `ktasks`, CPU1 reports `kernel_dispatches=3` and CPU2/CPU3 report zero; after `callipi`, APs report `call_ipis=17` and `call_seq=17/18/19` while CPU0 stays at zero |
| `YEEYEEOS_SCHED cpu=... switches=... user_dispatches=... last_pid=... resched_ipis=... resched_wakes=... kernel_dispatches=... last_kernel_slot=...` | One `sched` line per CPU; APs show non-zero `user_dispatches`, `switches`, `resched_ipis`, and `resched_wakes` after the `user` demo (BSP reschedule counters stay 0); `kernel_dispatches`/`last_kernel_slot` track non-user dispatches such as kworker on APs under `ktasks`. `sched` also prints `SCHEDULER (multi-CPU, priority + aging)` and task lines with `cpu=` |
| `YEEYEEOS_AP_TRAMPOLINE addr=0x8000 param=0x9000 vector=0x08 size=139` | BSP copied the 139-byte AP trampoline to reserved low page `0x8000` (RX) and uses params at `0x9000` (RW/NX) with SIPI vector `0x08` |
| `YEEYEEOS_AP_ONLINE cpu=... apic=... stack_top=0x... guard=unmapped online_by=ap tss=0x28 ist1=0x... ist1_guard=unmapped timer=32 hz=100 per_tick=...` | An AP entered long mode, applied CPU features, loaded its own GDT/TSS (`ltr 0x28`), shared IDT, and SYSCALL MSRs, calibrated its own LAPIC timer against 10 system ticks, started its periodic timer on vector 32 at the measured rate (`per_tick`), verified CPUID APIC ID and `%gs:0` slot, marked its own slot online, and entered `sched_ap_start()` (pull loop, `sti; hlt` when idle); its 4-page stack has an unmapped guard and its own 4 KiB IST1 stack has an unmapped guard |
| `YEEYEEOS_AP_CALIBRATION cpu=... per_tick=... counts=... ticks=... bsp_per_tick=...` | Per-AP LAPIC calibration result: the AP measured `counts` LAPIC counts over `ticks` system ticks (`per_tick = counts / ticks`); `bsp_per_tick` is the bootstrap CPU's rate for comparison |
| `YEEYEEOS_AP_TIMER cpu=... vector=32 hz=100 irqs=... timer_ticks=... switches=0 per_tick=...` | BSP observed the AP service its own periodic timer IRQs during boot before any user task exists (no context switches yet) at its calibrated `per_tick` |
| `YEEYEEOS_SMP_SELFTEST result=PASS present=... online=... aps_started=... ap_timers=...` | AP startup/timer self-test passed (`-smp 2`: present=2 online=2 aps_started=1 ap_timers=1; `-smp 4`: present=4 online=4 aps_started=3 ap_timers=3; `-smp 1`: present=1 online=1 aps_started=0 ap_timers=0) |
| `YEEYEEOS_SMP_STRESS result=PASS cpus=4 rounds=32 lock_ops=3072 pmm_ops=3072 heap_ops=3072 guard_ops=128 fail=0` | `stress` shell command passed on `-smp 4`: 32 rounds of 24 iterations per CPU of lock/PMM/heap work, 128 guard/unguard operations, zero failures; followed by `SMP STRESS: PASS` |
| `YEEYEEOS_AP_KTASK result=PASS cpus=4 ap_dispatches=3 ap_cpus=1 owner_cpu=1 loops_before=6 loops_after=9` | `ktasks` QA command enabled opt-in AP kernel dispatch, observed three kworker dispatches all on AP1, disabled it, and saw kworker return to CPU0 |
| `YEEYEEOS_AP_KTASK_CPU cpu=... kdisp_delta=... user_delta=...` | Per-AP dispatch deltas observed during `ktasks`; CPU1 shows `kdisp_delta=3` (CPU2 and CPU3 zero) and all user deltas show 0 |
| `YEEYEEOS_SMP_CALLIPI result=PASS cpus=4 aps=3 broadcasts=16 singles=3 callbacks=51 seq_delta=19 bad=0 rejected=4` | `callipi` QA command passed on `-smp 4`: 16 broadcast calls plus one single-target call per AP delivered 51 callbacks, rejected four invalid requests, and observed global sequence delta 19; followed by `SMP CALLIPI: PASS` |
| `YEEYEEOS_PERCPU_CPU ... call_ipis=... call_seq=...` | Per-CPU vector 50 call-IPI arrival count and last delivered global call sequence; after `callipi` APs show `call_ipis=17`, `call_seq=17/18/19`, CPU0 zero |
| `YEEYEEOS_DESKTOP_ENTER mode=preview windows=... width=... height=... panel=... dock=... backbuffer=0x... bytes=... free_before=... mouse=ready\|off accel=burst\|linear\|off` | `desktop [accel=off\|burst\|linear]` command entered the kernel-mode preview, allocated the PMM-backed backbuffer for the GOP geometry, and began keyboard and mouse handling (mouse events queued before entry are flushed); windows start visible in normal state; `accel` is the active cursor acceleration curve (`burst` by default) |
| `YEEYEEOS_DESKTOP_FRAME kind=... frame=... damage_rects=... flushed_pixels=... full_pixels=... pixcheck=...` | Initial preview frame rasterized and flushed the listed damage rectangles/pixel count (one full-screen rectangle, 1,024,000 pixels) to the framebuffer and ran the backbuffer/framebuffer pixel check (`pixcheck=ok`); later frames rasterize only their damage rectangles |
| `YEEYEEOS_DESKTOP_FOCUS prev=... current=... window=... frame=... damage_rects=... flushed_pixels=... focus_changes=...` | TAB, keys 1-4, a left click on a window/dock tile, or focus handoff after minimizing/closing the focused window changed the focused preview window (`current=none` when all windows are hidden); the damage also covers the Launcher window because its tiles mark the focused window |
| `YEEYEEOS_DESKTOP_MOVE window=... x=... y=... dx=... dy=... frame=... damage_rects=... flushed_pixels=... moves=...` | WASD or a title-bar drag moved the focused preview window inside the work area and flushed the merged damage rectangle (ignored while the window is maximized) |
| `YEEYEEOS_DESKTOP_RAISE window=... frame=... damage_rects=... flushed_pixels=...` | A click raised an already-focused, non-top visible window in the dynamic z-order |
| `YEEYEEOS_DESKTOP_MOUSE x=... y=... dx=... dy=... buttons=... frame=... damage_rects=... flushed_pixels=... mouse_events=... raw_dx=... raw_dy=... gain=... wheel=...` | A PS/2 mouse event moved the cursor, clicked, or dragged (buttons bit mask: 1 left, 2 right, 4 middle, 8 side back, 16 side forward); `raw_dx`/`raw_dy` are the pre-acceleration deltas, `gain` is the applied acceleration multiplier from the active curve (always 1 for `off`; `burst` uses 1, 1, 2, 2, 3+ for burst events 0-1, 2-3, 4+; `linear` uses 1, 2, 3+ for burst events 0, 1, 2+), and `wheel` is the signed wheel delta of the packet (positive up; 0 for non-wheel events); cursor old/new rectangles are always added to the damage when the cursor moves (including drags and resizes) and are rasterized and flushed |
| `YEEYEEOS_DESKTOP_WHEEL target=... scroll=... max_scroll=... delta=... frame=... damage_rects=... flushed_pixels=... wheels=... scrolls=...` | A wheel event hit the topmost visible window under the cursor (`target=none` when none): `scroll` is the new row offset clamped to `0..max_scroll` (Explorer has a 16-row list with 9 visible rows and `max_scroll=7`; Settings has a 16-row list with 8 visible rows at the default window height and `max_scroll=8`; other windows report `max_scroll=0`), `delta` is the applied change, `wheels` counts wheel notches and `scrolls` counts scrolls that changed the offset; a zero-delta scroll (including a clamped notch or a window with `max_scroll=0`) produces zero damage and no frame |
| `YEEYEEOS_DESKTOP_SIDE button=back\|forward target=... frame=... damage_rects=... flushed_pixels=... sides=... hist_back=... hist_forward=...` | A 4th/5th side-button press navigated the focus history: `back` popped the previous focused window from the back stack and pushed the current focus onto the forward stack, `forward` did the reverse; `target` is the newly focused and raised window or `none` when the target stack is empty (zero damage, no frame), `sides` counts side-button presses, and `hist_back`/`hist_forward` are the stack depths after the press; side-button presses never count as clicks |
| `YEEYEEOS_DESKTOP_ACCEL prev=... current=... frame=... damage_rects=... flushed_pixels=... accel_cycles=...` | The `C` key cycled the cursor acceleration curve `burst` → `linear` → `off` → `burst`, reset the active burst, and damaged the Settings window when visible (its ACCEL CURVE row shows the new curve); `accel_cycles` counts `C` presses |
| `YEEYEEOS_DESKTOP_CLICK target=... x=... y=... title=... focus=... frame=... damage_rects=... flushed_pixels=... clicks=...` | A left-button press hit-tested the topmost visible `target` (window id, `dock:<id>`, or desktop) at (x,y); `title=1` means the press was on a title bar (also the drag zone); title-bar buttons act on press, dock clicks on hidden windows reopen them, and corner-grip presses report `title=0` with no damage until dragged |
| `YEEYEEOS_DESKTOP_DRAG window=... x=... y=... dx=... dy=... frame=... damage_rects=... flushed_pixels=... drags=...` | A left-button title-bar drag moved the named window to (x,y) by (dx,dy) and flushed merged old/new damage (not started while maximized) |
| `YEEYEEOS_DESKTOP_MINIMIZE window=... frame=... damage_rects=... flushed_pixels=... focus=... minimized=...` | A title-bar minimize button hid the named window; `focus` is the resulting focused window after focus handoff, and the dock tile renders dimmed |
| `YEEYEEOS_DESKTOP_MAXIMIZE window=... x=... y=... w=... h=... frame=... damage_rects=... flushed_pixels=... focus=... maximized=...` | A maximize button filled the work area (8,42,1264,684 at 1280x800), saved the normal geometry, focused/raised the window, and flushed the damage |
| `YEEYEEOS_DESKTOP_RESTORE window=... x=... y=... w=... h=... frame=... damage_rects=... flushed_pixels=... focus=... restores=...` | The maximize/restore button restored the saved normal geometry, focused/raised the window, and flushed the damage |
| `YEEYEEOS_DESKTOP_CLOSE window=... frame=... damage_rects=... flushed_pixels=... focus=... closed=...` | A title-bar close button hid the named window (preview only; no process is terminated); `focus` is the resulting focused window after focus handoff, and the dock tile renders dimmed |
| `YEEYEEOS_DESKTOP_OPEN window=... state=normal\|maximized x=... y=... w=... h=... frame=... damage_rects=... flushed_pixels=... opens=...` | A click on the dock tile of a minimized or closed window reopened it in its saved normal state, focused and raised it, and flushed the damage |
| `YEEYEEOS_DESKTOP_RESIZE window=... x=... y=... w=... h=... dw=... dh=... frame=... damage_rects=... flushed_pixels=... resizes=...` | A left-button drag on the bottom-right corner grip resized the named window by (dw,dh), clamped to the work area and the per-kind minimum size, and flushed merged old/new damage |
| `YEEYEEOS_DESKTOP result=PASS ... mouse_events=... clicks=... drags=... minimizes=... maximizes=... restores=... closes=... opens=... resizes=... raster_pixels=... rastercheck=ok\|fail wheels=... scrolls=... sides=... accel_events=... max_gain=... curve=... accel_cycles=...` | Preview exited cleanly with frame/move/focus/damage counters, backbuffer pixel-check failure count (`bad=0`), PMM free-page counts before/after, mouse event/click/drag plus window-control counters, total `raster_pixels` rasterized under the damage clips (equal to `flushed_pixels` at 1:1), `rastercheck=ok` when the incrementally rasterized backbuffer matched a full-scene redraw at exit (otherwise `bad` increments), wheel notch/scroll-change and side-button counts, the number of mouse moves that received gain above 1 (`accel_events`), the highest gain used (`max_gain`), the active acceleration curve at exit (`curve`), and the number of `C` key cycles (`accel_cycles`) |
| `YEEYEEOS_MOUSE detected=1 protocol=imex\|imps\|standard` | Boot PS/2 mouse probe succeeded (8042 aux port, IRQ12, stream mode); `protocol=imex` means IntelliMouse ID 4 (4-byte packets, wheel + side buttons), `imps` means ID 3 (4-byte packets, wheel only), and `standard` means the 3-byte fallback |
| `[OK] PS/2 mouse IRQ12 online (IOAPIC GSI12 -> vector 34)` | Boot log line for the active PS/2 mouse route |
| `[KERNEL] Stack canary: active (global guard, stack-protector-strong)` | Compiler stack protection and guard initialized |
| `[KERNEL] Kernel W^X active: text=RX rodata=R-NX data=RW-NX; shell + IST stack guards unmapped` | Kernel image permission split and shell/IST guard pages applied |
| `YEEYEEOS_HARDENING_SELFTEST result=PASS` | Boot W^X and kernel-stack guard self-test passed |
| `YEEYEEOS_HARDENING wx text=RX rodata=R-NX data=RW-NX nx=active` / `YEEYEEOS_HARDENING stack_guards shell=unmapped ist=unmapped idle_kworker_user=unmapped ap_ist1=unmapped` | `hardening` shell command status (includes AP IST1 stack guards); ends with `YEEYEEOS_HARDENING_DONE result=PASS` |
| `YEEYEEOS_FAULT_INJECT case=<case> addr=0x<a>` | QA `fault` command injected the named guard, W^X, or NX probe |
| `YEEYEEOS_FAULT_INJECT_RESULT case=<case> survived=1` | Fault probe did not fault (failure for QA fault cases) |
| `YEEYEEOS_KERNEL_PANIC vector=14 name=PAGE FAULT ... error=0x<e>` + `...DETAIL CR2 0x<a>  ERROR 0x<e>` | Injected guard/RX/R-NX/NX fault panicked at expected CR2/error (`0x2` guard, `0x3` read-only, `0x11` NX) |
| `YEEYEEOS_STACK_GUARD_FAIL` + `YEEYEEOS_KERNEL_PANIC vector=software name=kernel stack canary corrupted` | Injected local-buffer overflow caught by `__stack_chk_fail` |
| `[KERNEL] ELF64 loader self-test: PASS` | Malformed ELF header checks passed |
| `[KERNEL] Scheduler priority aging self-test: PASS` | Priority/aging pure-function checks passed |
| `[KERNEL] IPC ready: pipes and message queues; kworker + idle tasks` | IPC pools and kernel tasks initialized |
| `YEEYEEOS_KTHREAD name=kworker ready` | Built-in kernel worker thread ran |
| `YEEYEEOS_PROC_DEMO_START image=<n> bytes pids=1,2,3,4,5,6` | Shell spawned six demo tasks |
| `YEEYEEOS_PROC_FORK parent=<p> pid=<c>` | `fork` created a child |
| `YEEYEEOS_PROC_EXEC pid=<p> entry=0x<e>` | `exec` loaded the embedded ELF64 program |
| `[PROC] spawned pid=... name=... entry=0x...` | Initial task creation record |
| `YEEYEEOS_TASK_BLOCK pid=<p> wait=<channel>` | Task entered a wait state |
| `YEEYEEOS_TASK_WAKE pid=<p> wait=console` | Keyboard IRQ woke a console reader |
| `YEEYEEOS_USER pid=1 fork=ok` / `pipe=ok` / `msg=ok` / `waitpid=ok status=7` | Process/IPC lifecycle markers |
| `YEEYEEOS_USER pid=7 exec=ok` | ELF64 child started through `exec` |
| `YEEYEEOS_USER pid=6 brk=ok` / `brkguard=rejected` / `prio=ok` / `sleep=ok` | Heap guard, priority, and sleep checks |
| `YEEYEEOS_USER pid=1 badptr=rejected` / `badcall=rejected` / `badread=rejected` / `badfd=rejected` | Negative syscall checks |
| `YEEYEEOS_USER pid=5 read=ok line=hi` | Blocking console read delivered input |
| `YEEYEEOS_USER pid=<1|2> step=<0..4> tick=<n>` | Syscall-driven step with 100 Hz system tick |
| `YEEYEEOS_USER pid=<1|2> sse=ok` / `avx=ok` | XMM0/1 and YMM2 values survived preemption/yield |
| `YEEYEEOS_PROC_FAULT pid=<n> vector=<v> rip=0x<r> cr2=0x<a> error=0x<e>` | Ring-3 fault (PIDs 3 RX write `0x7`, 4 NX `0x15`) |
| `YEEYEEOS_PROC_EXIT pid=<n> status=<s> ticks=<n>` | Clean exit (`pid=7 status=7`; healthy PIDs 1,2,5,6 status 0) |
| `YEEYEEOS_PROC_DONE spawned=7 exited=5 faults=2 free_pages=<n>` | Shell finished the demo and reaped zombies |

## Limits

- 16 calls; no `open`, file-backed close, `mmap`, `dup`, signals, timeouts,
  nonblocking console input, shared memory, or `uname`-style calls.
- `exec` accepts only embedded program id 1; no path, argv/env, dynamic linking,
  or YEF loading. `fork` uses eager page copy, not copy-on-write.
- `read`/`write` cap at 256 bytes; console input has no line editing or echo.
- Pipes are limited to 8 objects of 256 bytes; message queues to 8 keys x 4
  slots x 64 bytes.
- User tasks and their syscalls run on any online CPU: APs pull READY ring-3
  tasks from the shared run queue and use per-CPU TSS RSP0, syscall stacks, and
  FPU state. One global IRQ-safe scheduler lock (`g_sched_lock`) covers task/
  fd/IPC-state/keyboard/console state and is held across context switches,
  with leaf locks for serial, log, PMM, heap, IPC pools, IPI/TLB, and shared
  identity-map mutators (`g_vmm_lock`, lock order `g_vmm_lock` → `g_ipi_lock` →
  `g_stress_lock`/`g_pmm_lock`/`g_kheap_lock`). Shell and the global idle task
  stay on CPU0, which owns the system tick and keyboard; the opt-in
  `sched_set_ap_kernel_dispatch()` path (`ktasks` QA command/suite) also lets
  APs run READY non-shell kernel tasks such as kworker while enabled (off by
  default, kworker only). Kernel tasks are not preempted. Each AP calibrates
  its own LAPIC timer against the 100 Hz system tick (10 ticks) and reports
  the result in `percpu`. Vector 49 reschedule IPIs wake idle APs when a user
  task (or kworker with AP kernel dispatch enabled) becomes READY; the handler
  only counts the IPI and sends EOI, so it does not preempt a running task.
  Vector 50 call-function IPIs (`smp_call_function_all()`, `smp_call_function_cpu()`)
  run one callback per target in interrupt context with interrupts disabled;
  callbacks must be short, non-blocking, and must not call call-IPI APIs or
  wait on locks held by the initiator. There is no cross-CPU kernel preemption,
  asynchronous call queue, or nested call IPI.
  The bounded `stress` shell command/suite exercises cross-CPU lock, PMM, heap,
  and TLB-guard paths (32 rounds × 24 iterations × 4 CPUs = 3,072
  lock/PMM/heap ops and 128 guard ops; 5/5 checks on `-smp 4`); it is not a
  continuous fuzzer, and per-process page-table mutations are not covered by
  `g_vmm_lock`.
  User GS/TLS is reserved and unsupported (no `swapgs`). The numeric ABI is a
  0.3.0 preview and may change.
- Desktop preview is kernel-mode only (`-smp 1` tested); preview-level
  minimize/maximize/restore/close, corner-grip resize, and dock reopen act only
  on the four static preview windows (no real application termination). PS/2
  mouse input uses IntelliMouse 4-byte packets when the boot probe negotiates
  IMEX (wheel + side buttons, tested in QEMU) or IMPS (wheel only), otherwise
  standard 3-byte packets. Wheel scrolling only changes the static preview
  lists (Explorer clamped to rows 0..7, Settings clamped to rows 0..8; other
  windows are a zero-damage no-op), horizontal scroll/tilt is ignored, and
  side buttons navigate only the preview's focus history (16-entry back and
  forward stacks over visible preview windows; an empty stack is a zero-damage
  no-op and never a click). Cursor acceleration selects `desktop
  accel=off|burst|linear` (default burst: gain 1 on the first two packets, 2 on
  the next two, 3 from the fifth packet in a 160 ms tick window; linear: 1, 2,
  3 from the second and third packet; off: always 1; reset by pause, wheel, or
  button change); the `C` key cycles the curve in the preview and only the
  static Settings ACCEL CURVE row reflects it (no persisted configuration or
  sensitivity setting). Limits: no absolute tablet, USB/touchpad input,
  hotplug, real desktop applications, filesystem, or user-space toolkit; the
  IntelliMouse probe sequence assumes a QEMU-compatible 8042 auxiliary port.
