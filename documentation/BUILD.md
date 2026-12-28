# YeeYeeOS Build Guide (0.3.0 Developer Preview)

## Tested host toolchain

The 0.3.0 build and tests were verified on Ubuntu 24.04.5 LTS (x86-64) with:

| Component | Version / package |
| --- | --- |
| C compiler for kernel, user demo, and host tools | GCC 13.3.0 (`gcc`) |
| Binutils / GAS / ELF linker | GNU binutils 2.42 (`ld`, `as`, `objcopy`) |
| PE compiler for the UEFI loader | mingw-w64 GCC 13.2 (`gcc-mingw-w64-x86-64`, binary `x86_64-w64-mingw32-gcc-posix`) |
| Make | GNU Make |
| FAT boot image | `dosfstools` 4.2 (`mkfs.fat`), `mtools` 4.0.43 (`mmd`, `mcopy`, `mdir`) |
| ISO creation | `xorriso` 1.5.6 |
| Emulator | QEMU 8.2.2 (`qemu-system-x86_64`) with KVM |
| Firmware | OVMF 2024.02 (`OVMF_CODE_4M.fd`, `OVMF_VARS_4M.fd`) |
| Test harness | Python 3 (standard library only) |

Assembly is written for the GNU assembler (`.S` files with GAS syntax). NASM is
not required.

Install on Ubuntu 24.04:

```bash
sudo apt-get update
sudo apt-get install -y build-essential gcc-mingw-w64-x86-64 dosfstools mtools \
    xorriso qemu-system-x86 ovmf python3
```

Check the tools:

```bash
make check-tools
```

`scripts/check-tools.sh` also accepts an existing OVMF installation found under
`/usr/share/OVMF`, `/usr/share/ovmf`, `/usr/share/edk2/ovmf`, or a local
toolchain path via standard environment variables (`OVMF_DIR`, `OVMF_CODE`,
`OVMF_VARS`).

## Build outputs

```text
build/BOOTX64.EFI                              UEFI PE32+ bootloader
build/kernel.elf                               ELF64 kernel at 0x100000 (198,472 bytes; demo, child, and AP trampoline embedded)
build/ap_trampoline.bin                        139-byte AP startup trampoline linked at physical 0x8000
build/efiboot.img                              4 MiB FAT12 El Torito boot image
build/YeeYeeOS-0.3.0-devpreview-x86_64.iso     UEFI bootable ISO
build/user/demo.o                              Ring-3 demo, relocatable ELF64 object
build/user/demo.elf                            Ring-3 demo linked at 0x8000000000
build/user/demo.bin                            Flat binary embedded in the kernel (3,880 bytes)
build/user/child.elf                           Static ELF64 child loaded by exec(1) (5,104 bytes)
build/obj/user_demo_blob.o                     Binary blob object with yee_user_app_* symbols
build/obj/user_child_elf_blob.o                ELF64 blob object with yee_child_elf_* symbols
build/yef                                      YEF host packager/validator (tool 0.1.0)
```

Commands:

```bash
make                # same as make image
make bootloader     # build/BOOTX64.EFI
make kernel         # build/kernel.elf (builds the user demo first)
make yef            # build/yef
make image          # boot image and ISO
make test           # QEMU + OVMF boot/process (48), APIC (5), per-CPU (5), AP startup (6), AP interrupt (6), IPI (5), SMP scheduler (6), stress (5), kernel-task AP (5), call-IPI (5), desktop preview (22), and hardening (10) checks = 128
make test-apic      # QEMU + OVMF ACPI MADT / LAPIC / IOAPIC checks only (5)
make test-percpu    # QEMU + OVMF `-smp 2` per-CPU and spinlock checks only (5)
make test-smp       # QEMU + OVMF `-smp 2` AP startup and timer calibration checks only (6)
make test-apirq     # QEMU + OVMF `-smp 4` per-AP TSS/IST1, LAPIC timer, and calibration checks only (6)
make test-ipi       # QEMU + OVMF `-smp 4` IPI/TLB shootdown and cross-CPU lock checks only (5)
make test-smp-sched # QEMU + OVMF `-smp 4` multi-CPU scheduler checks only (6)
make test-stress    # QEMU + OVMF `-smp 4` sustained cross-CPU stress checks only (5)
make test-ktask     # QEMU + OVMF `-smp 4` kernel-task AP dispatch checks only (5)
make test-callipi   # QEMU + OVMF `-smp 4` synchronous call-function IPI checks only (5)
make test-desktop   # QEMU + OVMF `-smp 1` desktop preview/compositor/mouse/window-controls/pointer-input/accel-curve checks only (22)
make test-hardening # QEMU + OVMF hardening fault-injection checks only (10)
make test-yef       # host YEF tests (17 checks)
make test-all       # make test + make test-yef
make run            # interactive QEMU window and COM1 in the terminal
make clean          # remove build/ and iso_root/
```

### Compiler and linker flags

UEFI bootloader (`boot/uefi/boot.c`):

```text
x86_64-w64-mingw32-gcc-posix -std=c17 -ffreestanding -fno-stack-protector
  -fno-stack-check -mno-red-zone -fshort-wchar -O2 -Wall -Wextra -Werror
  -nostdlib -Wl,--subsystem,10 -Wl,-e,efi_main -Wl,--no-insert-timestamp
  -o build/BOOTX64.EFI boot/uefi/boot.c
```

Kernel (`kernel/`, `shared/`):

```text
gcc -std=c17 -ffreestanding -fstack-protector-strong
  -mstack-protector-guard=global -fno-pic -fno-pie -fno-builtin
  -mno-red-zone -mno-mmx -mno-sse -mno-sse2 -mcmodel=small -O2 -Wall -Wextra -Werror
  -Ikernel/include -c <source> -o <object>
ld -T kernel/linker.ld -nostdlib -z max-page-size=0x1000 -z noexecstack
  -o build/kernel.elf <objects>
```

Kernel objects include the scheduler, IPC, ELF loader, hardening, and syscall
sources plus `kernel/scheduler/switch.S`, `kernel/syscalls/syscall_entry.S`,
`kernel/arch/x86_64/smp.c`, the embedded demo blob
`build/obj/user_demo_blob.o`, the embedded child ELF
`build/obj/user_child_elf_blob.o`, and the embedded AP trampoline blob
`build/obj/ap_trampoline_blob.o` (`ap_trampoline.bin`, linked standalone at
`0x8000` from `kernel/arch/x86_64/ap_trampoline.S` and
`kernel/ap_trampoline.ld`). `kernel/core/canary.c` is compiled separately
with `-fno-stack-protector`; `arch.S` seeds `__stack_chk_guard` from RDTSC before
calling `kernel_main`, so every protected C frame uses the same guard value.

Ring-3 demo (`user/demo.c`) and child (`user/child.c`), linked by `user/linker.ld`
with `-Ishared -Iuser/sdk`:

```text
gcc -std=c17 -ffreestanding -fno-builtin -fno-stack-protector -fno-pic -fno-pie
  -mno-red-zone -mno-mmx -mno-sse -mno-sse2 -fno-asynchronous-unwind-tables
  -fno-unwind-tables -mcmodel=large -O2 -Wall -Wextra -Werror -Ishared
  -c user/demo.c -o build/user/demo.o
ld -T user/linker.ld -nostdlib --build-id=none -z max-page-size=0x1000
  -o build/user/demo.elf build/user/demo.o
objcopy -O binary build/user/demo.elf build/user/demo.bin
objcopy -I binary -O elf64-x86-64 -B i386:x86-64
  --redefine-sym _binary_build_user_demo_bin_start=yee_user_app_start
  --redefine-sym _binary_build_user_demo_bin_end=yee_user_app_end
  --redefine-sym _binary_build_user_demo_bin_size=yee_user_app_size
  build/user/demo.bin build/obj/user_demo_blob.o
```

`-mcmodel=large` is required because the demo is linked at 512 GiB
(`0x8000000000`), outside the range of the small code model. `user/linker.ld`
asserts that `.data` and `.bss` are empty: the kernel maps the flat demo image
read-only, so the demo keeps all state on its stack or in registers. User C
code is still compiled `-mno-sse -mno-mmx`; the demo's SSE/AVX preservation
checks use inline assembly for XMM0/XMM1 and YMM2, whose state the kernel now
saves with XSAVE/XRSTOR (FXSAVE fallback). `user/child.elf` is embedded
byte-for-byte with `objcopy -I binary` and loaded by `exec(1)`.

The repo still uses the host x86-64 GCC in freestanding mode. Because the build
host and target are both x86-64 and no hosted runtime is linked, a separate
`x86_64-elf` GCC toolchain is not required. The UEFI loader needs a PE-capable
compiler, hence mingw-w64.

### Boot image layout

1. `truncate -s 4M build/efiboot.img`
2. `mkfs.fat --invariant -F 12 -n YEEYEEEFI build/efiboot.img`
3. Copy `EFI/BOOT/BOOTX64.EFI`, `EFI/YEEYEE/kernel.elf` (198,472 bytes), and
   `EFI/YEEYEE/boot.cfg` into the FAT image with `mmd`/`mcopy`.
4. Put `efiboot.img` in the ISO root and create an El Torito UEFI boot record
   with `xorriso -as mkisofs ... -eltorito-platform efi -eltorito-boot
   efiboot.img -no-emul-boot`.

The FAT image is required: OVMF's SimpleFileSystem driver mounts the El Torito
image as a FAT volume and reads the kernel through UEFI file protocols. The user
demo is not a file on the FAT image; it is linked inside `kernel.elf`.

## Running under QEMU

```bash
make run
# or, explicitly:
./scripts/run-qemu.sh build/YeeYeeOS-0.3.0-devpreview-x86_64.iso
```

The script selects KVM when `/dev/kvm` is readable and writable, otherwise QEMU
TCG. It copies the OVMF variables template to `build/OVMF_VARS_run.fd` so
firmware settings stay per-run. QEMU uses `-machine q35 -m 256M -smp 1 -nic none
-vga std`; no network device is attached. Serial output goes to the terminal.
The automated boot, APIC, and hardening tests use `-smp 1`; `tests/percpu_test.py`
and `tests/smp_test.py` use `-smp 2` to start and check the second CPU;
`tests/apirq_test.py` uses `-smp 4` to check three APs with per-AP TSS/IST1
and LAPIC timers; `tests/ipi_test.py`, `tests/smp_sched_test.py`, `tests/stress_test.py`,
`tests/ktask_test.py`, and `tests/callipi_test.py` use `-smp 4` to check
cross-CPU IPIs/TLB shootdowns, multi-CPU scheduling of ring-3 tasks, the
bounded cross-CPU stress command, opt-in kernel-task dispatch on APs, and
synchronous call-function IPIs; `tests/desktop_test.py` uses `-smp 1` to check
the kernel-mode desktop preview in five sessions (keyboard, PS/2 mouse,
window controls, pointer input, and acceleration curves),
compositor damage flushes, pointer interactions, and framebuffer pixels.

To run headless with the test harness:

```bash
make test
```

The test launches `qemu-system-x86_64` with a Unix monitor socket and a serial
log file, waits for boot markers, takes `screendump` images, sends PS/2 keys
through the monitor (`sendkey`) and mouse input (`mouse_move`, `mouse_button`)
for the desktop mouse and window-controls sessions, and checks serial output
and PNG captures. It
first parses the boot `YEEYEEOS_HW_BEGIN` ... `YEEYEEOS_HW_END devices=N` block
and its `YEEYEEOS_PCI` lines, then sends `hw` and checks the human-readable
inventory and repeated markers. For the ring-3 demo it sends `user`, waits for
`YEEYEEOS_USER pid=5 read-wait`, types `hi` plus Enter through `sendkey`, then
waits for `YEEYEEOS_PROC_DONE spawned=7 exited=5 faults=2`. It parses the ten
`YEEYEEOS_USER pid=... step=... tick=...` step lines, checks at least four PID
transitions (timer preemption), checks fault, rejection (`badptr`, `badcall`,
`badread`, `badfd`), and `sse=ok`/`avx=ok` markers plus the CPU-state hardening
marker, stack canary, ELF loader self-test, scheduler aging self-test, IPC init,
and kworker thread marker. It checks fork/exec of child PID 7, pipe + message
queue + waitpid status 7, `brk`/guard rejection, `prio`/`sleep`, the
`TASK_BLOCK`/`TASK_WAKE` console sequence, `read=ok line=hi`, exit status 0 for
PIDs 1, 2, 5, and 6, sends `echo scheduler alive` to prove the shell resumes,
then runs the `panic` test. The `sched` shell command checks kworker loop count
and task/priority listing.

`make test` also runs `tests/apic_test.py`. It boots one fresh QEMU session with
the same ISO and checks five results: the `YEEYEEOS_ACPI` MADT marker (enabled
CPU, LAPIC, IOAPIC, overrides, BSP APIC ID), the `YEEYEEOS_INTERRUPTS` active
APIC/timer/keyboard/mouse-route marker, the `apic` shell command output, two `ticks` reads advancing
at 100 Hz, and `status` reporting `interrupts: mode=apic timer=lapic`. The
recorded result is 5/5 APIC checks in 5.78 s (`2,991,485` counts over 5 PIT ticks
→ `598,297` counts/tick; ticks `129 → 196`).

`make test` then runs `tests/percpu_test.py` with `-smp 2`. It boots one fresh
QEMU session with the same ISO and checks five results: the per-CPU and spinlock
boot self-tests pass; `YEEYEEOS_SPINLOCK_CONTENTION` shows real timer-IRQ
contention (`busy=1 acquired=1 checks=2`); `percpu` reports `present=2 online=2
max=16` with a 64-byte-aligned GS base (`0x15eac0`) and both APIC 0 (stack
`0x1c6000`, IST1 `0x14e000`) and APIC 1 (stack `0xae4000`, IST1 `0x12f000`) online
with TSS `0x28`, unmapped IST1 guards, and `ipis=3`/`tlb_seq=3` (CPU1 switches
stay 0 because this suite has no user tasks); the BSP IRQ count advances
(128 → 248, `timer_ticks` 113 → 219, switches=36) while CPU1 services its own
timer (IRQs 88 → 195, `timer_ticks` 88 → 195, switches=0); CPU0 records its
5-tick calibration (`per_tick=601274`, counts=3006374, ticks=5) and CPU1 its
10-tick calibration (`per_tick=600996`, counts=6009960, ticks=10);
boot logs `YEEYEEOS_SMP_IPI_SELFTEST result=PASS cpus=2 acked=1 ipis=1 seq=1`
and `YEEYEEOS_SPINLOCK_XCPU_CONTENTION busy=1 acquired=1 checks=2 cpus=2`; and
`status` reports `cpu: 2 online of 2 per-CPU slot(s)`. The recorded result is
5/5 per-CPU checks in 6.16 s.

`make test` then runs `tests/smp_test.py` with `-smp 2`. It boots one fresh QEMU
session with the same ISO and checks six results: the AP trampoline and startup
markers pass (`139 bytes`, AP stack `0xae4000`, TSS `0x28`, IST1 `0x12f000`,
`aps_started=1`, `ap_timers=1`, `YEEYEEOS_AP_TIMER` 2 IRQs/2 ticks); CPU1's
calibration marker matches its `percpu` fields (`YEEYEEOS_AP_CALIBRATION cpu=1
per_tick=602380 counts=6023807 ticks=10 bsp_per_tick=602501`, `per_tick=602380`
in `AP_ONLINE`/`AP_TIMER`, within 10% of the BSP rate); `percpu` reports both
CPUs online (`present=2 online=2`) in separate slots, stacks, and IST1 stacks
and shared `tlb_seq=3`; CPU1 runs its own LAPIC timer with zero switches before
user tasks exist (IRQs 89 → 196, `timer_ticks` 89 → 196) while the BSP IRQ
count advances (127 → 246, switches=36) and the BSP keeps servicing timer IRQs;
the IPI selftest (`cpus=2 acked=1 ipis=1 seq=1`) and cross-CPU contention
(`busy=1 acquired=1 checks=2 cpus=2`) markers are present; and `status`
reports `cpu: 2 online of 2 per-CPU slot(s)`.
The recorded result is 6/6 AP startup checks in 7.57 s.

`make test` then runs `tests/apirq_test.py` with `-smp 4`. It boots one fresh
QEMU session with the same ISO and checks six results: boot logs per-AP
`YEEYEEOS_AP_ONLINE`, `YEEYEEOS_AP_CALIBRATION`, and `YEEYEEOS_AP_TIMER`
markers for CPU1–3 (APIC 1–3, stacks `0xae4000`/`0xae9000`/`0xaee000`, TSS
`0x28`, IST1 `0x12f000`/`0x131000`/`0x133000`, all guards unmapped, all with
`per_tick`) and
`YEEYEEOS_SMP_SELFTEST result=PASS present=4 online=4 aps_started=3 ap_timers=3`;
`percpu` reports 4 online of 4 slots with distinct stacks and IST1 stacks
(CPU0 stack `0x1c6000`, IST1 `0x14e000`), TSS `0x28`, unmapped IST1 guards, and
each CPU's calibration fields (BSP 5 PIT ticks: `per_tick=601179`,
counts=3005895; APs 10 ticks each: 601052/6010520, 601062/6010629,
600989/6009899); boot logs the IPI selftest (`cpus=4 acked=3 ipis=3 seq=5`) and
cross-CPU contention (`busy=3 acquired=3 checks=6 cpus=4`); over ~0.6 s every
AP's `timer_ticks` and IRQs advance by 146/146/147 (BSP +144 ticks/+158 IRQs);
in this pre-demo suite APs keep their stacks and do not context-switch
(switches=0) while BSP switches 17 → 38; and the `hardening` shell command
reports `ap_ist1=unmapped` with `YEEYEEOS_HARDENING_DONE result=PASS` while
`status` reports `cpu: 4 online of 4 per-CPU slot(s)`. The recorded result is
6/6 AP interrupt checks in 7.85 s.

`make test` then runs `tests/ipi_test.py` with `-smp 4`. It boots one fresh
QEMU session with the same ISO and checks five results: boot logs
`YEEYEEOS_SMP_IPI_SELFTEST result=PASS cpus=4 acked=3 ipis=3 seq=5`,
`YEEYEEOS_SPINLOCK_XCPU_CONTENTION busy=3 acquired=3 checks=6 cpus=4`, and the
4-CPU AP timer self-test; `percpu` reports distinct stacks and IST1 stacks, TSS
`0x28`, unmapped guards, BSP `ipis=0`, AP `ipis=7/5/3`, and shared
`tlb_seq=7`; the `user` demo completes with all APs online and 14 TLB
shootdowns advance `tlb_seq` to 21 with total IPI delivery +42 (AP deltas
+12/+14/+14, BSP +2; AP totals 19/19/17); after 0.5 s idle each AP's timer
 ticks/IRQs advance by 135/136/136, AP switches stay frozen at 6/2/7, AP IPI
counts stay frozen at 19/19/17, and BSP switches 62 → 82; and `hardening`
reports `ap_ist1=unmapped` while `status` reports `cpu: 4 online of 4 per-CPU
slot(s)`. The recorded result is 5/5 IPI checks in 10.6 s.

`make test` then runs `tests/smp_sched_test.py` with `-smp 4`. It boots one
fresh QEMU session and checks six results: all 4 CPUs are online with distinct
stacks, zero AP switches/dispatches, and zero reschedule counters before any
user task exists; the `user` demo completes with child PID 7, blocking pipe
read, message queue, `waitpid` status 7, `brk`/guard, `prio`/`sleep`, both
isolated faults, and SSE/AVX preserved; after the demo AP user dispatches are
3/1/4 (total 8), AP switches 6/2/7, AP last PIDs 5/2/1, and BSP dispatches 7;
idle APs are woken by vector 49 reschedule IPIs (`resched_ipis=7/1/4`,
matching `resched_wakes=7/1/4`, BSP 0); APs are back on their idle stacks
(`0xae4000`/`0xae9000`/`0xaee000`) with TSS `0x28`, unmapped IST1 guards, and
shared `tlb_seq=21`; over 0.5 s idle AP timer ticks advance by 134/135/135
while AP switches/dispatches stay 6/2/7, AP IPIs stay 20/19/16, reschedule
counters stay 7/1/4, BSP switches advance 82 → 135, and `echo sched alive`
proves the shell responds. The recorded result is 6/6 SMP scheduler checks in
12.87 s.

`make test` then runs `tests/stress_test.py` with `-smp 4`. It boots one fresh
QEMU session and checks five results: boot brings four CPUs online with the
stock IPI/contention self-tests, shared `tlb_seq=7`, AP IPIs 7/5/3, and zero AP
switches; the `stress` command reports `YEEYEEOS_SMP_STRESS result=PASS cpus=4
rounds=32 lock_ops=3072 pmm_ops=3072 heap_ops=3072 guard_ops=128 fail=0`; the
shared `tlb_seq` advances 7 → 167 (+160 = 32 stress barriers + 128 guard
shootdowns), every AP receives 160 more IPIs, the BSP receives none, AP
switches stay 0, and stacks/TSS/IST1 guards stay stable; PMM free pages return
to 61,467 and heap usage returns to 0 KB in 0 blocks; and `hardening` reports
`ap_ist1=unmapped`, `status` shows 4 online of 4, and `echo stress alive`
answers. The recorded result is 5/5 stress checks in 11.45 s.

`make test` then runs `tests/ktask_test.py` with `-smp 4`. It boots one fresh
QEMU session and checks five results: AP kernel dispatch and user dispatch
counters are zero before enable; `ktasks` reports
`YEEYEEOS_AP_KTASK result=PASS cpus=4 ap_dispatches=3 ap_cpus=1 owner_cpu=1
loops_before=6 loops_after=9`; per-AP lines show all three kworker dispatches
on CPU1 and none on CPU2 and CPU3, all user dispatch deltas 0,
with AP kernel dispatches [3,0,0], switches [6,0,0],
and kworker `owner_cpu=1`;
after disable AP kernel dispatches stay frozen [3,0,0], AP switches [6,0,0],
AP user dispatches [0,0,0], kworker returns to CPU0 (loops 13 → 19) while AP
timer ticks advance +257/256/256; and a later `user` demo runs on APs with
user dispatches [4,3,4] and AP kernel dispatches frozen [3,0,0]. The recorded
result is 5/5 kernel-task AP checks in 17.84 s.

`make test` then runs `tests/callipi_test.py` with `-smp 4`. It boots one fresh
QEMU session and checks five results: boot state has zero call-IPI counters and
legacy `ipis=[0,7,5,3]`; the `callipi` command reports
`YEEYEEOS_SMP_CALLIPI result=PASS cpus=4 aps=3 broadcasts=16 singles=3
callbacks=51 seq_delta=19 bad=0 rejected=4`; each AP receives 17 call IPIs with
final `call_seq` deltas [17,18,19] while CPU0 and legacy IPI/TLB counters stay
unchanged; an idle interval keeps call and legacy IPI counters frozen while AP
timer ticks advance +141/142/141 and the shell responds; and a later `user`
demo runs on APs (user dispatches [5,4,5]) with call-IPI counters frozen and
hardening/status healthy. The recorded result is 5/5 call-IPI checks in 15.01 s.

`make test` then runs `tests/desktop_test.py` with `-smp 1`. It boots one fresh
QEMU session and runs five `desktop` sessions in the same boot: a keyboard
session, a PS/2 mouse session, a window-controls session, a pointer-depth
session, and an acceleration-curve session (the boot log reports
`YEEYEEOS_MOUSE detected=1 protocol=imex`, and
`YEEYEEOS_DESKTOP_ENTER ... backbuffer=0xadf000 ... mouse=ready accel=burst`). It checks twenty-two results. Every
session result ends with `raster_pixels` and `rastercheck=ok|fail`: the shared
`YeeScreen` draw clip limits rasterization to each damage rectangle, and at
exit an FNV-1a checksum of the incrementally rasterized backbuffer must match
a full-scene redraw. Keyboard
session: the `desktop` command enters the preview, renders four windows into a
4,096,000-byte PMM-backed backbuffer at `0xadf000`, and reports an initial
full-screen rasterization and flush of 1,024,000 pixels in one damage rectangle
with the
framebuffer pixel check ok; TAB changes focus with 4 damaged rectangles and a
446,492-pixel flush; D and S move the focused Launcher window to (656,124) and
(656,140) with one merged rectangle and 149,732/151,380 flushed pixels; ESC
exits with `YEEYEEOS_DESKTOP result=PASS windows=4 frames=4 moves=2
focus_changes=1 rects_total=7 flushed_pixels=1771604 full_pixels=1024000
free_before=61506 free_after=61506 pixcheck=ok bad=0 mouse_events=0 clicks=0
drags=0 minimizes=0 maximizes=0 restores=0 closes=0 opens=0 resizes=0
raster_pixels=1771604 rastercheck=ok wheels=0 scrolls=0 sides=0 accel_events=0
max_gain=0 curve=burst accel_cycles=0`, then
the console is restored and the shell answers a marker command; and the saved
screendump contains the expected desktop palette/window pixels. Mouse session:
the cursor starts at (640,400) and the screendump shows the
white-filled/black-tipped arrow; a `mouse_move 60 40` moves it to (700,440)
with 2 damage rectangles/456 flushed pixels and restores the old cursor
pixels; a left click on the Explorer title bar at (300,385) focuses
shell→explorer and raises Explorer with 4 rectangles/593,797 pixels, turning
the Explorer title green and the Shell title unfocused; pressing and dragging
the title bar by (64,32) moves Explorer to (204,402) with 1 merged
rectangle/167,211 pixels and restores the old body pixels; a left click on the
Settings dock tile at (862,764) focuses explorer→settings with 3
rectangles/653,082 pixels, turning the Settings title gold and Explorer
unfocused; a body click at (800,560) reports title=0, zero damage, and no drag;
ESC exits with `YEEYEEOS_DESKTOP result=PASS windows=4 frames=16 moves=0
focus_changes=2 rects_total=32 flushed_pixels=2443543 full_pixels=1024000
free_before=61506 free_after=61506 pixcheck=ok bad=0 mouse_events=21 clicks=4
drags=1 minimizes=0 maximizes=0 restores=0 closes=0 opens=0 resizes=0
raster_pixels=2443543 rastercheck=ok wheels=0 scrolls=0 sides=0 accel_events=0
max_gain=1 curve=burst accel_cycles=0`, frees
the backbuffer, restores the console, and the shell answers `echo mouse
alive`. Window-controls session: the Explorer minimize button at (593,384)
hides the unfocused window with 2 damage rectangles/224,395 pixels, keeps
focus shell, leaves the Shell window visible behind it, and dims the Explorer
dock tile (`YEEYEEOS_DESKTOP_MINIMIZE window=explorer frame=3 damage_rects=2
flushed_pixels=224395 focus=shell minimized=1`); a click on the Explorer dock
tile at (714,764) reopens it in normal state at (140,370,499,265), focuses
shell→explorer, and raises it (4 rectangles/593,797 pixels;
`YEEYEEOS_DESKTOP_OPEN window=explorer state=normal ... opens=1`); the
Explorer maximize button at (609,384) fills the work area (8,42,1264,684) with
1 rectangle/864,576 pixels and the restore button at (1242,56) returns to
(140,370,499,265) with 1 rectangle/864,576 pixels; the close button at
(625,384) hides focused Explorer, moves focus to Settings, and dims its dock
tile (4 rectangles/546,079 pixels); the Explorer dock tile at (714,764) reopens
the closed window and focuses settings→explorer (`..._OPEN ... opens=2`, 4
rectangles/546,079 pixels); pressing Explorer's corner grip at (633,629)
reports title=0 with zero damage, and dragging (-40,-30) resizes it to
(140,370,459,235) with 1 merged rectangle/140,390 pixels, restored old corner
pixels, and a new green grip; ESC exits with `YEEYEEOS_DESKTOP result=PASS
windows=4 frames=30 moves=0 focus_changes=3 rects_total=61 flushed_pixels=4813792
full_pixels=1024000 free_before=61506 free_after=61506 pixcheck=ok bad=0
mouse_events=37 clicks=7 drags=0 minimizes=1 maximizes=1 restores=1 closes=1
opens=2 resizes=1 raster_pixels=4813792 rastercheck=ok wheels=0 scrolls=0
sides=0 accel_events=0 max_gain=1 curve=burst accel_cycles=0`, frees the
backbuffer, restores the console, and the shell answers `echo controls alive`; the eight
`desktop-controls-*.png` captures pass palette/window checks. Pointer-depth
session: the cursor moves to Explorer at (300,450); eight wheel-down notches
scroll the 16-row list to the maximum row 7 (`YEEYEEOS_DESKTOP_WHEEL
target=explorer scroll=1 max_scroll=7 delta=1 frame=5 damage_rects=1
flushed_pixels=132235 wheels=1 scrolls=1` through `scroll=7`), the ninth
clamps at 7 with zero damage, eight wheel-up notches scroll back to 0 and the
ninth clamps at 0; the `desktop-wheel-scroll.png` and `desktop-wheel-top.png`
captures confirm the gold thumb at the bottom and top of the track; the cursor
moves to Settings at (900,560), where nine wheel-down notches scroll the new
16-row list to row 8 (`YEEYEEOS_DESKTOP_WHEEL target=settings scroll=1
max_scroll=8 delta=1 frame=24 damage_rects=1 flushed_pixels=109940 wheels=17
scrolls=15` through `scroll=8`), the ninth clamps at 8 with zero damage, nine
wheel-up notches scroll back to 0 and the ninth clamps at 0 (the
`desktop-settings-scroll.png` capture confirms the bottom thumb); keys 2/3/1
focus Launcher, Explorer, and Shell; QMP `input-send-event` side buttons
report three back presses `target=explorer` (`frame=43 ...
flushed_pixels=593797 sides=1 hist_back=2 hist_forward=1`), `target=launcher`
(`frame=44 ... flushed_pixels=422575 sides=2 hist_back=1 hist_forward=2`), and
`target=shell` (`frame=45 ... flushed_pixels=446492 sides=3 hist_back=0
hist_forward=3`), a fourth back `target=none` with zero damage (`hist_back=0
hist_forward=3`), one forward `target=launcher` (`sides=5 hist_back=1
hist_forward=2`), key 4 focusing Settings (3 rectangles/413,844 pixels) and
clearing the forward stack, a forward press `target=none` (`hist_forward=0`),
and two back presses `target=launcher` (3 rectangles/413,844 pixels) and
`target=shell` (4 rectangles/446,492 pixels), with no click counter change;
the `desktop-side-back.png`/`-forward.png` captures pass palette/window
checks; six QMP relative-motion events of +10 in one burst move the cursor
10, 10, 20, 20, 30, 30 pixels with gain 1, 1, 2, 2, 3, 3 (`raw_dx=10`), and a
+10 move after a 0.4 s pause moves 10 pixels with gain 1; ESC exits with
`YEEYEEOS_DESKTOP result=PASS windows=4 frames=56 moves=0 focus_changes=10
rects_total=96 flushed_pixels=9287456 full_pixels=1024000 free_before=61506
free_after=61506 pixcheck=ok bad=0 mouse_events=65 clicks=0 drags=0
minimizes=0 maximizes=0 restores=0 closes=0 opens=0 resizes=0
raster_pixels=9287456 rastercheck=ok wheels=34 scrolls=30 sides=8
accel_events=4 max_gain=3 curve=burst accel_cycles=0`, frees the backbuffer,
restores the console, and the shell answers `echo pointer alive`.
Acceleration-curve session: `desktop accel=linear` logs
`YEEYEEOS_DESKTOP_ENTER ... mouse=ready accel=linear`; six rapid +10 moves
report gains [1, 2, 3, 3, 3, 3] and dx [10, 20, 30, 30, 30, 30], and a +10
move after a 0.4 s pause reports gain 1; `C` logs
`YEEYEEOS_DESKTOP_ACCEL prev=linear current=off frame=9 damage_rects=1
flushed_pixels=109940 accel_cycles=1` and six +10 moves stay at 1x; `C` logs
`prev=off current=burst frame=16 damage_rects=1 flushed_pixels=109940
accel_cycles=2` (the Settings window in the damaged rectangle), and six +10
moves report gains [1, 1, 2, 2, 3, 3] before a paused move uses gain 1; ESC
exits with `YEEYEEOS_DESKTOP result=PASS windows=4 frames=23 moves=0
focus_changes=0 rects_total=32 flushed_pixels=1252582 full_pixels=1024000
free_before=61506 free_after=61506 pixcheck=ok bad=0 mouse_events=20 clicks=0
drags=0 minimizes=0 maximizes=0 restores=0 closes=0 opens=0 resizes=0
raster_pixels=1252582 rastercheck=ok wheels=0 scrolls=0 sides=0
accel_events=9 max_gain=3 curve=burst accel_cycles=2`, frees the backbuffer,
restores the console, and the shell answers `echo accel alive`; the
`desktop-accel-linear.png` capture passes palette/window checks. The
twenty-second check confirms for all five sessions that `raster_pixels` equals
`flushed_pixels` and is below `frames * 1,024,000`, with `rastercheck=ok`. The recorded result
is 22/22 desktop preview checks in 57.81 s.

`make test` then runs `tests/hardening_test.py`, which boots eight fresh QEMU
sessions with the same ISO: one `hardening` status session and seven single-shot
fault-injection sessions (`fault stack`, `ist`, `kstack`, `text`, `rodata`,
`nx`, `canary`). It checks the guard CR2/error (`0x2`), RX/R-NX write error
(`0x3`), NX execute error (`0x11`), or canary software panic, and checks that
each probe did not survive. The recorded result is 10/10 hardening checks in
41.17 s, in addition to 48/48 boot checks in 14.45 s.

On a host with `/dev/kvm` the test runs with `-accel kvm -cpu host`; otherwise it
falls back to `-accel tcg -cpu qemu64`. The recorded evidence (48/48 boot checks
in 14.45 s, 5/5 APIC checks in 5.78 s, 5/5 per-CPU checks in 6.16 s, 6/6 AP
startup checks in 7.57 s, 6/6 AP interrupt checks in 7.85 s, 5/5 IPI checks in
10.6 s, 6/6 SMP scheduler checks in 12.87 s, 5/5 stress checks in 11.45 s, 5/5
kernel-task AP checks in 17.84 s, 5/5 call-IPI checks in 15.01 s, 22/22 desktop
preview checks in 57.81 s, and 10/10 hardening checks in 41.17 s) used KVM
with a host CPU that
reports SSE/FXSR, XSAVE/AVX, SMEP, SMAP, SYSCALL, and NX. TCG was not timed for
0.3.0; the NX fault tests, the W^X guard checks, and the CPU-state hardening
check require a CPU model that reports those features (the CPU-state check
expects `fpu=xsave sse=on smep=on smap=on avx=on` and the demo's `avx=ok`
markers; on a CPU without XSAVE/AVX the kernel falls back to FXSAVE and the demo
logs `avx=skip`).

Boot-suite artifacts are written to `build/test-artifacts/`: `run/serial.log`,
`run/qemu.log`, `test-results.json`, and `screenshots/{boot-splash,kernel-console,
kernel-shell,kernel-processes,kernel-panic}.png`. APIC artifacts are written
to `build/apic-artifacts/`: `serial.log`, `qemu.log`, and `test-results.json`.
Per-CPU artifacts are written to `build/percpu-artifacts/`, AP startup
artifacts to `build/smp-artifacts/`, AP interrupt artifacts to
`build/apirq-artifacts/`, IPI artifacts to `build/ipi-artifacts/`, and SMP
scheduler artifacts to `build/smp-sched-artifacts/`, stress artifacts to
`build/stress-artifacts/`, kernel-task AP artifacts to
`build/ktask-artifacts/`, call-IPI artifacts to `build/callipi-artifacts/`, and
desktop preview artifacts to `build/desktop-artifacts/`: `serial.log`,
`qemu.log`, `test-results.json`, and (for desktop) `desktop-preview.png` plus
`desktop-mouse-initial.png`, `desktop-mouse-move.png`, `desktop-mouse-focus.png`,
`desktop-mouse-drag.png`, `desktop-mouse-dock.png`, and the eight
`desktop-controls-*.png` frames (`desktop-controls-initial.png`,
`desktop-controls-minimize.png`, `desktop-controls-reopen.png`,
`desktop-controls-maximize.png`, `desktop-controls-restore.png`,
`desktop-controls-close.png`, `desktop-controls-reopen-closed.png`, and
`desktop-controls-resize.png`).
Hardening artifacts are written to
`build/hardening-artifacts/`: per-session subdirectories with `serial.log`,
`qemu.log`, and `test-results.json`. Copies of the reviewed 0.3.0 evidence are
in `documentation/test-evidence/` (`boot-test-results.json`,
`apic-test-results.json`, `percpu-test-results.json`,
`smp-test-results.json`, `apirq-test-results.json`, `ipi-test-results.json`,
`smp-sched-test-results.json`, `stress-test-results.json`,
`ktask-test-results.json`, `callipi-test-results.json`,
`desktop-test-results.json`, `hardening-test-results.json`, plus local `*.log`
serial files ignored by Git)
and `documentation/screenshots/`.

## Reproducibility

- The Makefile exports a fixed default `SOURCE_DATE_EPOCH=1767225600`
  (2026-01-01T00:00:00Z) and `TZ=UTC`. Override `SOURCE_DATE_EPOCH` in the
  environment to select another fixed epoch.
- The bootloader link uses `-Wl,--no-insert-timestamp` (PE TimeDateStamp 0).
  Kernel and bootloader sources contain no `__DATE__`/`__TIME__` macros.
- The user demo and child ELF links use `--build-id=none`; the demo flat
  binary and child ELF are embedded with `objcopy -I binary`. The blob object
  symbol names are fixed.
- `mkfs.fat --invariant` fixes the FAT volume ID and time fields; `mcopy`/`mmd`
  use `SOURCE_DATE_EPOCH`; `xorriso` receives `--modification-date` and
  `--set_all_file_dates` derived from the same epoch.
- Two clean `make clean && make image yef` builds on 2026-12-28 after the
  pointer-depth desktop changes produced identical SHA-256 digests for `BOOTX64.EFI`,
  `kernel.elf`, `efiboot.img`, the ISO, `ap_trampoline.bin`, `user/demo.bin`,
  `user/child.elf`, and `yef`. The tested ISO was built cleanly and matches
  those digests; exact values are in `PROJECT_STATUS.md`.
- YEF containers are deterministic: the default build timestamp is `0`, and
  `SOURCE_DATE_EPOCH` sets a fixed timestamp. `tests/yef_test.py` verifies that
  two identical invocations produce byte-identical `.yee` files.

## Debugging

- Serial log: `build/test-artifacts/serial.log` after a test run, or COM1 output
  from `make run`. Useful 0.3.0 markers:
  - `[KERNEL] TSS/IST, syscall MSRs and scheduler ready (syscall=yes nx=yes)`
  - `[KERNEL] Stack canary: active (global guard, stack-protector-strong)`
  - `[KERNEL] Kernel W^X active: text=RX rodata=R-NX data=RW-NX; shell + IST stack guards unmapped`
  - `[KERNEL] Hardening self-test (W^X + stack guards): PASS` / `YEEYEEOS_HARDENING_SELFTEST result=PASS`
  - `YEEYEEOS_HARDENING stack_guards shell=unmapped ist=unmapped idle_kworker_user=unmapped ap_ist1=unmapped`
  - `[KERNEL] Per-CPU state self-test: PASS` / `YEEYEEOS_PERCPU_SELFTEST result=PASS`
  - `[KERNEL] Spinlock self-test (trylock, irqsave, timer-IRQ contention): PASS` / `YEEYEEOS_SPINLOCK_SELFTEST result=PASS`
  - `YEEYEEOS_SPINLOCK_CONTENTION busy=... acquired=... checks=...`
  - `YEEYEEOS_PERCPU present=... online=... max=16 gs_base=0x... current=0`
  - `YEEYEEOS_PERCPU_CPU id=... apic=... online=... stack_top=0x... irqs=... switches=... timer_ticks=... tss=0x28 ist1=0x... ist1_guard=unmapped ipis=... tlb_seq=... resched_ipis=... resched_wakes=... timer_per_tick=... timer_calib_ticks=... timer_calib_counts=... timer_calib_ok=... kernel_dispatches=... last_kernel_slot=... call_ipis=... call_seq=...`
  - `YEEYEEOS_SCHED cpu=... switches=... user_dispatches=... last_pid=... resched_ipis=... resched_wakes=... kernel_dispatches=... last_kernel_slot=...` and `SCHEDULER (multi-CPU, priority + aging)` (`sched` command; APs show non-zero `user_dispatches` after the `user` demo, and `kernel_dispatches` after `ktasks`)
  - `YEEYEEOS_AP_KTASK result=PASS cpus=4 ap_dispatches=3 ap_cpus=1 owner_cpu=1 loops_before=6 loops_after=9` and per-AP `YEEYEEOS_AP_KTASK_CPU cpu=... kdisp_delta=... user_delta=...` (`ktasks` QA command; opt-in AP kernel dispatch for kworker)
  - `YEEYEEOS_SMP_CALLIPI result=PASS cpus=4 aps=3 broadcasts=16 singles=3 callbacks=51 seq_delta=19 bad=0 rejected=4` and `SMP CALLIPI: PASS` (`callipi` QA command; synchronous vector 50 call-function IPIs)
  - `YEEYEEOS_PERCPU_CPU ... call_ipis=... call_seq=...` (per-CPU vector 50 arrival count and last delivered global call sequence)
  - `[OK] PS/2 mouse IRQ12 online (IOAPIC GSI12 -> vector 34)`, `YEEYEEOS_MOUSE detected=1 protocol=imex|imps|standard`, and `YEEYEEOS_INTERRUPTS`/`YEEYEEOS_APIC ... mouse_gsi=12 mouse_vector=34`
  - `YEEYEEOS_DESKTOP_ENTER ... mouse=ready|off accel=burst|linear|off`, `YEEYEEOS_DESKTOP_FRAME ...`, `YEEYEEOS_DESKTOP_FOCUS ...`, `YEEYEEOS_DESKTOP_RAISE ...`, `YEEYEEOS_DESKTOP_MOVE ...`, `YEEYEEOS_DESKTOP_MOUSE ... raw_dx=... raw_dy=... gain=... wheel=...`, `YEEYEEOS_DESKTOP_CLICK ...`, `YEEYEEOS_DESKTOP_DRAG ...`, `YEEYEEOS_DESKTOP_WHEEL ...`, `YEEYEEOS_DESKTOP_SIDE ... hist_back=... hist_forward=...`, `YEEYEEOS_DESKTOP_ACCEL prev=... current=... frame=... damage_rects=... flushed_pixels=... accel_cycles=...`, `YEEYEEOS_DESKTOP_MINIMIZE ...`, `YEEYEEOS_DESKTOP_MAXIMIZE ...`, `YEEYEEOS_DESKTOP_RESTORE ...`, `YEEYEEOS_DESKTOP_CLOSE ...`, `YEEYEEOS_DESKTOP_OPEN ...`, `YEEYEEOS_DESKTOP_RESIZE ...`, and `YEEYEEOS_DESKTOP result=PASS ... mouse_events=... clicks=... drags=... minimizes=... maximizes=... restores=... closes=... opens=... resizes=... raster_pixels=... rastercheck=... wheels=... scrolls=... sides=... accel_events=... max_gain=... curve=... accel_cycles=...` (`desktop [accel=off|burst|linear]` command; kernel-mode software compositor and keyboard-and-mouse window-manager preview with preview window controls, Explorer and Settings list wheel scrolling, side-button focus history, selectable cursor acceleration curves (`C` cycles), and burst acceleration)
  - `YEEYEEOS_AP_TRAMPOLINE addr=0x8000 param=0x9000 vector=0x08 size=139`
  - `YEEYEEOS_AP_ONLINE cpu=... apic=... stack_top=0x... guard=unmapped online_by=ap tss=0x28 ist1=0x... ist1_guard=unmapped timer=32 hz=100 per_tick=...`
  - `YEEYEEOS_AP_CALIBRATION cpu=... per_tick=... counts=... ticks=... bsp_per_tick=...`
  - `YEEYEEOS_AP_TIMER cpu=... vector=32 hz=100 irqs=... timer_ticks=... switches=0 per_tick=...`
  - `YEEYEEOS_SMP_IPI_SELFTEST result=PASS cpus=... acked=... ipis=... seq=...` (on `-smp 1`: `cpus=1 acked=0 ipis=0`; `-smp 2`: `cpus=2 acked=1 ipis=1 seq=1`; `-smp 4`: `cpus=4 acked=3 ipis=3 seq=5`)
  - `YEEYEEOS_SPINLOCK_XCPU_CONTENTION busy=... acquired=... checks=... cpus=...` (on `-smp 1`: `cpus=1 skipped=1`; `-smp 2`: `busy=1 acquired=1 checks=2 cpus=2`; `-smp 4`: `busy=3 acquired=3 checks=6 cpus=4`)
  - `YEEYEEOS_SMP_SELFTEST result=PASS present=... online=... aps_started=... ap_timers=...` (on `-smp 1`: `present=1 online=1 aps_started=0 ap_timers=0`; `-smp 2`: `present=2 online=2 aps_started=1 ap_timers=1`; `-smp 4`: `present=4 online=4 aps_started=3 ap_timers=3`)
  - `YEEYEEOS_SMP_STRESS result=PASS cpus=4 rounds=32 lock_ops=3072 pmm_ops=3072 heap_ops=3072 guard_ops=128 fail=0` and `SMP STRESS: PASS` (`stress` shell command; bounded cross-CPU lock, PMM, heap, and TLB-guard stress)
  - `[KERNEL] AP startup self-test: PASS` and `[OK] SMP: N online of M CPU(s); spinlocks ready`
  - `[KERNEL] ELF64 loader self-test: PASS` and `[KERNEL] Scheduler priority aging self-test: PASS`
  - `[KERNEL] IPC ready: pipes and message queues; kworker + idle tasks`
  - `YEEYEEOS_KTHREAD name=kworker ready`
  - `YEEYEEOS_CPU_STATE fpu=xsave sse=on smep=on smap=on avx=on`
  - `[PROC] spawned pid=...`, `YEEYEEOS_PROC_FORK`, `YEEYEEOS_PROC_EXEC`
  - `YEEYEEOS_USER pid=1 fork=ok`, `pipe=ok`, `msg=ok`, `waitpid=ok status=7`
  - `YEEYEEOS_USER pid=7 exec=ok`, `pid=6 brk=ok brkguard=rejected prio=ok sleep=ok`
  - `YEEYEEOS_USER pid=5 read-wait`, `YEEYEEOS_TASK_BLOCK pid=5 wait=console`,
    `YEEYEEOS_TASK_WAKE pid=5 wait=console`, `YEEYEEOS_USER pid=5 read=ok line=hi`
  - `YEEYEEOS_USER pid=... sse=ok` and `YEEYEEOS_USER pid=... avx=ok`
  - `YEEYEEOS_PROC_FAULT ...`, `YEEYEEOS_PROC_EXIT ...`, `YEEYEEOS_PROC_DONE ...`
  - `[SYSCALL] pid=... unknown syscall ...`
  - `YEEYEEOS_HW_BEGIN`, `YEEYEEOS_HW ...`, `YEEYEEOS_PCI bus=... slot=... func=...
    vendor=... device=... class=...`, `YEEYEEOS_HW_END devices=N`
- QEMU monitor: the test run uses `build/test-artifacts/run/monitor.sock`
  (launch manually with `-monitor unix:...` if needed).
- Add `-s -S` to a manual QEMU invocation to wait for a GDB stub; kernel symbols
  are in `build/kernel.elf` and the user demo has symbols in
  `build/user/demo.elf`. GDB is not required for the automated tests.
- Bootloader diagnostics use COM1 at 115200 8N1 and are emitted before, during,
  and after `ExitBootServices`.

## Common problems

- **`Missing PE compiler`**: install `gcc-mingw-w64-x86-64`. On Ubuntu 24.04 the
  compiler binary is `x86_64-w64-mingw32-gcc-posix`; the Makefile detects it
  automatically or accepts `MINGW_CC=...`.
- **QEMU fails to find OVMF**: install `ovmf` or set `OVMF_DIR` to a directory
  containing `OVMF_CODE_4M.fd` and `OVMF_VARS_4M.fd`.
- **OVMF drops to the UEFI Shell**: the bootable ISO must contain a FAT boot
  image. The Makefile builds it; raw PE El Torito entries are not mountable by
  OVMF's simple file system driver.
- **`efi-e1000e.rom` missing on minimal toolchains**: the run script and test
  use `-nic none`; no NIC is needed.
- **NX stack test fails or the CPU lacks SYSCALL/NX**: use a CPU model that
  supports long mode with NX and SYSCALL/SYSRET (`-cpu host` with KVM on the
  tested Intel host, or another model that reports both). The boot log prints
  `syscall=yes nx=yes` when the features are available.
- **Slow QEMU shutdown after a test**: the shell's `panic` test halts the guest
  with interrupts disabled. The harness sends SIGTERM and then SIGKILL if needed;
  a shutdown delay on a busy host does not mean a test failure. Check the
  `PASS`/`FAIL` lines and `test-results.json`.
- **`user` run twice in one boot**: the demo counters are cumulative and PIDs
  keep increasing. Use a fresh boot for the exact automated-test markers.
