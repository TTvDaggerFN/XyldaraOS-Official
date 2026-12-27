# YeeYeeOS System Call Interface (0.2.0)

The user/kernel contract for 0.2.0 lives in
[`shared/yee_syscall.h`](../shared/yee_syscall.h). This document describes the
implemented calls and the rules the kernel enforces. The interface is an early
preview and may change in later milestones.

## Calling convention

YeeYeeOS uses the x86-64 `syscall` instruction:

| Item | Register |
| --- | --- |
| System call number | `rax` |
| Arguments 1–6 | `rdi`, `rsi`, `rdx`, `r10`, `r8`, `r9` |
| Return value | `rax` (negative values indicate an error) |
| Clobbered by `syscall`/`sysret` | `rcx` (user RIP), `r11` (user RFLAGS) |

- The kernel preserves all general registers except `rax`, `rcx`, and `r11` as
  seen by the caller.
- `rcx` and `r11` are overwritten by the CPU on `syscall`; the kernel restores
  them on `sysret` (`rcx` becomes the saved return RIP and `r11` the saved
  RFLAGS).
- `FMASK` clears IF, TF, DF, and AC on entry. Interrupts are disabled while the
  kernel handles a call. A call yields the CPU by calling `YEE_SYS_YIELD`,
  `YEE_SYS_EXIT`, faulting, or blocking inside `YEE_SYS_READ`.
- There is no `errno` and no partial-success reporting. Failures return `-1`.

A minimal wrapper:

```asm
/* ssize_t yee_write(long fd, const void *buf, size_t len) */
yee_syscall3:
    movq $1, %rax          /* YEE_SYS_WRITE */
    syscall
    ret
```

The user program also needs a stack that is valid for its calls; the kernel
starts it with RSP = `YEE_USER_STACK_TOP - 8` and RFLAGS = `0x202` (IF set).

## Calls

| Number | Name | Signature | Return |
| ---: | --- | --- | --- |
| 0 | `YEE_SYS_EXIT` | `long exit(int status)` | Does not return |
| 1 | `YEE_SYS_WRITE` | `long write(long fd, const void *buf, size_t len)` | Bytes written, or `-1` |
| 2 | `YEE_SYS_YIELD` | `long yield(void)` | `0` |
| 3 | `YEE_SYS_GETPID` | `long getpid(void)` | Current PID (>= 1 for user tasks) |
| 4 | `YEE_SYS_TICKS` | `long ticks(void)` | PIT ticks since boot, truncated to `long` |
| 5 | `YEE_SYS_READ` | `long read(long fd, void *buf, size_t len)` | Bytes read, or `-1` |

`YEE_SYSCALL_COUNT` is 6.

### `YEE_SYS_EXIT` (0)

`rdi` is the exit status (low 32 bits stored). The kernel marks the calling task
a zombie, records the status, logs
`YEEYEEOS_PROC_EXIT pid=<pid> status=<status> ticks=<ticks>`, wakes the shell if
no runnable user task remains, and schedules another task. The call never
returns. There is no parent to receive the status yet.

### `YEE_SYS_WRITE` (1)

- `rdi` must be 1 or 2 (stdout or stderr; both go to COM1 serial). Any other
  descriptor returns `-1`.
- `rsi` is a user pointer, `rdx` the byte count.
- `len == 0` returns `0` without touching the pointer.
- `len > 256` returns `-1`.
- The entire range `[buf, buf + len)` must be present, user-accessible pages in
  the current process's page tables. `copy_from_user()` checks this with
  `vmm_user_range_ok()` before reading, and opens a `stac`/`clac` window around
  the copy when SMAP is active. On failure it returns `-1`.
- On success the bytes are copied into a kernel buffer, written to COM1, and the
  call returns `len`. Output is not line-buffered and is not echoed to the
  framebuffer console.

### `YEE_SYS_YIELD` (2)

Voluntarily gives up the CPU to the next ready task in round-robin order. The
caller becomes ready again with a fresh 2-tick slice and resumes after the
syscall with return value `0`. If the caller is the only runnable task, it
continues immediately.

### `YEE_SYS_GETPID` (3)

Returns the caller's process ID. User PIDs start at 1 and increase monotonically
across spawns since boot. PID 0 is reserved for the kernel shell task and is
never returned to user code.

### `YEE_SYS_TICKS` (4)

Returns the PIT tick counter (100 Hz, so one tick is 10 ms in nominal time). The
value wraps only after a very long uptime and is truncated to 64-bit signed
`long` on return. Ticks advance only while interrupts are enabled; kernel code
and syscall handlers run with interrupts disabled, so long kernel operations can
delay the counter.

### `YEE_SYS_READ` (5)

- `rdi` must be 0 (console input from the PS/2 keyboard queue). Any other
  descriptor returns `-1`.
- `rsi` is a user destination pointer, `rdx` the byte count.
- `len == 0` returns `0`. `len > 64` returns `-1`.
- Before blocking, the kernel checks that `[buf, buf + len)` is a present,
  user-accessible, writable range with `vmm_user_range_ok(..., write=1)`. An
  invalid range returns `-1` and does not block.
- If the keyboard queue is empty, the calling task enters
  `TASK_BLOCKED_CONSOLE`, logs `YEEYEEOS_TASK_BLOCK pid=<pid> wait=console`, and
  yields to another runnable task (or back to the shell task, which idle-waits
  with interrupts enabled). A keyboard IRQ that queues a byte marks each blocked
  console reader `READY` and logs `YEEYEEOS_TASK_WAKE pid=<pid> wait=console`.
- The call returns after at least one byte is available, with up to `len`
  queued bytes as a short read. Newline is delivered as `0x0A`; the kernel does
  no line editing, echo, or newline translation.
- Bytes are copied with `copy_to_user()` (range re-validated; `stac`/`clac`
  window when SMAP is active). The call returns the byte count, or `-1` if the
  final range check fails.
- There is no timeout, signal interruption, or nonblocking mode. A reader can
  wait indefinitely, and multiple readers share one keyboard queue.

### Unknown calls

Any other number logs `[SYSCALL] pid=<pid> unknown syscall <n>` and returns
`-1`. It does not stop the process.

## User address space

| Constant | Value | Meaning |
| --- | --- | --- |
| `YEE_USER_BASE` | `0x0000008000000000` (512 GiB) | First byte of the user image region |
| `YEE_USER_REGION_SIZE` | `0x200000` (2 MiB) | Reserved user virtual region |
| `YEE_USER_STACK_TOP` | `0x0000008000200000` | One past the top of the user stack; initial RSP is 8 below this |
| `YEE_USER_STACK_PAGES` | 4 | 16 KiB writable, non-executable stack |
| `YEE_USER_STACK_BYTES` | `0x4000` | Stack size |
| `YEE_USER_IMAGE_MAX` | `0x10000` (64 KiB) | Maximum flat image size accepted by the kernel |

- Image pages (from `YEE_USER_BASE` upward) are present, user, read-only, and
  executable (RX). Writes fault.
- Stack pages (`YEE_USER_STACK_TOP - 16 KiB` to `YEE_USER_STACK_TOP`) are
  present, user, writable, and non-executable (RW/NX, when the CPU reports NX).
  Execution faults; the page directly below the stack is unmapped.
- Everything else in the user region is unmapped.
- The low 4 GiB kernel identity map is supervisor-only in user page tables.
  User code cannot read, write, or execute kernel addresses, and the kernel
  verifies every user pointer it accepts.

## Validation rules for pointers

`copy_from_user(dst, user_src, len)` and `copy_to_user(user_dst, src, len)`
wrap `vmm_user_range_ok(pml4, ptr, len, write)` (read validation for the first,
write validation for the second) and copy inside a `stac`/`clac` window when
SMAP is active. `write` exercises `copy_from_user` and `read` exercises
`copy_to_user`.

`vmm_user_range_ok(pml4, ptr, len, write)`:

1. Returns false for a null PML4. Returns true for a zero-length range.
2. Rejects a range that wraps the 64-bit address space or extends outside
   `[YEE_USER_BASE, YEE_USER_BASE + YEE_USER_REGION_SIZE)`.
3. Walks the current process's PML4/PDPT/PD/PT for every page touched by the
   range. Each table entry must have the present and user bits set; huge-page
   entries and non-present entries are rejected.
4. When `write` is nonzero, the leaf entry must also have the writable bit.
   Any page that fails the check causes a false result.

For `copy_from_user` (used by `write`), `write` is passed as 0 because the kernel
only reads from the user buffer; `copy_to_user` passes 1 so every page must be
writable. No new mappings are created. A pointer that is valid only in another
process does not pass because the check uses the current task's PML4 and CR3 is
loaded with that PML4 while the task runs.

## Serial markers used by the QA suite

| Marker | Meaning |
| --- | --- |
| `YEEYEEOS_CPU_STATE fpu=xsave sse=on smep=on smap=on avx=on` | Active CPU state hardening at boot (fields reflect CPUID, XCR0, and CR4; FXSAVE fallback prints `fpu=fxsave` and `avx=off`) |
| `YEEYEEOS_PROC_DEMO_START image=<n> bytes pids=<a>,<b>,<c>,<d>,<e>` | Shell spawned five tasks |
| `[PROC] spawned pid=... name=... entry=0x... user_rsp=0x... kstack=0x... cr3=0x...` | Per-task creation record |
| `[SYSCALL] pid=1 unknown syscall 99` | Unknown syscall logged |
| `YEEYEEOS_USER pid=1 badptr=rejected` | Bad write pointer returned `-1` |
| `YEEYEEOS_USER pid=1 badcall=rejected` | Unknown syscall returned `-1` |
| `YEEYEEOS_USER pid=1 badread=rejected` | Bad read destination returned `-1` without blocking |
| `YEEYEEOS_USER pid=5 read-wait` | Console reader is about to block in `read` |
| `YEEYEEOS_TASK_BLOCK pid=5 wait=console` | Task entered `TASK_BLOCKED_CONSOLE` |
| `YEEYEEOS_TASK_WAKE pid=5 wait=console` | Keyboard IRQ queued input and marked the reader `READY` |
| `YEEYEEOS_USER pid=5 read=ok line=hi` | `read` returned input and `copy_to_user` delivered it |
| `YEEYEEOS_USER pid=<1\|2> step=<0..4> tick=<n>` | Syscall-driven step, with PIT tick |
| `YEEYEEOS_USER pid=<1\|2> sse=ok` | XMM0/XMM1 values survived preemption/yield (`sse=corrupt` would fail QA) |
| `YEEYEEOS_USER pid=<1\|2> avx=ok` | YMM2 256-bit value survived preemption/yield (`avx=skip` without AVX, `avx=corrupt` on mismatch) |
| `YEEYEEOS_PROC_FAULT pid=<n> vector=<v> rip=0x<r> cr2=0x<a> error=0x<e>` | Ring-3 fault; `cr2` is 0 when not applicable |
| `YEEYEEOS_PROC_EXIT pid=<n> status=<s> ticks=<n>` | Clean exit through `YEE_SYS_EXIT` |
| `YEEYEEOS_PROC_DONE spawned=<n> exited=<n> faults=<n> free_pages=<n>` | Shell finished and reaped zombies |

The two fault tests expect `vector=14` (page fault), `error=0x7` for the RX code
write (`P=1, W=1, U=1`) and `error=0x15` for the NX stack execution
(`P=1, U=1, I/D=1`). `YEEYEEOS_USER pid=3 fault-test-survived` and the matching
`nx-test-survived` line must **not** appear.

## Limits and future work

- Six calls exist. There is no `open`, `close`, `mmap`, `brk`, `fork`, `exec`,
  `waitpid`, signal, or IPC call.
- No file descriptor table: descriptor 0 is console read; descriptors 1 and 2
  are serial-write constants, not objects.
- `write` is capped at 256 bytes per call and writes only to COM1. `read` is
  capped at 64 bytes, reads only the keyboard queue, and has no timeout,
  nonblocking mode, or line editing.
- Handlers run with interrupts disabled. `yield`, `exit`, and a blocking
  `read(0, ...)` reschedule; no other wait channels or timeouts exist.
- `copy_from_user`/`copy_to_user` are the checked copy helpers; `write` uses
  `copy_from_user` and `read` uses `copy_to_user`. See [SECURITY.md](SECURITY.md).
- No 32-bit compatibility calls, no vsyscall/vDSO page, no syscall restart
  semantics, no seccomp-style filtering, and no per-syscall audit beyond the
  unknown-number log line.
- The numeric ABI is a 0.2.0 preview and may change when more calls are added.
