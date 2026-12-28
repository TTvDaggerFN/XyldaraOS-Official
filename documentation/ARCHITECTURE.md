# YeeYeeOS Architecture (0.3.0 Developer Preview)

This document describes how YeeYeeOS 0.3.0 is put together. It is written from
the source and from what has been run under QEMU + OVMF. Anything marked
"planned" is not implemented.

## Design rules

- YeeYeeOS is an original kernel and bootloader. It contains no Linux, Windows
  NT, or XNU kernel code.
- C17 and GNU x86-64 assembly only. No hosted runtime, no libc, no external
  kernel libraries.
- The boot chain is custom from the first instruction: a PE32+ UEFI application
  loads a custom ELF64 kernel and passes a `BootInfo` structure.
- The kernel owns memory, interrupts, CPU tables, paging, and processes. It does
  not return to firmware after handoff.
- Builds are reproducible from a fixed `SOURCE_DATE_EPOCH`.

## Boot chain

```text
OVMF firmware
  -> El Torito EFI boot image (FAT12) -> \EFI\BOOT\BOOTX64.EFI  (PE32+, 23,154 bytes)
     -> GOP mode 1280x800, splash, boot.cfg (kernel path, cmdline, delay 800 ms)
     -> read \EFI\YEEYEE\kernel.elf (198,472 bytes), validate ELF64, load at 0x100000
     -> capture UEFI memory map (122 entries x 48 bytes), RSDP 0xfb7e014
     -> ExitBootServices, disable firmware W^X as needed, jump to entry 0x100000
        in long mode with the SysV ABI: RDI = BootInfo *, RSI = magic
  -> kernel _start (kernel/arch/x86_64/arch.S)
     -> kernel_main(BootInfo *) (kernel/core/kmain.c)
```

`shared/bootinfo.h` defines `BootInfo` version 1. The kernel copies it into its
own storage and verifies the magic and version before using it.

## Kernel core

`kmain.c` brings the system up in this order:

1. Serial and framebuffer console, kernel log ring buffer, boot banner.
2. Private kernel page tables: 4 GiB identity map initially using 2 MiB pages;
   load CR3.
3. CPUID feature detection (NX, SYSCALL, FXSR/SSE, SMEP, SMAP), EFER.NXE,
   CR0.WP, CR0.EM/TS clear and CR4.OSFXSR/OSXMMEXCPT/SMEP/SMAP enablement,
   read-only legacy PCI inventory, framebuffer geometry checks.
4. GDT + TSS + guarded IST1, IDT stubs and 256-entry IDT. Install the bootstrap
   CPU's per-CPU area in `IA32_GS_BASE` (`percpu_init_bsp`).
5. PMM init/self-test, boot serial hardware-inventory markers.
6. Kernel hardening: split the identity map to 4 KiB pages with W^X, clear the
   shell and IST1 guard pages. Parse the ACPI RSDP → RSDT/XSDT → MADT, emit
   `YEEYEEOS_ACPI`, and register each stored MADT CPU APIC ID as a per-CPU slot
   (CPU0 online; MADT APs offline until step 8).
7. Kernel heap (128 KiB) self-test; IPC and scheduler init (clear idle/kworker
   guard pages); hardening self-test.
8. PIC remap, PIT at 100 Hz, PS/2 keyboard, PS/2 mouse probe (8042 aux port,
   IRQ12). With MADT/LAPIC/IOAPIC present, calibrate the LAPIC timer against
   five PIT ticks while LINT0 stays ExtINT, route IOAPIC GSI1 to vector 33
   (keyboard) and GSI12 to vector 34 (mouse), unmask PIC IRQ12 for fallback,
   mask the 8259 PIC, and start the 100 Hz periodic LAPIC timer on vector 32;
   otherwise keep PIC/PIT. Enable interrupts.
   Run the per-CPU-state and spinlock boot self-tests (the spinlock test waits
   for timer IRQs), then start MADT application processors with INIT/SIPI
   (`smp_start_aps()`), which prepares per-AP GDT/TSS/IST1 tables and waits for
   each AP's own LAPIC timer to deliver two IRQs; boot fails if any registered
   CPU is not online or its timer does not tick. Each AP enables CPU features
   and SYSCALL MSRs, then enters `sched_ap_start()`, its scheduler idle loop
   that pulls READY ring-3 tasks (and AP-eligible kernel tasks when opt-in AP
   kernel dispatch is enabled) from the shared run queue.
9. Shell task 0 becomes the running task on CPU0.

There is no dynamic kernel module loader. Every kernel component is linked into
`kernel.elf`.

## CPU tables and entry mechanisms

### GDT and TSS (`kernel/arch/x86_64/gdt.c`)

| Selector | Use |
| --- | --- |
| `0x00` | Null |
| `0x08` | Ring-0 code (64-bit) |
| `0x10` | Ring-0 data |
| `0x18` | Ring-3 data (`0x1B` with RPL 3) |
| `0x20` | Ring-3 code (`0x23` with RPL 3) |
| `0x28` | 16-byte 64-bit available TSS descriptor |

Every CPU's TSS holds RSP0 (that CPU's current task kernel stack top), an IST1
stack pointer pointing to the top of its own 4 KiB stack, and an I/O map base
set to the TSS size so ring-3 port I/O is denied. `gdt_set_rsp0_cpu(cpu, top)`
updates the current CPU's TSS on every task switch (and initialisation), so a
ring-3 task on an AP enters the kernel on its own kernel stack. `ltr` loads
selector `0x28` on each CPU. Each application processor gets its own GDT copy
(same code/data selectors), its own 64-bit TSS (RSP0 = current task stack top
when running, idle top otherwise; IST1 = top of its own 4 KiB stack, with the
4 KiB page below it unmapped), and runs `ltr 0x28`;
`gdt_prepare_ap()` builds the table and unmaps the guard on the BSP before
SIPI, and `gdt_ap_install()` loads the AP's table. `gdt_ist_top_va()`,
`gdt_ap_ist_guard_va()`, and `gdt_ap_ist_guards_ok()` report BSP/AP IST1 state;
`percpu` prints each CPU's `tss`, `ist1`, and `ist1_guard`.

Vector 8 (double fault) uses IST1 on every CPU. Guard settings are fault-tested
for the BSP; the double-fault path itself and AP exception injection are **not
yet exercised by an automated test**. Other exceptions use the current
RSP0/stack without a dedicated IST.

### SYSCALL/SYSRET MSRs (`kernel/syscalls/syscall.c`)

- `EFER.SCE` is set when CPUID reports SYSCALL/SYSRET support.
- `STAR = (0x10 << 48) | (0x08 << 32)`: SYSCALL loads CS=0x08, SS=0x10; SYSRET
  loads SS=0x1B, CS=0x23.
- `LSTAR` points at `syscall_entry` (`kernel/syscalls/syscall_entry.S`).
- `FMASK = 0x40700` clears IF, TF, DF, and AC on entry. Interrupts stay disabled
  inside the syscall handler; SYSRET restores user RFLAGS from R11.
- `syscall_init()` loads these MSRs on CPU0 and again on every AP through
  `cpu_enable_ap_features()`/`ap_entry_c()`. `syscall_entry.S` reads the
  per-CPU syscall kernel-stack top and temporary user RSP through `%gs`
  (offsets 16 and 24), so each CPU and task switches stacks correctly.

### IDT and exceptions (`kernel/interrupts/idt.c`)

The IDT has 256 entries built from assembly stubs in `isr.S`. Each stub pushes a
uniform `Registers` frame. Dispatch rules:

- Ring-3 exception or page fault: log `YEEYEEOS_PROC_FAULT pid=... vector=...
  rip=... cr2=... error=...`, mark that task a faulted zombie, and schedule the
  next runnable task. The faulting process is never resumed.
- Kernel-mode exception: panic with vector, name, RIP, error code, CS, RFLAGS,
  and registers; print the report to serial and the framebuffer and halt.
- Every hardware IRQ vector `< 48` increments the current CPU's per-CPU IRQ
  counter (`percpu_note_irq()`) before dispatch.
- APIC mode (`mode=apic`): vector 32 is the periodic LAPIC timer. On every CPU
  it increments that CPU's `timer_ticks`, sends its LAPIC EOI, and calls
  `sched_timer_irq(regs)`: CPU0 advances the system tick, wakes sleepers, and
  ages waiters (`timer_tick()`), and any CPU preempts its current ring-3 task
  when its 2-tick slice expires or returns to the AP pull loop. On CPU0 it also
  runs `spinlock_irq_probe()`. Vector 33 is the IOAPIC keyboard on CPU0
  (`keyboard_irq()`, LAPIC EOI; an AP only sends EOI), and vector 34 is the
  IOAPIC PS/2 mouse on CPU0 (`mouse_irq()`, LAPIC EOI); vector 47 is the LAPIC
  spurious vector and is ignored without EOI.
- PIC fallback mode (bootstrap CPU only): IRQ0 (PIT) runs
  `spinlock_irq_probe()`, increments `timer_ticks`, then `pit_irq()`, sends the
  PIC EOI, then calls `sched_timer_irq(regs)`; IRQ1 (PS/2 keyboard)
  pushes bytes into the keyboard queue and wakes console readers via
  `sched_console_input_locked()`, and IRQ12 (PS/2 mouse) reads aux bytes into
  the mouse event queue.

### ACPI MADT, LAPIC, and IOAPIC (`acpi.c`, `apic.c`)

`acpi_init()` validates the RSDP signature and checksums, selects the XSDT or
RSDT, validates each table checksum and length against the 4 GiB identity map,
and parses MADT entries for enabled processor local APICs, the LAPIC base
(including the type-5 64-bit override), I/O APICs, and interrupt source
overrides. The result is kept in `AcpiInfo` (`acpi_info()`), and
`YEEYEEOS_ACPI` records it at boot.

`apic_timer_calibrate_start()` enables the LAPIC through `IA32_APIC_BASE`,
confirms the LAPIC ID matches CPUID's initial APIC ID, masks unused LVT inputs,
keeps LINT0 in ExtINT mode so legacy PIC interrupts still pass, and starts an
unmasked one-shot LAPIC count at maximum initial value (no interrupt can arrive
during the 50 ms calibration window). After five PIT ticks,
`apic_timer_calibrate_finish()` reads the current count, divides by the elapsed
PIT ticks, masks all IOAPIC entries, routes keyboard IRQ1 (via any MADT
override, usually GSI1) to vector 33 and mouse IRQ12 (via any MADT override,
usually GSI12) to vector 34 for the bootstrap LAPIC, masks the 8259 PIC, and
starts the periodic LAPIC timer on vector 32. If startup, calibration,
or the three-tick post-switch check fails, the PIC/PIT path stays active. The
bootstrap CPU owns the system tick (`timer_tick()`), sleeper wakeups, aging,
and the keyboard and mouse IRQ routes; every CPU can schedule ring-3 tasks. Enabled MADT CPU APIC
IDs are stored (up to 16), registered as per-CPU slots, and extra CPUs are
started by `smp_start_aps()` after boot self-tests. Each started AP calls
`apic_ap_start(&per_tick, &counts, &ticks)`, which enables its own LAPIC
(`IA32_APIC_BASE`, TPR 0, SVR vector 47), confirms LAPIC ID equals CPUID APIC
ID, aligns a one-shot maximum-count measurement with a system tick edge
(`pit_ticks_peek()`), counts for 10 system ticks on its own LAPIC, computes its
own counts-per-tick rate, and starts its periodic vector 32 timer at that
rate. `counts / ticks` is its `timer_per_tick`; the AP records the measured
rate, counts, ticks, and success flag in its `CpuState` and logs
`YEEYEEOS_AP_CALIBRATION` from the BSP once its timer ticks.

### SMP groundwork: spinlocks and per-CPU state (`spinlock.c`, `percpu.c`)

- **Spinlocks (`Spinlock`):** a 32-bit `locked` word and a diagnostic `owner`
  CPU ID. `spin_lock()` uses `xchgl` test-and-set with a test-and-test-and-set
  pause loop; `spin_trylock()`, `spin_unlock()`, `spinlock_init()`, and
  `SPINLOCK_INIT` are provided. `spin_lock_irqsave()` disables local interrupts
  before taking the lock and returns RFLAGS; `spin_unlock_irqrestore()` releases
  and restores them. The 100 Hz tick counter is protected by `g_tick_lock`:
  `timer_tick()` takes it from the timer IRQ path, `pit_ticks()` uses the
  IRQ-safe read, and `pit_init()` resets the counter under the lock. Leaf
  IRQ-safe locks protect serial output (`g_serial_lock`), the kernel log ring
  (`g_log_lock`), the PMM bitmap and page counts (`g_pmm_lock`), the kernel
  heap (`g_kheap_lock`), the PS/2 mouse event queue (`g_mouse_lock`), and the
  shared identity-map mutators (`g_vmm_lock`);
  `g_sched_lock` covers the shared scheduler/task/descriptor/IPC-state/keyboard/
  console state (see Tasks and scheduler). `g_vmm_lock` nests over `g_ipi_lock`
  (TLB shootdown) and `g_pmm_lock` (2 MiB split allocation). During the `stress`
  command, `g_ipi_lock` is held across the stress workers, which take
  `g_stress_lock`, `g_pmm_lock`, and `g_kheap_lock`; lock order is
  `g_vmm_lock` → `g_ipi_lock` → `g_stress_lock`/`g_pmm_lock`/`g_kheap_lock`.
- **Contention self-test:** with interrupts enabled and the timer online,
  `spinlock_self_test()` checks trylock failure while held, owner recording,
  IF save/restore, then holds a stack-local lock with interrupts enabled so the
  timer IRQ probe calls `spin_trylock()` on the same lock. It waits until one
  probe observes the lock held (`busy`) and a later probe acquires it
  (`acquired`), then prints `YEEYEEOS_SPINLOCK_CONTENTION`. This is real IRQ
  contention on one CPU. After APs are online, `spinlock_xcpu_self_test()`
  runs with BSP interrupts disabled: it holds a probe lock while an IPI barrier
  makes every AP's vector 48 handler try the lock (all must fail), releases it,
  and sends a second barrier (all must acquire). It prints
  `YEEYEEOS_SPINLOCK_XCPU_CONTENTION busy=... acquired=... checks=... cpus=...`
  (on `-smp 4`: `busy=3 acquired=3 checks=6 cpus=4`; on `-smp 2`: `busy=1
  acquired=1 checks=2 cpus=2`; on `-smp 1`: `cpus=1 skipped=1`). The probe
  counters are updated atomically.
- **Per-CPU state (`CpuState`, `g_cpus[16]`, 64-byte aligned):** the bootstrap
  CPU writes `IA32_GS_BASE` (`MSR 0xC0000101`) to `&g_cpus[0]` after GDT/IDT
  setup. The first field is `self`, so `percpu_current()` reads `%gs:0` to find
  the current `CpuState` without a global CPU index. Fields: `self`,
  `kernel_stack_top`, `syscall_kstack_top` (offset 16), `syscall_tmp_rsp`
  (offset 24), `current_slot` (offset 32, `PERCPU_SLOT_NONE` when idle),
  `irq_count`, `context_switches`, `timer_ticks`, `ipi_count`, `tlb_seq`,
  `user_dispatches`, `last_pid`, `cpu_id`, `apic_id`, `present`, `online`,
  `tss_selector`, `idle_waiting`, `resched_ipis`, `resched_wakes`,
  `timer_per_tick`, `timer_calib_counts`, `timer_calib_ticks`,
  `timer_calib_ok`, `kernel_dispatches`, and `last_kernel_slot` (192 bytes of
  fields incl. padding; 192-byte stride, 64-byte aligned; `percpu.c`
  static-asserts the stride and GS offsets used by `syscall_entry.S`).
  `percpu_note_irq()` and `percpu_note_timer_tick()` atomically increment
  `irq_count` and `timer_ticks` in interrupt dispatch; `percpu_note_context_switch()`
  updates `kernel_stack_top`, `syscall_kstack_top`, `current_slot`, and
  increments `context_switches` in `switch_to()`; scheduler init/first-entry
  paths also set the kernel stack top. `percpu_note_user_dispatch()` records
  `user_dispatches` and `last_pid`; `percpu_note_kernel_dispatch()` records
  `kernel_dispatches` and `last_kernel_slot` for non-user task dispatches.
  Vector 48 IPIs atomically increment
  `ipi_count` and release-store `tlb_seq`; vector 49 reschedule IPIs increment
  `resched_ipis` and, when `idle_waiting` is set, `resched_wakes`.
  `percpu_record_timer_calibration(cpu_id, per_tick, counts, ticks)` stores each
  CPU's measured LAPIC rate and sets `timer_calib_ok`; `percpu_self_test()`
  checks the BSP's recorded rate against `apic_timer_per_tick()` when APIC mode
  is active.
- **Slot lifecycle and MADT registration:** `percpu_prepare_cpu(apic_id)`
  returns an existing matching slot or allocates the first free slot as present
  and offline; `percpu_mark_online()`, `percpu_mark_offline()`,
  `percpu_release_cpu()`, and count/lookup helpers manage slots.
  `percpu_register_madt_cpus()` reserves slots for all stored MADT enabled CPU
  APIC IDs. Slot 0 is the bootstrap CPU; a duplicate APIC ID maps to the
  existing slot. MADT APs start offline; `smp_start_aps()` brings them online
  and each AP marks its own slot online.
- **Shell and boot tests:** `percpu` prints present/online counts, `IA32_GS_BASE`,
  and one line per slot (including `timer_ticks`, `tss`, `ist1`, `ist1_guard`)
  plus lines with `ipis`, `tlb_seq`, `resched_ipis`, `resched_wakes`,
  `kdisp`/`kslot`, `call_ipis`/`call_seq`, and
  `timer_per_tick`/`timer_calib_ticks`/`timer_calib_counts`/`timer_calib_ok`,
  followed by `YEEYEEOS_PERCPU` and `YEEYEEOS_PERCPU_CPU` markers (ending with
  `ipis=... tlb_seq=... resched_ipis=... resched_wakes=... timer_per_tick=...
  timer_calib_ticks=... timer_calib_counts=... timer_calib_ok=...
  kernel_dispatches=... last_kernel_slot=... call_ipis=... call_seq=...`);
  `status` prints `cpu: N online of M per-CPU slot(s)`. `percpu_self_test()` checks the
  `%gs:0` self pointer and BSP fields (including TR `0x28`), duplicate prepare
  behavior, and (when a free slot exists) a synthetic APIC `0xFE` slot that is
  prepared, marked online/offline, and released.
- **Limits:** there is no `swapgs`. The kernel reserves GS base in both ring 0
  and ring 3, so user-mode GS/TLS is unsupported. CPU0 owns the system tick and
  keyboard; every CPU runs scheduler code, and APs pull READY ring-3 tasks.
  Shell and the global idle task stay on CPU0; the opt-in
  `sched_set_ap_kernel_dispatch()` path (`ktasks` QA command) also lets APs run
  READY non-shell kernel tasks such as kworker while enabled (off by default).
  One global scheduler lock is held across context switches. Each AP
  calibrates its own LAPIC timer against the 100 Hz system tick. Wake paths
  send vector 49 reschedule IPIs to idle APs when user work (or kworker with
  AP kernel dispatch enabled) becomes READY; the handler takes no locks and
  does not preempt a running task. Vector 50 call IPIs run bounded callbacks
  in interrupt context; there is no cross-CPU kernel preemption. The
  bounded `stress` shell command (32 rounds × 24 iterations per CPU, plus
  guard/unguard cycles) exercises lock, PMM, heap, and TLB-shootdown paths on
  every online CPU; it is not a continuous fuzzer, and per-process page-table
  mutations are not covered by `g_vmm_lock`.

### AP startup (INIT/SIPI) (`smp.c`, `ap_trampoline.S`)

- **Low memory:** the 139-byte trampoline is assembled and linked standalone at
  physical `0x8000`, embedded in the kernel as a blob, and copied there by the
  BSP before startup. PMM already reserves memory below 1 MiB.
  `vmm_make_identity_rx(0x8000)` makes that 4 KiB page supervisor RX (present,
  read-only, executable; no writable alias). The parameter page at `0x9000`
  stays supervisor RW/NX. Parameters: kernel PML4 physical address (`+0x00`),
  AP stack top (`+0x08`), CPU slot id (`+0x10`), EFER OR mask (`+0x14`: LME,
  plus NXE when active), entry address (`+0x18`), and GDTR (`+0x20`: limit
  `0x1F`, base `0x9100`). The temporary GDT at `0x9100` holds null, 32-bit code
  `0x08`, data `0x10`, and 64-bit code `0x18`.
- **Trampoline flow:** another CPU starts in real mode at SIPI vector `0x08`
  (`0x8000:0`). It loads the temp GDTR, sets CR0.PE, and far-jumps to 32-bit
  protected mode selector `0x08`; enables CR4.PAE, loads the kernel CR3, ORs
  EFER (LME/NXE) and sets CR0.PG|WP; far-jumps to 64-bit selector `0x18`; then
  loads RSP from the stack-top parameter, passes the CPU slot id and stack top,
  and jumps to `ap_entry64`. `ap_entry64` calls `ap_entry_c`, which loads the
  shared IDT (`idt_init_ap()`), applies CPU state features
  (`cpu_enable_ap_features()`), loads the AP's own GDT and runs `ltr 0x28`
  (`gdt_ap_install()`), calibrates and starts its own LAPIC timer
  (`apic_ap_start(&per_tick, &counts, &ticks)`), loads SYSCALL MSRs
  (`syscall_init()`), calls   `percpu_init_ap(cpu_id, stack_top, 0x28)` and
  `percpu_record_timer_calibration()`, and then calls `sched_ap_start()`: the AP
  idle loop that pulls READY user tasks (and, when enabled, AP-eligible kernel
  tasks) from the shared run queue, waits in `sti; hlt` when none is ready
  (with `idle_waiting` set under the scheduler lock), and wakes on its LAPIC
  timer or a vector 49 reschedule IPI.
- **  Per-AP GDT/TSS/IST1:** `gdt_prepare_ap(cpu_id, stack_top)` (BSP, before
  SIPI) fills a per-AP GDT copy with the same selectors (`0x08`, `0x10`, `0x18`,
  `0x20`), a per-AP 64-bit TSS (initial RSP0 = AP idle stack top, IST1 = top of
  a static 4 KiB stack, I/O map base = TSS size), and unmaps the 4 KiB guard
  page below that IST1 stack. `gdt_set_rsp0_cpu()` updates the running CPU's
  TSS RSP0 to the current task's kernel stack top on every context switch. Per-AP tables live in static arrays for up to 16 slots.
  `gdt_ap_install()` loads the table and executes `ltr 0x28`, returning the
  selector read back with `str`. `gdt_ist_top_va()`, `gdt_ap_ist_guard_va()`,
  and `gdt_ap_ist_guards_ok()` expose IST1 stack/guard state; `hardening`
  reports `ap_ist1=unmapped`.
- **Per-AP LAPIC timer:** `apic_ap_start(per_tick, counts, ticks)` runs with
  interrupts disabled. It sets `IA32_APIC_BASE` (base + global enable, xAPIC
  MMIO), checks LAPIC ID equals CPUID leaf 1's initial APIC ID, sets TPR 0, SVR
  = `0x100 | 47`, masks LINT0/LINT1/error, and sets timer divide-by-16. It
  waits for the next 100 Hz system tick edge with the lock-free
  `pit_ticks_peek()`, starts a one-shot maximum-count LAPIC count, waits 10
  system ticks, reads the current count, computes `per_tick = counts / ticks`,
  validates the result, and starts the AP's periodic vector 32 timer with that
  rate. The calibration adds about 100 ms per AP to boot. After `sti`, each
  timer IRQ increments the AP's `irq_count`/`timer_ticks`, writes its LAPIC EOI,
  and calls `sched_timer_irq(regs)`; only CPU0 calls `timer_tick()` (system
  tick, sleeper wakeups, aging), while the AP timer can preempt its current
  ring-3 task at slice end or return to the AP pull loop. The BSP records its
  own 5-PIT-tick calibration for CPU0 through the same per-CPU fields.
- **Per-CPU verification:** `percpu_init_ap()` reads the APIC ID through CPUID
  leaf 1, loads `IA32_GS_BASE` with its slot, checks `%gs:0` equals that slot
  and the slot's CPU/APIC IDs match, records the stack top and TSS selector,
  and release-stores `online = 1`. The AP itself sets its own online flag; the
  BSP only reads it.
- **BSP startup sequence:** for each present offline slot `i > 0`, `smp.c`
  allocates 4 stack pages plus one guard page (made unmapped), prepares the
  AP's GDT/TSS/IST1 (guard unmapped), fills the parameter page, and sends LAPIC
  INIT (`ICR low 0x4500`) and waits 2 ticks (~20 ms). It sends SIPI vector
  `0x08` (`0x608`), waits up to 40 ticks, retries SIPI once, then waits up to
  100 ticks for the slot online flag. It verifies the stack top, TSS selector
  `0x28`, zero context switches, unmapped stack and IST1 guards, and waits up
  to 50 ticks for at least two timer IRQs/timer ticks. It also checks the AP's
  calibration fields (`timer_calib_ok=1`, non-zero rate/counts/ticks). On
  success it logs `YEEYEEOS_AP_ONLINE cpu=... apic=... stack_top=0x...
  guard=unmapped online_by=ap tss=0x28 ist1=0x... ist1_guard=unmapped timer=32
  hz=100 per_tick=...`, `YEEYEEOS_AP_CALIBRATION cpu=... per_tick=... counts=...
  ticks=... bsp_per_tick=...`, and `YEEYEEOS_AP_TIMER cpu=... vector=32 hz=100
  irqs=... timer_ticks=... switches=0 per_tick=...`. After all APs are timed, it runs `smp_ipi_self_test()` (one IPI
  barrier: `YEEYEEOS_SMP_IPI_SELFTEST result=PASS cpus=N acked=N-1 ipis=N-1
  seq=...`) and `spinlock_xcpu_self_test()` (cross-CPU contention marker), then
  logs `YEEYEEOS_SMP_SELFTEST result=PASS present=N online=N aps_started=N-1
  ap_timers=N-1`. Startup requires APIC mode (`apic_mode_active()`); if extra
  MADT CPUs exist without APIC mode, the self-test fails. With `-smp 1` there
  are no APs and the markers report `present=1 online=1 aps_started=0
  ap_timers=0`, `SMP_IPI_SELFTEST result=PASS cpus=1 acked=0 ipis=0`, and
  `SPINLOCK_XCPU_CONTENTION cpus=1 skipped=1`.
- **Cross-CPU IPIs, TLB shootdown, and reschedule IPI (`apic.c`, `smp.c`,
  `isr.S`, `idt.c`, `vmm.c`, `sched.c`, `callipi.c`):** the IDT installs vectors
  0..50; vectors 48, 49, and 50 have IPI stubs and `apic_send_ipi(apic_id,
  vector)` sends a fixed-delivery physical LAPIC IPI (vectors below 48 rejected). `smp_tlb_shootdown(va)` takes `g_ipi_lock` with
  interrupts saved, increments `g_ipi_seq`, publishes `g_ipi_va`, sends vector
  48 to every other online CPU, and waits (pause loop, 200,000,000 iterations
  per target) until each target's `tlb_seq` is at least the new sequence; it
  records the same sequence in the issuing CPU's `tlb_seq`. Timeout panics with
  `TLB shootdown timeout`. Any CPU can initiate a shootdown; while waiting for
  `g_ipi_lock`, a CPU spins with `spin_trylock` plus `sti`/`pause`/`cli` so it
  can still answer IPIs, and no shootdown runs under `g_sched_lock`.
  `smp_ipi_barrier()` uses address 0 for lock-probe barriers. On any CPU,
  `smp_ipi_irq()` loads the sequence, address, and stress iteration count, runs
  `invlpg`, calls `spinlock_irq_probe()`, runs `smp_stress_worker()` when the
  request carries stress work, atomically increments `ipi_count`, release-stores
  `tlb_seq`, and sends LAPIC EOI; vector 48 does not increment `irq_count`.
  `smp_ipi_wait_all_work(va, stress_iters)` holds `g_ipi_lock` (and interrupts
  disabled) while sending the IPIs, running the worker on the issuing CPU when
  `stress_iters != 0`, and waiting for all acknowledgements; plain shootdowns
  call it with 0, and `smp_stress_ipi_all(iters)` passes a non-zero count (or
  runs the worker directly when no AP is online). `vmm_guard_page()` and
  `vmm_unguard_page()` hold the IRQ-safe `g_vmm_lock` across their local
  `invlpg` and `smp_tlb_shootdown(va)`; `vmm_make_identity_rx()` and
  `vmm_harden_kernel_image()` also take `g_vmm_lock`. Lock order is
  `g_vmm_lock` → `g_ipi_lock` → `g_stress_lock`/`g_pmm_lock`/`g_kheap_lock`.
  Shootdown is a no-op unless APIC mode is active and at least one AP is online.
  On `-smp 4`, the four guard unmaps during AP bring-up (AP2/AP3 stack and IST1
  guards) produce sequences 1–4, the self-test produces sequence 5 (`acked=3
  ipis=3`), and the two contention barriers produce sequences 6–7; AP `ipis` are
  7/5/3 and all CPUs share `tlb_seq=7`. The `-smp 4` IPI suite runs the `user`
  demo: 14 shootdowns advance `tlb_seq` to 21 and deliver 42 IPIs in total (AP
  deltas +12/+14/+14, BSP +2, AP totals 19/19/17), after which AP switches are
  frozen at 6/2/7 during idle.
  **Reschedule IPI (vector 49):** `smp_resched_ipi_idle_aps()` runs under
  `g_sched_lock` from every wake path that makes a user task READY (spawn,
  fork, batch release, CPU0 sleeper wake, IPC/console wake, parent wake on
  exit/fault), plus the kworker sleeper wake while AP kernel dispatch is
  enabled, and sends a fixed-delivery vector 49 IPI to each other online CPU
  whose `idle_waiting` flag is set. `sched_ap_start()` sets `idle_waiting` under
  the scheduler lock before `sti; hlt` and clears it before switching to a
  task, so a wake path either sees the flag and sends the IPI or the AP sees
  the READY work itself; an open spawn batch suppresses kicks.
  `smp_resched_irq()` takes no locks, increments `resched_ipis` (and
  `resched_wakes` when `idle_waiting` is set), sends LAPIC EOI, and returns to
  the pull loop, which picks READY work at once instead of waiting up to 10 ms
  for its timer tick. In the `-smp 4` SMP scheduler suite the demo leaves AP
  `resched_ipis`/`resched_wakes` at 7/1/4 and 7/1/4 (BSP 0), frozen while idle.
  **Call-function IPI (vector 50):** `smp_call_function_all(fn, arg)` and
  `smp_call_function_cpu(cpu_id, fn, arg)` serialize one callback under the
  IRQ-safe `g_call_lock`, validate the target (reject null callback, self,
  offline, or out-of-range CPU with -1), publish callback/argument and a release
  sequence in `g_call_seq`/`g_call_fn`/`g_call_arg`, send vector 50, and wait
  for each target's `call_seq` to reach the sequence (timeout panics with `Call
  IPI timeout`). `smp_call_irq()` increments `call_ipis`, runs the callback
  once if the sequence is newer, release-stores `call_seq`, and sends EOI.
  Callbacks run in interrupt context with interrupts disabled, must be short
  and non-blocking, and must not call call-IPI APIs or wait on locks held by
  the initiator. On `-smp 4`, the `callipi` QA command sends 16 broadcasts and
  one single-target call per AP, yielding 51 callbacks, AP `call_ipis` 17/17/17,
  final `call_seq` deltas 17/18/19 (single-target requests skip sequence numbers
  on other APs), `seq_delta=19`, and four rejected invalid requests; boot adds
  `call_ipis`/`call_seq` fields to `CpuState` (still 192 bytes).
  **Cross-CPU stress (`kernel/core/stress.c`, `shell.c`):** the `stress` command
  runs 32 rounds. Each round calls `smp_stress_ipi_all(24)`, which broadcasts
  vector 48 with `g_ipi_stress_iters = 24`; the issuing BSP and every AP handler
  each run 24 iterations of `smp_stress_worker()` before acknowledging. Each
  iteration takes `g_stress_lock` and counts one lock operation, allocates a
  PMM page, writes and verifies the first and last byte, frees it, then
  allocates 64 bytes from the kernel heap, fills and verifies all 64 bytes, and
  frees it. After each round the driver calls `vmm_guard_page(scratch)` and
  `vmm_unguard_page(scratch)` twice, so each round adds 1 stress barrier and 4
  guard shootdowns. On `-smp 4` (4 CPUs × 32 rounds × 24 iterations = 3,072):
  `YEEYEEOS_SMP_STRESS result=PASS cpus=4 rounds=32 lock_ops=3072 pmm_ops=3072
  heap_ops=3072 guard_ops=128 fail=0`, `tlb_seq` 7 → 167 (+160: 32 barriers +
  128 guard shootdowns),   AP IPI deltas +160 each, BSP delta 0, AP switches stay
  0, PMM free pages return to 61,467, and heap usage returns to 0 KB in 0
  blocks. `tests/stress_test.py` checks these values and hardening/`percpu`/shell
  health.
- **Limits:** AP stacks are allocated per AP (4 pages plus an unmapped guard)
  and kept forever; each AP's 8 KiB GDT/TSS/IST1 static region is kept forever
  (guard unmapped). APs run their own LAPIC timer, vector 48 and 49 IPIs, and
  the scheduler pull loop, including ring-3 user tasks and their syscalls plus
  opt-in AP kernel tasks (kworker via `ktasks`); shell and the global idle
  task remain on CPU0, which owns the system tick, keyboard, and mouse IRQs.
  Vector 50 call
  IPIs run bounded callbacks in interrupt context (short, non-blocking, no
  nested call IPI). Only QEMU `-smp 2` and `-smp 4` are
  verified, though the loop handles up to 16 slots. Each AP calibrates its
  LAPIC timer against the shared 100 Hz system tick (not a per-AP PIT); there
  is no cross-CPU kernel preemption and no
  shootdown range; the `stress` command is a bounded shell-triggered QA
  workload, not continuous stress/fuzzing, and per-process page-table mutations
  are not covered by `g_vmm_lock`; the
  `vmm_guard_page()` 2 MiB split path flushes only the local CR3 and is not
  used after AP startup; no `swapgs`, and user GS/TLS remains unsupported.

### CPU state and isolation (`cpu.c`, `uaccess.c`, `sched.c`)

- CPUID leaf 1 detects APIC, FXSR/SSE, XSAVE, and AVX and records the initial
  APIC ID; leaf 7 detects SMEP/SMAP;
  leaf 0xD checks that XCR0 supports x87, SSE, and AVX. The kernel clears
  CR0.EM/TS, sets CR0.MP, enables CR4.OSFXSR and OSXMMEXCPT, and sets
  CR4.OSXSAVE and XCR0 = 0x7 (x87, SSE, AVX; AVX-512 stays disabled) when
  available. It sets CR4.SMEP and CR4.SMAP when CPUID reports them. The boot
  log emits `YEEYEEOS_CPU_STATE fpu=xsave sse=on smep=on smap=on avx=on` on
  the tested KVM host; CPUs without XSAVE/AVX fall back to FXSAVE and
  `avx=off`, and missing features stay off.
- Each task slot has a 4096-byte, 64-byte-aligned XSAVE area. Spawn resets it
  to a clean image (FCW 0x037F, MXCSR 0x1F80, zero XMM/YMM registers, and
  XSTATE_BV = 0x7 for x87|SSE|AVX when XSAVE is active), so a reused slot
  cannot leak the previous process's registers. `switch_to()` uses
  `xsave64`/`xrstor64` with mask 0x7 when XSAVE is active, otherwise
  `fxsave64`/`fxrstor64`, before switching CR3 and stacks. This covers x87,
  SSE XMM0–15, and AVX YMM0–15; AVX-512 and other XCR0 states are not saved.
- `uaccess.c` provides `copy_from_user(dst, user_src, len)` and
  `copy_to_user(user_dst, src, len)`. Both validate the range with
  `vmm_user_range_ok()` (read or write) and use `stac`/`clac` around `memcpy`
  only when SMAP is active. `sys_write` uses `copy_from_user`; `sys_read` uses
  `copy_to_user`. `cpu_enable_ap_features()` applies the same CR0/CR4/XCR0/EFER
  enablement on each AP before it schedules user tasks; task FPU areas are
  saved/restored with XSAVE64/XRSTOR64 on every CPU.

## Physical memory and virtual memory

### Physical allocator and heap

- `pmm.c`: bitmap allocator over the low 4 GiB described by the UEFI memory
  map. In the 256 MiB QEMU configuration it tracks 249 MiB (63,944 pages). Boot
  reports 63,588 free pages at PMM report (356 used). The W^X split allocates
  2,048 page-table pages (8 MiB) and the 128 KiB heap uses 32 pages; after the
  demo and reap on `-smp 1`, 61,506 pages remain free (2,436 used). On `-smp 4`
  the same demo reports `free_pages=61467`.
- `kheap.c`: single 128 KiB kernel heap for small kernel allocations, with its
  own self-test. It is reset to 0 bytes used after the test.

### Kernel address space

The kernel builds a private 4-level page table hierarchy that identity-maps the
low 4 GiB. Early boot uses 2 MiB pages; after PMM initialisation,
`vmm_harden_kernel_image()` splits all 2,048 regions into 4 KiB page tables
(2,048 page-table pages, 8 MiB). The final supervisor-only map is W^X:
`.text` is RX, `.rodata` is read-only NX, and `.data`/`.bss` plus every other
supervisor page (free RAM, page tables, framebuffer, kernel stacks) is RW/NX.
Only kernel text pages are executable. CR0.WP is always set; EFER.NXE is set
when CPUID reports NX (active on the tested host).

The shared identity map also holds the guard PTEs: one unmapped 4 KiB page
below the shell stack, idle stack, kworker stack, BSP IST1 stack, every
dynamically allocated user kernel stack, each AP stack, and each AP IST1 stack.
`vmm_guard_page()` clears the identity PTE (splitting a 2 MiB leaf first when
needed) and `vmm_unguard_page()` restores RW/NX before a dynamic stack region
returns to the PMM; both take the IRQ-safe `g_vmm_lock` across the PTE change
and flush every online CPU with a vector 48 TLB shootdown when APIC mode is
active with an AP online (lock order `g_vmm_lock` → `g_ipi_lock` → `g_pmm_lock`,
with the 2 MiB split taking `g_pmm_lock` before the shootdown).
`vmm_make_identity_rx()` and `vmm_harden_kernel_image()` also take `g_vmm_lock`.
`vmm_identity_flags()`
and `vmm_identity_mapped()` expose leaf state for the hardening self-test and
shell status command.

### User address space (`kernel/memory/vmm.c`)

```text
Virtual address                         Contents
--------------------------------------  -----------------------------------------------
0x0000000000000000 - 0x00000000FFFFFFFF Supervisor-only 4 GiB kernel identity map,
                                          4 KiB W^X pages (shares low PML4[0])
0x0000008000000000 - 0x000000800000FFFF User image, max 64 KiB, 4 KiB pages, RX
0x00000080001FC000 - 0x00000080001FFFFF User stack, 4 pages (16 KiB), RW + NX
0x0000008000000000 - 0x00000080001FBFFF Unmapped except image pages (includes guard page)
0x0000008000200000 - ...                 Unmapped
```

The user region starts at 512 GiB (PML4 index 1). For each process,
`vmm_create_user_address_space()` allocates a fresh PML4, copies the kernel's
supervisor-only low-half entries, and fills higher-level tables on demand with
4 KiB leaf mappings:

- **Image pages**: `PRESENT | USER` (read-only, executable). Physical pages are
  allocated contiguously, zeroed, filled from the embedded image, and mapped at
  `YEE_USER_BASE`. `NX` is deliberately not set, so execution works. The write
  test faults with error code `0x7`.
- **Stack pages**: `PRESENT | WRITE | USER | NX`, mapped at the top 16 KiB of the
  2 MiB region. The page immediately below the stack (and everything else in
  the region) is unmapped. Executing from the stack faults with error code
  `0x15`.
- Initial user RSP is `YEE_USER_STACK_TOP - 8` (SysV function-entry alignment;
  entry does not depend on a return address).

If a page is not present in the process's PML4, user mode cannot access it. The
low identity map is supervisor-only in user page-table entries, so ring-3 code
cannot read or write the kernel image, heap, or user/kernel page tables.

`vmm_user_range_ok(pml4, ptr, len, write)` walks the hierarchy and requires
every page in the range to be present, user-accessible, and writable when
`write` is requested. `vmm_destroy_user_address_space()` frees user leaf pages,
all intermediate page-table pages, and the PML4. NX is stripped from user stack
mappings if CPUID reports no NX support; the boot log prints `nx=yes` on the test
CPU, and the NX fault test requires that feature.

## Tasks and scheduler (`kernel/scheduler/`)

### Task table

`MAX_TASKS` is 12. Slot 0 is the kernel shell, slots 1 and 2 are the idle and
kworker kernel tasks, and slots 3–11 are user processes. A task record stores
state (`FREE`, `RESERVED`, `READY`, `RUNNING`, `BLOCKED*`, `SLEEPING`, `ZOMBIE`,
`REAPING`), PID, name, kernel stack base/top, saved RSP, CR3/PML4, entry RIP,
user RSP, exit status, fault metadata, and remaining slice. A parallel array
holds one 4096-byte, 64-byte-aligned XSAVE area per task slot (x87, SSE, and
AVX YMM state when active; the first 512 bytes are also a valid FXSAVE image).

One global IRQ-safe `g_sched_lock` covers the task table, descriptor tables,
IPC blocking state, keyboard queue, console wait coordination, and context
switches. It is held across a context switch and released by the task that runs
next. Per-CPU current-task slots live in `CpuState.current_slot`; CPU0 runs the
shell, global idle and kworker tasks, and every CPU may run a READY user task.
When AP kernel dispatch is enabled, APs may also pick READY non-shell kernel
tasks (for example kworker); the path is off by default.

Limits: 9 live user processes, 64 KiB image, 16 KiB user stack, and a 4-page
(16 KiB) kernel stack plus a 4 KiB guard page per process. PIDs and the
`spawned`/`exited`/`faults` counters are cumulative since boot. Shell and global
idle stay on CPU0; the shell owns the console and CPU0 owns the system tick.

### Spawn

`sched_spawn_user(name, image, image_size)` validates the image size, reserves a
free slot and PID under `g_sched_lock` (`RESERVED`), releases the lock, then
resets the slot's XSAVE/FXSAVE area to the clean initial state, creates a user
address space, maps image and stack pages, allocates a 5-page kernel-stack
region (one unmapped guard page plus a zeroed 16 KiB stack), and builds an
initial context:

```text
context_switch pops: r15 r14 r13 r12 rbx rbp, then ret -> task_start_asm
task_start_asm -> sched_release_sched_lock() -> sched_enter_first() -> user_enter(entry, user_rsp)
user_enter: iretq to CS=0x23, SS=0x1B, RFLAGS=0x202, RIP=entry, RSP=user_rsp
```

On spawn failure the reserved slot is released and the partially built address
space/kernel stack is torn down outside the lock. Reaping uses the same
pattern: `sched_reap_zombies()` / `waitpid` detach a zombie under the lock
(`REAPING`), free its address space and kernel stack outside the lock, then
mark the slot `FREE`. `free_kstack_region()` restores the guard page identity
mapping (with a TLB shootdown when other CPUs are online) before returning the
five pages to the PMM.

### Context switch and preemption

`context_switch(old_rsp_slot, new_rsp)` saves the callee-saved registers and
RSP, then restores the target's registers and returns into the target. Before
switching, `switch_to_locked()` (called with `g_sched_lock` held and interrupts
disabled) sets:

- the target's state to `RUNNING`, resets its slice to 2 ticks, and records its
  PID/slot in the running CPU's `CpuState` (`user_dispatches`, `last_pid`,
  `kernel_dispatches`, `last_kernel_slot`, `current_slot`) via
  `percpu_note_user_dispatch()`/`percpu_note_kernel_dispatch()`/
  `percpu_note_context_switch()`,
- that CPU's TSS RSP0 (`gdt_set_rsp0_cpu()`) and `CpuState.syscall_kstack_top`
  to the target's kernel stack top (or the per-CPU idle stack top for an AP
  idle context),
- saves the outgoing task's x87/SSE/AVX state with `xsave64` (mask 0x7) and
  restores the incoming task's area with `xrstor64`, or uses
  `fxsave64`/`fxrstor64` when XSAVE is unavailable,
- CR3 to the kernel PML4 for kernel tasks or the user PML4 for a user task.

The new task releases `g_sched_lock` on entry: user spawns through
`task_start_asm`, fork children through `syscall_ret_first`, kworker/idle entry
paths directly, and existing resumable contexts inside `switch_to_locked()` on
return. Idle APs switch through a per-CPU idle context (`sched_ap_start()`,
`g_ap_idle_rsp`/`g_ap_idle_fpu`).

The 100 Hz LAPIC timer (vector 32, or PIT IRQ0 fallback on CPU0) fires on every
CPU. `sched_timer_irq(regs)` checks that the interrupted CS is ring 3 and that
the current task is a running user task. It decrements the current task's
2-tick (20 ms) slice; at zero it marks the task READY and calls
`resched_locked()`, which picks the highest effective-priority READY eligible
user task (round-robin on ties) starting after the current slot from the
shared run queue; when AP kernel dispatch is enabled, APs may also pick READY
non-shell kernel tasks. On CPU0 the timer IRQ also advances the system tick, wakes sleepers,
and ages waiters. Interrupted user state lives in the interrupt frame on that
task's kernel stack, so the task resumes correctly when scheduled again, on
the same or another CPU.

**Kernel-mode code is not preempted.** Timer interrupts still occur in kernel
mode, but they return without rescheduling. Scheduling happens at explicit
points: `yield`/`exit` syscalls, a blocking console read or IPC call, a user
fault, a user task's slice expiry on any CPU, a kworker sleep/yield executed on
an AP through the opt-in AP kernel-task path, or an AP waking from its idle
loop on a vector 49 reschedule IPI or its own timer tick.

The shell runs `user` as follows:

1. Spawn six processes from the same embedded image (PIDs 1..6) between
   `sched_begin_user_batch()` and `sched_end_user_batch()`; APs may not pull
   user tasks until the batch ends, so the PID-based roles are deterministic.
   Releasing the batch sends vector 49 reschedule IPIs to idle APs.
2. `sched_wait_users()` marks task 0 `BLOCKED` and switches CPU0 to a runnable
   user process; APs pull the other runnable user tasks from the shared queue
   (woken at once by the reschedule IPIs, and by later kicks on fork, sleeper,
   IPC, console, and parent wakeups).
   The shell is woken by `maybe_wake_shell()` when no runnable user task remains
   (all exited or faulted, or only console readers are blocked).
3. If only console readers remain blocked, the shell task stays in
   `sched_wait_users()` in an idle loop with interrupts enabled (`sti; hlt`).
   A keyboard IRQ wakes a reader (`sched_console_input_locked()`, which also
   kicks idle APs), and the shell switches to it.
4. `sched_reap_zombies()` detaches zombies under the lock, frees all zombie
   address spaces and kernel stacks outside it, and resets the slots.
5. The shell logs `YEEYEEOS_PROC_DONE` with cumulative counters and free pages.

When a user task blocks in `read(0, ...)`, `sched_block_console_locked()` runs
with `g_sched_lock` held, switches that CPU to another ready user task (or to
an AP idle context / CPU0 kernel task if none is ready), and resumes on
return. `sched_block_ipc_locked()` does the same for pipe/message waits. If no
CPU has a runnable task when CPU0 must wait, the kernel panics (`scheduler has
no runnable task` or `Blocked user has no runnable task`).

### Fault and exit paths

- `sched_exit_current(status)` is called by `YEE_SYS_EXIT` with interrupts
  disabled. Under `g_sched_lock` it closes/marks the task a zombie, records the
  status, logs `YEEYEEOS_PROC_EXIT pid=... status=... ticks=...`, wakes the
  shell if no runnable user task remains (even when a console reader is
  blocked), and switches away; the next task on that CPU releases the lock. A
  zombie is never resumed.
- `sched_user_fault(regs)` records vector, CR2, and error code, increments the
  fault counter, logs `YEEYEEOS_PROC_FAULT`, marks the task a faulted zombie,
  wakes the shell when no runnable user task remains, and switches away. It
  does not return.
- A user fault is isolated to that process. Kernel faults panic.

## System calls (`kernel/syscalls/`)

The user ABI is the standard x86-64 `syscall` convention: number in RAX,
arguments in RDI, RSI, RDX, R10, R8, R9, result in RAX, `syscall` saves user RIP
in RCX and RFLAGS in R11. On entry the stub:

1. Saves the user RSP through the per-CPU slot `%gs:24` (`syscall_tmp_rsp`).
2. Switches to `%gs:16` (`syscall_kstack_top`, the current task's kernel stack
   top on that CPU, or the per-CPU idle/boot stack when idle; always a fresh
   top on entry).
3. Pushes a 16-register `SyscallFrame` (r15, r14, r13, r12, rbp, rbx, rax, r8,
   r9, rdi, rsi, rdx, r10, rcx, r11, user RSP).
4. Calls `syscall_dispatch(frame)`.
5. Pops the frame (with RAX updated with the return value), restores user RSP,
   and executes `sysretq`.

If a handler yields or exits, the task's kernel stack still holds the frame, so
the call resumes correctly when the task is scheduled again. Interrupts stay
disabled for the duration; `irq_save`/`irq_restore` inside scheduler functions
preserve that state. Fork children start through `syscall_ret_first`, which
releases `g_sched_lock` before popping the copied frame. File-descriptor
lookups, close/pipe refcount updates, console reads, and IPC waits take
`g_sched_lock`; pipe/message buffer operations take the IPC lock inside it;
console output goes through the locked `serial_write_buf()`.

Syscall numbers and semantics are in [SYSCALLS.md](SYSCALLS.md). Sixteen calls
(0..15) exist: `exit`, `write`, `read`, `yield`, `getpid`, `ticks`, `setprio`,
`sleep`, `fork`, `exec`, `waitpid`, `brk`, `pipe`, `close`, `msg_send`, and
`msg_recv`. `fork` reserves a slot/PID under the scheduler lock, builds the child's address
space/kernel stack outside it, then marks the child READY; the child returns
through `syscall_ret_first`/`syscall_ret_frame` with a copied frame (RAX=0).
`exec` swaps CR3 and returns through the same frame with the ELF entry and fresh
stack; blocking calls leave the frame on the task kernel stack and resume after
wake. `write`/`read` dispatch
through the 16-entry fd table to console or pipe objects, cap I/O at 256 bytes,
and copy through the checked `copy_from_user`/`copy_to_user` helpers.

## Native user demo (`user/`)

`user/demo.c` is a freestanding C program linked at `0x8000000000` by
`user/linker.ld`. It has no writable `.data` or `.bss` (the linker script
asserts their size is zero). The compiler still builds it without SSE/MMX;
inline assembly explicitly loads and checks XMM0/XMM1 and YMM2 to test
XSAVE/FXSAVE state preservation; AVX is used only when CPUID and XGETBV show
that the kernel enabled x87/SSE/AVX state. It is built with:

```text
-ffreestanding -fno-builtin -fno-stack-protector -fno-pic -fno-pie
-mno-red-zone -mno-mmx -mno-sse -mno-sse2 -mcmodel=large -O2
```

The ELF is converted to a flat binary (`build/user/demo.bin`, 3,880 bytes), then
to an ELF64 object with `objcopy -I binary`, exposing
`yee_user_app_start/end/size`. The kernel links this object into `kernel.elf`
and `shell.c` passes the symbol range to `sched_spawn_user()` six times. A
second static ELF64 image (`user/child.c` -> `build/user/child.elf`, 5,104 bytes)
is embedded for `exec(1)`.

The demo runs six roles determined by the PID counter (not by arguments):

- Two processes loop through steps 0–4, calling `getpid`, `ticks`, `write`, and
  `yield`, then `exit(0)`. They hold distinct XMM0/XMM1 values across timer
  preemption and yield and log `sse=ok` and `avx=ok` (or `avx=skip` without
  AVX, or `corrupt` on mismatch) before exiting. PID 1
  first verifies that bad write/read destinations and syscall 99 are rejected
  (`badptr=rejected`, `badread=rejected`, `badcall=rejected`).
- One process writes to its own RX code page and expects a fault (error `0x7`).
- One process calls into its NX stack and expects a fault (error `0x15`).
- One process logs `read-wait`, blocks in one-byte `read(0, ...)` calls until it
  receives a newline (or 31 bytes), logs `read=ok line=<text>`, and exits 0.

The initial demo image is a flat binary; `exec(1)` loads the embedded child
through the strict ELF64 loader (`kernel/memory/elf.c`) into a fresh address
space. `fork` eagerly clones present user pages, fds, heap bounds, priority, and
live FPU state. The child branch sleeps 2 ticks before writing the pipe, so the
parent deterministically reaches its empty-pipe read and blocks (`TASK_BLOCK
pid=1 wait=pipe-read`) before the data arrives, on any CPU. There is no
path-based loader, argv/env, dynamic linking, or YEF loader. All user output
goes to COM1.

## Console, shell, and drivers

- `serial.c`: COM1, 115200 8N1; kernel log mirror and user `write` output,
  serialized by `g_serial_lock`; `serial_write_buf()` lets syscalls write a
  user buffer without holding the scheduler lock across the UART loop.
- `log.c`: kernel log ring guarded by `g_log_lock`.
- `pmm.c`: bitmap allocator and page counts guarded by `g_pmm_lock`;
  `kheap.c`: kernel heap guarded by `g_kheap_lock`.
- `framebuffer.c`: GOP linear framebuffer (1280x800, 32-bit format 1 tested),
  clipping, fills, and 8x8 glyph drawing.
- `pit.c`: PIT fallback (channel 0 at 100 Hz) and the shared 100 Hz system tick
  counter (`timer_tick()`, `pit_ticks()`, `pit_hz()`) protected by
  `g_tick_lock`; only CPU0 advances it.
- `acpi.c`: RSDP → RSDT/XSDT → MADT parser with signature, checksum, and length
  validation; records enabled CPUs, LAPIC base, IOAPICs, and IRQ overrides.
- `apic.c`: LAPIC MMIO setup, five-PIT-tick timer calibration, periodic 100 Hz
  LAPIC timer on vector 32, IOAPIC GSI1 keyboard route on vector 33 and GSI12
  mouse route on vector 34, LAPIC EOI, `apic_mouse_gsi()`, and fallback to 8259
  PIC/PIT. CPU0 owns the system timer, sleeper wakeups, aging, keyboard, and
  mouse routes; INIT/SIPI AP startup (`smp.c`) brings extra CPUs online,
  each AP enables its own LAPIC timer (`apic_ap_start()`) and per-CPU features,
  and enters `sched_ap_start()` to pull READY user tasks (and AP-eligible
  kernel tasks when opt-in dispatch is enabled; its vector 32 also calls
  `sched_timer_irq()`).
- `pci.c`: read-only PCI configuration mechanism #1 access through ports
  `0xCF8`/`0xCFC`. Scans buses 0–255, slots 0–31, and functions 0–7 (all 8 only
  when the multifunction bit is set), storing up to 64 entries with
  bus/slot/function, vendor/device IDs, and class/subclass/prog-if. It does not
  write configuration space, assign BARs, or map MMIO.
- `hw.c`: builds the hardware inventory from CPUID, PMM, BootInfo, and PCI
  data. Used at boot and by the shell `hw` command; emits `YEEYEEOS_HW_BEGIN`,
  `YEEYEEOS_HW ...`, `YEEYEEOS_PCI ...`, and `YEEYEEOS_HW_END devices=N` serial
  markers.
- `keyboard.c`: PS/2 keyboard scancode set 1 translator (IOAPIC GSI1 vector 33
  in APIC mode, PIC IRQ1 fallback) with Shift/Caps and a bounded 128-byte queue.
  The queue is protected by `g_sched_lock`; `keyboard_getchar_locked()` and
  `keyboard_has_input_locked()` are used under that lock, and `keyboard_irq()` /
  `keyboard_push` call `sched_console_input_locked()` to wake blocked console
  readers. The shell line editor and user `read(0, ...)` both consume this
  queue.
- `mouse.c`: PS/2 auxiliary-port mouse driver (8042 config enables aux IRQ and
  clock, aux port enable, set defaults, enable data reporting) on IRQ12, routed
  as IOAPIC GSI12 → vector 34 in APIC mode and PIC IRQ12 → vector 44 in the
  fallback path. The probe sends IntelliMouse sample-rate sequences: 200, 200,
  80 yields device ID 4 (IMEX: 4-byte packets with a signed wheel nibble and
  4th/5th side buttons), otherwise 200, 100, 80 yields device ID 3 (IMPS:
  4-byte packets with wheel only), otherwise standard 3-byte packets are used;
  each magic sequence byte and each `0xD4`-prefixed rate byte is acknowledged.
  The decoder produces relative, screen-oriented deltas, left/right/middle
  button bits, `MouseEvent.wheel` (positive = up; horizontal tilt ignored),
  and side/extra button bits in an IRQ-safe 32-event queue protected by
  `g_mouse_lock`; a missing sync bit resynchronizes, overflow packets and
  events arriving at a full queue are dropped. Shell commands do not consume
  mouse events; the desktop preview flushes stale events at entry and reads the
  queue while active. Boot logs `[OK] PS/2 mouse IRQ12 online (IOAPIC GSI12 ->
  vector 34)` and `YEEYEEOS_MOUSE detected=1 protocol=imex|imps|standard`.
- `ui.c` / `shell.c`: fixed layout with boot status panel, console log panel,
  and input line. Commands: `help`, `about`, `status`, `mem`, `heap`, `cpu`,
  `apic`, `hw`, `fb`, `ticks`, `clear`, `echo`, `reboot`, `halt`, `user`, `sched`,
  `desktop`, `hardening`, `stress`, `ktasks`, `callipi`, `fault`, `panic`.

The shell is kernel task 0 and runs in ring 0. It is a diagnostic console, not a
user UI.

## 0.3.0 additions

- **Scheduler (`kernel/scheduler/sched.c`):** 12 fixed slots (shell 0, idle 1,
kworker 2, user 3..11). Effective priority = base + min(waiting ticks/4, 5),
idle always 0; ties round-robin; 2-tick slice; user wait states for console,
IPC, child wait, and sleep. Shell and global idle stay on CPU0; every AP runs
the pull loop (`sched_ap_start()`), idles in `sti; hlt`, and takes READY user
tasks from the shared run queue, with migration at scheduling points. An opt-in
AP kernel-task path (`sched_set_ap_kernel_dispatch()`, exercised by `ktasks`)
lets APs also take READY non-shell kernel tasks such as kworker while enabled;
it is off by default, so normal boot, user-demo and idle behavior stays
deterministic. Each AP calibrates its LAPIC timer against the 100 Hz system
tick and records the result in its per-CPU slot. Wake paths that
make a user task READY (spawn, fork, batch release, sleeper/IPC/console/parent
wake), or the kworker sleeper wake while AP kernel dispatch is enabled, send
vector 49 reschedule IPIs to idle APs, which pull the new work at once instead
of waiting for their next timer tick.
`g_sched_lock` is held across context switches and released by the next task.
Kernel tasks are not preempted; an AP timer can preempt its current ring-3
task at slice end. CPU0 idle runs `sti; hlt`; kworker sleeps on 100 Hz system
ticks (LAPIC timer, or PIT fallback). The shell blocks in `TASK_BLOCKED_CONSOLE`
while waiting for input (when no user task exists) so idle/kworker can run.
`sched` lists tasks, priorities, states, per-CPU switches/user_dispatches/
last_pid/resched_ipis/resched_wakes/kernel_dispatches/last_kernel_slot and
kworker loops/cpu, and emits
`YEEYEEOS_SCHED cpu=... switches=... user_dispatches=... last_pid=...
resched_ipis=... resched_wakes=... kernel_dispatches=... last_kernel_slot=...`
markers. `percpu` emits `kernel_dispatches`/`last_kernel_slot` too.
- **Process lifecycle:** `fork` clones pages via `vmm_clone_user_address_space`,
copies the SyscallFrame with RAX=0 to the child kernel stack, and returns via
`syscall_ret_frame`; `exec(1)` uses `elf64_load_user_image`, swaps CR3, destroys
the old PML4, and returns through the syscall frame with the new RIP/RSP;
`waitpid` blocks in `TASK_BLOCKED_WAIT`, copies the status, and reaps; `brk`
maps/unmaps zeroed RW/NX heap pages up to the stack guard page.
- **Descriptors and IPC (`kernel/ipc/ipc.c`):** 16-entry fd table per task with
console 0/1/2; 8 pipes of 256 bytes with reader/writer counts; 8 message queues
(keys 1..8, 4 x 64-byte messages). Blocking IPC enters `TASK_BLOCKED_IPC`;
`close` releases pipe descriptors; `fork` increments pipe refs; `exec` keeps fds;
`exit`/faults close them all. `sched_ipc_wake_all_locked()` and
`sched_block_ipc_locked()` coordinate IPC waiters under `g_sched_lock`; pipe and
message buffers use the IPC lock inside it, and `close_fd_local`/
`ipc_fd_release_locked` drop pipe references under the scheduler lock.
- **ELF64 loader (`kernel/memory/elf.c`):** strict static ET_EXEC x86-64 loader
(64-byte header, 56-byte phdrs, <=8 phdrs, <=16 pages, <=64 KiB window, offset
congruence, no overlap, entry in executable segment, zero-filled BSS, fresh
RW/NX stack with guard). Header malformed self-test runs at boot.
- **VMM lock and cross-CPU stress (`kernel/memory/vmm.c`, `kernel/core/stress.c`,
  `kernel/arch/x86_64/smp.c`, `kernel/core/shell.c`):** an IRQ-safe `g_vmm_lock`
  serializes the shared identity-map mutators (`vmm_guard_page`,
  `vmm_unguard_page`, `vmm_make_identity_rx`, `vmm_harden_kernel_image`); lock
  order is `g_vmm_lock` → `g_ipi_lock` → `g_stress_lock`/`g_pmm_lock`/
  `g_kheap_lock`. The `stress` shell command runs 32 rounds of 24 worker
  iterations per online CPU through vector 48 IPIs (shared spinlock, PMM page
  allocate/write/verify/free, 64-byte heap allocate/write/verify/free) with two
  guard/unguard cycles per round; `tests/stress_test.py` checks 5 results on
  `-smp 4`, including exact operation counts, TLB sequence and AP IPI deltas,
  and PMM/heap return to baseline.
- **Kernel tasks on APs (`kernel/scheduler/sched.c`, `kernel/core/percpu.c`,
  `kernel/core/shell.c`, `kernel/include/kernel.h`):**
  `sched_set_ap_kernel_dispatch()` enables an off-by-default AP path for READY
  kernel tasks other than the CPU0 shell and global idle task; the built-in
  kworker is the first user. `CpuState` records `kernel_dispatches` and
  `last_kernel_slot`; `percpu_note_kernel_dispatch()` updates them on non-user
  switches. The `ktasks` QA command enables the path while the shell keeps CPU0
  busy, waits for three kworker dispatches on APs, disables it, and prints
  `YEEYEEOS_AP_KTASK_CPU` lines plus
  `YEEYEEOS_AP_KTASK result=PASS cpus=4 ap_dispatches=3 ap_cpus=1 owner_cpu=1
  loops_before=6 loops_after=9`. AP1 receives all three kworker dispatches
  (`kernel_dispatches=3`, `switches=6`), while AP2/AP3 and all APs' user
  dispatch counts stay zero; idle stacks/TSS
  restore, kworker returns to CPU0 after disable, and a later user demo runs
  on all APs with AP kernel dispatches frozen. `tests/ktask_test.py` covers
  these checks on `-smp 4` (5/5). Limits: opt-in path only, kworker is the only
  non-user task it dispatches, shell/global idle stay CPU0, kernel tasks are
  not preempted.
- **Synchronous call-function IPI (`kernel/arch/x86_64/smp.c`,
  `kernel/arch/x86_64/isr.S`, `kernel/interrupts/idt.c`, `kernel/core/callipi.c`,
  `kernel/core/percpu.c`, `kernel/core/shell.c`, `kernel/include/kernel.h`):**
  vector 50 is a fixed-delivery LAPIC IPI handled by `smp_call_irq()`.
  `smp_call_function_all()` and `smp_call_function_cpu()` serialize requests
  under `g_call_lock`, publish callback/argument plus a release sequence, wait
  for per-CPU `call_seq` acknowledgements (panic on timeout), and return -1 on
  invalid requests or send failure. Callbacks run in interrupt context with
  interrupts disabled and must be short, non-blocking, and must not call
  call-IPI APIs or wait on initiator-held locks. `CpuState` records `call_ipis`
  and `call_seq` and remains 192 bytes. The `callipi` QA command and 5-check
  `-smp 4` suite (`tests/callipi_test.py`) verify 16 broadcasts plus one
  single-target call per AP, 51 callback deliveries, exact per-AP sequences,
  four rejected invalid requests, frozen counters at idle, and a later user
  demo. Limits: one bounded callback per request, no asynchronous queue, no
  nested call IPI, and no cross-CPU kernel preemption.
- **Desktop preview, PS/2 mouse, window controls, damage-region rasterization,
  pointer input, and pointer depth (`kernel/core/desktop.c`, `kernel/core/shell.c`,
  `kernel/drivers/keyboard.c`, `kernel/drivers/mouse.c`, `shared/yeedraw.h`,
  `tests/desktop_test.py`, `tests/boot_test.py`):** the `desktop` shell
  command runs a kernel-mode software compositor and keyboard-and-mouse
  window-manager preview. It reads the boot GOP geometry (1280x800 in tests),
  allocates a 4,096,000-byte (1,000-page, 4 MiB) PMM-backed 32-bit pixel
  backbuffer, and rasterizes a preview scene into it: matte black backdrop with
  a subtle grid, charcoal top bar with the YeeYee emblem and focus label, dock
  with four app tiles, four preview windows (YeeYee Shell, Launcher, Explorer,
  Settings) in dynamic z-order (`g_zorder[4]`, bottom-to-top), an accent focus
  outline, a 12x19 arrow cursor (white fill with black outline/tip, hot spot at
  its top-left), and a pointer/footer hint line. A bounded damage list (32
  rectangles, clipped to the framebuffer, overlapping or touching rectangles
  merged, list folded on overflow) records changed regions, and
  `gop_flush_rect()` converts only those regions from the 32-bit backbuffer to
  the GOP pixel format. The shared draw helpers in `shared/yeedraw.h` carry a
  clip rectangle on `YeeScreen` (`yee_set_clip()`/`yee_clear_clip()`; pixel,
  fill-rect, line, rect, hex, emblem, and text drawing all clip, and
  `yee_screen_init()` resets the clip to the full framebuffer for the console
  and bootloader). `desktop_raster_damage()` sets the clip to each damage
  rectangle, re-renders the scene once per rectangle, and adds the rectangle
  area to `raster_pixels`; the initial frame uses one full-screen damage
  rectangle. Focus changes also damage the Launcher window (its tiles mark the
  focused window), and cursor movement always damages the old and new cursor
  rectangles so a cursor at the resize grip cannot leave stale pixels. At exit
  an FNV-1a checksum of the incrementally rasterized backbuffer is compared
  with a full-scene redraw (`rastercheck=ok|fail`); a mismatch increments
  `bad` and fails the run. The preview wait loop uses `hlt` with interrupts
  enabled, so a keyboard IRQ or the PS/2 mouse IRQ12 wakes it (mouse events
  queued outside the preview are flushed on entry). The mouse driver
  (`kernel/drivers/mouse.c`) programs the 8042 aux port (aux IRQ/clock,
  defaults, streaming), probes IMEX/IMPS/standard modes, and decodes 3-byte or
  4-byte packets (deltas, buttons, wheel, side buttons) into a 32-event queue
  under `g_mouse_lock`. Left clicks hit-test topmost visible windows by
  z-order: a title-bar or body click calls `desktop_focus_window()` (focus plus
  raise), a dock tile click focuses and raises a visible matching window,
  and a left-button drag that starts on a title bar calls
  `desktop_move_window()`, clamping the window inside the work area with
  old/new damage merged. Body clicks do not drag; right/middle button bits are
  tracked but unused. Each window also stores saved normal geometry plus
  `minimized`, `maximized`, and `closed` flags. Three 12x12 title-bar buttons
  (minimize, maximize/restore, close) and a bottom-right 16x16 corner grip are
  hit-tested before the title/body regions; helper predicates define their
  geometry, and hidden windows are skipped by hit-testing, z-order selection,
  TAB focus, and WASD. Minimize and close clear visibility: an unfocused window
  leaves focus unchanged, while a focused window calls the topmost-visible
  focus fallback (`none` when no window is visible); dimmed dock tiles (black
  fill plus DIM outline/icon/text) mark hidden windows, and clicking such a
  dock tile reopens the window in its saved state, focuses, and raises it.
  Maximize fills the work area (8,42,1264,684 at 1280x800) and the same button
  restores the normal rectangle; title-bar drag and WASD move are ignored while
  maximized. Corner-grip dragging resizes the window, clamped to the work area
  and per-kind minimum sizes (Shell 340x190, Launcher 240x190, Explorer
  420x190, Settings 320x190), merging old/new damage. The pointer-input
  increment teaches `desktop_mouse_apply()` wheel, side-button, and
  acceleration behavior. Wheel deltas scroll the topmost visible window under
  the cursor (one row per notch, clamped to `0..window_max_scroll()`, with a
  LINE-coloured track and GOLD thumb whose position follows `scroll`); windows
  without lists report `max_scroll=0` with zero damage. The pointer-depth
  increment makes Settings scrollable too: a 16-row list (16 x 21 px rows, 8
  visible at the default height, `max_scroll=8`) beside Explorer's 16-row list
  (9 visible rows, `max_scroll=7`), both through the generic
  `window_max_scroll()` helper. Cursor acceleration is selectable via
  `desktop accel=off|burst|linear` (default `burst`): `accel_curve_gain()`
  returns 1x/1x/2x/2x/3x+ for `burst`, 1x/2x/3x+ for `linear`, and always 1x
  for `off`, applied to consecutive motion events in a 16-tick (160 ms) window
  of the 100 Hz `pit_ticks()` clock (burst indices 0–1, 2–3, 4+); a gap longer
  than the window, a wheel event, or a button change resets the burst. `C`
  calls `desktop_cycle_accel_curve()` (`burst` → `linear` → `off` → `burst`),
  resets the burst, logs `YEEYEEOS_DESKTOP_ACCEL ... accel_cycles=...`, and
  damages the Settings window when visible (its ACCEL CURVE row updates). The
  4th/5th side buttons navigate a focus history: 16-entry back and forward
  stacks are pushed on explicit focus changes (TAB, keys 1-4, click, dock open,
  focus handoff; new focus clears forward); back pops the previous
  still-visible window, focuses and raises it, and pushes the current focus
  onto the forward stack; forward does the reverse; an empty target stack logs
  `target=none` with zero damage, no frame, and never counts as a click. The
  top-bar hint reads `WHEEL LISTS  SIDES HISTORY  C ACCEL  TAB  ESC`. TAB and keys 1-4 change
  focus (and raise), WASD moves the focused window by 16 pixels inside the
  work area, and ESC exits, frees all 1,000 backbuffer pages, flushes stale
  mouse events, and lets the shell restore the kernel console. Markers are
  `YEEYEEOS_DESKTOP_ENTER ... mouse=ready|off`, `YEEYEEOS_DESKTOP_FRAME`,
  `YEEYEEOS_DESKTOP_FOCUS`, `YEEYEEOS_DESKTOP_RAISE`,
  `YEEYEEOS_DESKTOP_MOVE`, `YEEYEEOS_DESKTOP_MOUSE`, `..._CLICK`, `..._DRAG`,
  `..._MINIMIZE`, `..._MAXIMIZE`, `..._RESTORE`, `..._CLOSE`, `..._OPEN`,
  `..._RESIZE`, `YEEYEEOS_DESKTOP_WHEEL`, `YEEYEEOS_DESKTOP_SIDE`,
  `YEEYEEOS_DESKTOP_ACCEL`, and
  `YEEYEEOS_DESKTOP result=PASS ...` with `mouse_events`,
  `clicks`, `drags`, `minimizes`, `maximizes`, `restores`, `closes`, `opens`,
  `resizes`, `raster_pixels`, `rastercheck`, `wheels`, `scrolls`, `sides`,
  `accel_events`, `max_gain`, `curve`, and `accel_cycles`;
  `YEEYEEOS_DESKTOP_ENTER` appends `accel=<curve>`,
  `YEEYEEOS_DESKTOP_SIDE` appends `hist_back` and `hist_forward`, and
  `YEEYEEOS_DESKTOP_MOUSE` appends `raw_dx`,
  `raw_dy`, `gain`, and `wheel`. The preview verifies eight
  sample pixels and the cursor pixels in the backbuffer against the flushed
  framebuffer and checks that the PMM free-page count returns to its entry
  value. The `-smp 1` suite passes 22/22 checks in one QEMU boot: keyboard
  session (initial full-screen raster/flush 1,024,000 pixels in one rectangle;
  TAB focus frame 4 rectangles/446,492 pixels; D and S moves to
  (656,124)/(656,140) each in one merged rectangle, 149,732/151,380 pixels;
  4 frames, 2 moves, 1 focus change, 7 rectangles total, 1,771,604 flushed and
  rasterized pixels, bad=0, free pages 61,506 → 61,506, mouse_events=0,
  rastercheck=ok, wheels=0 scrolls=0 sides=0 accel_events=0 max_gain=0), mouse
  session (cursor at (640,400); move 60x40 to (700,440)
  with 2 rectangles/456 pixels; Explorer title click focuses shell→explorer
  with 4 rectangles/593,797 pixels; drag 64x32 moves Explorer to (204,402) with
  1 rectangle/167,211 pixels; Settings dock click focuses explorer→settings
  with 3 rectangles/653,082 pixels; body click title=0, no drag, zero damage;
  ESC PASS 16 frames, 2 focus changes, 32 rectangles total, 2,443,543 flushed
  and rasterized pixels, free pages 61,506 → 61,506, bad=0, mouse_events=21,
  clicks=4, drags=1, rastercheck=ok, wheels=0 scrolls=0 sides=0 accel_events=0
  max_gain=1), window-controls session (unfocused
  Explorer minimize hides it with 2 rectangles/224,395 pixels, focus stays
  shell, dock tile dims; dock click reopens at (140,370,499,265), focuses
  shell→explorer with 4 rectangles/593,797 pixels; maximize fills
  (8,42,1264,684) and restore returns (140,370,499,265), each 1
  rectangle/864,576 pixels; close hides focused Explorer and moves focus to
  Settings with 4 rectangles/546,079 pixels; dock click reopens the closed
  window with 4 rectangles/546,079 pixels; corner-grip press reports title=0
  and zero damage, then a (-40,-30) drag resizes Explorer to (140,370,459,235)
  with 1 merged rectangle/140,390 pixels; ESC PASS 30 frames, 3 focus changes,
  61 rectangles total, 4,813,792 flushed and rasterized pixels, free pages
  61,506 → 61,506, bad=0, mouse_events=37, clicks=7, drags=0, minimizes=1,
  maximizes=1, restores=1, closes=1, opens=2, resizes=1, rastercheck=ok,
  wheels=0 scrolls=0 sides=0 accel_events=0 max_gain=1; console restored), and
  pointer-depth session (cursor moves to Explorer at (300,450), eight
  wheel-down notches scroll rows 1..7 with 1 rectangle/132,235 pixels each and
  clamp at 7 with zero damage, eight wheel-up notches scroll rows 6..0 and
  clamp at 0; Settings scrolls rows 1..8 (`max_scroll=8`, each 1
  rectangle/109,940 pixels) and clamps in both directions; keys 2/3/1 focus
  Launcher, Explorer, and Shell; QMP side back presses pop Explorer, Launcher,
  and Shell (4 rectangles each; 593,797, 422,575, 446,492 pixels), a fourth
  back logs `target=none` with zero damage, one forward returns to Launcher, a
  new focus (key 4 → Settings, 3 rectangles/413,844 pixels) clears the forward
  stack (forward logs `target=none`), and two back presses return to Launcher
  and Shell (wheels=34 scrolls=30 sides=8, zero clicks); a six-event +10 QMP
  burst reports gains [1, 1, 2, 2, 3, 3] and dx [10, 10, 20, 20, 30, 30], then
  gain 1 after a 0.4 s pause; ESC PASS 56 frames, 10 focus changes, 96
  rectangles total, 9,287,456 flushed and rasterized pixels, free pages 61,506
  → 61,506, bad=0, mouse_events=65, clicks=0, drags=0, wheels=34, scrolls=30,
  sides=8, accel_events=4, max_gain=3, curve=burst, accel_cycles=0; shell
  restored); and an acceleration-curve session (`desktop accel=linear`: gains
  [1, 2, 3, 3, 3, 3] with dx [10, 20, 30, 30, 30, 30], pause resets to gain 1;
  `C` → `off` with all-1x moves (`YEEYEEOS_DESKTOP_ACCEL prev=linear
  current=off frame=9 damage_rects=1 flushed_pixels=109940 accel_cycles=1`);
  `C` → `burst` with gains [1, 1, 2, 2, 3, 3] (`prev=off current=burst
  frame=16 ... accel_cycles=2`); ESC PASS 23 frames, 32 rectangles total,
  1,252,582 flushed/rasterized pixels, bad=0, mouse_events=20, accel_events=9,
  max_gain=3, curve=burst, accel_cycles=2; shell restored `echo accel alive`);
  the twenty-second check confirms in all five sessions that `raster_pixels`
  equals `flushed_pixels`, is below `frames * 1,024,000`, and that
  `rastercheck=ok`; see `tests/desktop_test.py`. **Limits:** preview only —
  static demo content; wheel scrolling affects only the Explorer and Settings
  preview lists, horizontal tilt is ignored, side buttons only navigate the
  preview's focus history over the four preview windows, and acceleration
  curves apply only during the preview with no persisted configuration,
  sensitivity, or per-axis curve; there is no absolute tablet, USB
  mouse/touchpad, hotplug, real Shell/Launcher/Explorer/Settings applications,
  filesystem behind Explorer, user-space UI toolkit, GPU acceleration, or
  framebuffer PAT/cache-attribute
  setup. Closing a preview window keeps its dock tile and reopens the same
  static preview; it does not terminate a process. Rasterization is confined
  to damage rectangles, but each rectangle re-renders the whole scene under
  one clip; there is no per-window clip, occlusion culling inside a damage
  rectangle, scroll blitting, or layer cache. The preview runs in the kernel
  (`-smp 1` tested), not as a ring-3 desktop process.

- **Stack canary (`kernel/core/canary.c`, `arch.S`):** kernel built with
`-fstack-protector-strong -mstack-protector-guard=global`; guard seeded from
RDTSC before the first C frame; `__stack_chk_fail` panics. `fault canary`
overflows a real 16-byte local buffer to exercise the failure path.
- **Kernel memory hardening (`kernel/memory/vmm.c`, `kernel/core/hardening.c`):**
4 KiB identity-map split with W^X permissions, guard pages below every kernel
stack and IST1, restoration of dynamic guard mappings before PMM reuse, and
`hardening`/`fault` QA commands. `tests/hardening_test.py` checks 10 results in
fresh QEMU boots: boot self-test, `hardening` status, guard writes, read-only
writes, NX execution, and canary overflow.
- **Syscalls:** 16 calls (0..15), see [SYSCALLS.md](SYSCALLS.md).

## What is deliberately absent

The following are not part of 0.3.0 and should not be inferred from this
document: default-enabled kernel-task execution on APs beyond the opt-in
`ktasks` path for kworker (shell/global idle stay CPU0), cross-CPU kernel
preemption (vector 49 reschedule IPIs only wake idle APs; vector 50 call IPIs
run bounded interrupt-context callbacks), continuous cross-CPU
stress/fuzzing (the bounded `stress` command exists), x2APIC, MSI, multi-IOAPIC
routing, ACPI AML/MCFG/DSDT, KASLR/ASLR, AVX-512 or other XCR0 state, XSAVE
compaction, huge-page identity mappings, shared memory,
signals, timeouts, nonblocking/line-edited console input, fd duplication,
path-based `exec`/argv/env, dynamic linking, in-OS YEF loading, copy-on-write
fork, continuous fuzzing, allocation-rollback fault injection, framebuffer
cache attributes, physical
hardware validation, PCIe resource assignment or device drivers, storage,
filesystem, network, full desktop applications (only the kernel-mode desktop
preview exists), persisted cursor sensitivity or per-axis acceleration
settings, wheel scrolling outside the static Explorer/Settings lists,
USB mouse/touchpad input, real application window lifecycle (preview-level
controls exist only for the static preview), per-window clipping, occlusion
culling inside damage rectangles, layer caches, a user-space
UI toolkit, GPU acceleration, and all YeeYee applications. PCI configuration
space is read for inventory only. [PROJECT_STATUS.md](../PROJECT_STATUS.md) lists
the tested state and limits; [ROADMAP.md](ROADMAP.md) lists later work.
