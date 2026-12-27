# YeeYeeOS Build Guide

## Tested host toolchain

The 0.1.0 build was verified on Ubuntu 24.04.5 LTS (x86-64) with:

| Component | Version / package |
| --- | --- |
| C compiler for kernel and host tools | GCC 13.3.0 (`gcc`) |
| Binutils / GAS / ELF linker | GNU binutils 2.42 (`ld`, `as`) |
| PE compiler for the UEFI loader | mingw-w64 GCC 13.2 (`gcc-mingw-w64-x86-64`, binary `x86_64-w64-mingw32-gcc-posix`) |
| Make | GNU Make |
| FAT boot image | `dosfstools` 4.2 (`mkfs.fat`), `mtools` 4.0.43 (`mmd`, `mcopy`, `mdir`) |
| ISO creation | `xorriso` 1.5.6 |
| Emulator | QEMU 8.2.2 (`qemu-system-x86_64`) |
| Firmware | OVMF 2024.02 (`OVMF_CODE_4M.fd`, `OVMF_VARS_4M.fd`) |
| Test harness | Python 3 (standard library only) |

Assembly is currently written for the GNU assembler (`.S` files with GAS
syntax). NASM is not required by the 0.1.0 build.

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
build/kernel.elf                               ELF64 kernel at 0x100000
build/efiboot.img                              4 MiB FAT12 El Torito boot image
build/YeeYeeOS-0.1.0-devpreview-x86_64.iso     UEFI bootable ISO
build/yef                                      YEF host packager/validator
```

Commands:

```bash
make bootloader     # build/BOOTX64.EFI
make kernel         # build/kernel.elf
make yef            # build/yef
make image          # build the boot image and ISO
make test           # QEMU + OVMF automated boot/shell/panic test
make test-yef       # host YEF tests
make test-all       # both test suites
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

Kernel (`kernel/`):

```text
gcc -std=c17 -ffreestanding -fno-stack-protector -fno-pic -fno-pie -fno-builtin
  -mno-red-zone -mno-mmx -mno-sse -mno-sse2 -mcmodel=small -O2 -Wall -Wextra -Werror
  -Ikernel/include -c <source> -o <object>
ld -T kernel/linker.ld -nostdlib -z max-page-size=0x1000 -o build/kernel.elf <objects>
```

The kernel uses the host x86-64 GCC in freestanding mode. Because the build
host and target are both x86-64 and no hosted runtime is linked, this is a
freestanding target build; a separate `x86_64-elf` GCC toolchain is not
required for 0.1.0. The UEFI loader requires a PE-capable compiler, hence the
mingw-w64 cross compiler.

### Boot image layout

1. `truncate -s 4M build/efiboot.img`
2. `mkfs.fat --invariant -F 12 -n YEEYEEEFI build/efiboot.img`
3. Copy `EFI/BOOT/BOOTX64.EFI`, `EFI/YEEYEE/kernel.elf`, and
   `EFI/YEEYEE/boot.cfg` into the FAT image with `mmd`/`mcopy`.
4. Put `efiboot.img` in the ISO root and create an El Torito UEFI boot record
   with `xorriso -as mkisofs ... -eltorito-platform efi -eltorito-boot
   efiboot.img -no-emul-boot`.

The FAT image is required: OVMF's SimpleFileSystem driver mounts the El Torito
image as a FAT volume and reads the kernel through UEFI file protocols.

## Running under QEMU

```bash
make run
# or, explicitly:
./scripts/run-qemu.sh build/YeeYeeOS-0.1.0-devpreview-x86_64.iso
```

The script selects KVM when `/dev/kvm` is readable and writable, otherwise QEMU
TCG. It copies the OVMF variables template to `build/OVMF_VARS_run.fd` so
firmware settings stay per-run. QEMU uses `-machine q35 -m 256M -smp 1 -nic none
-vga std`; no network device is attached. Serial output goes to the terminal.

To run headless with the test harness:

```bash
make test
```

The test launches `qemu-system-x86_64` with a Unix monitor socket and a serial
log file, waits for boot markers, takes `screendump` images, sends PS/2 keys
through the monitor (`sendkey`), and checks both serial output and PNG capture.
Artifacts are written to `build/test-artifacts/` (serial log, QEMU log,
screenshots, and `test-results.json`).

## Reproducibility

- The Makefile exports a fixed default `SOURCE_DATE_EPOCH=1767225600`
  (2026-01-01T00:00:00Z) and `TZ=UTC`. Override `SOURCE_DATE_EPOCH` in the
  environment to select another fixed epoch.
- The bootloader link uses `-Wl,--no-insert-timestamp` (PE TimeDateStamp 0).
  Kernel and bootloader sources contain no `__DATE__`/`__TIME__` macros.
- `mkfs.fat --invariant` fixes the FAT volume ID and time fields; `mcopy`/`mmd`
  use `SOURCE_DATE_EPOCH`; `xorriso` receives `--modification-date` and
  `--set_all_file_dates` derived from the same epoch.
- Rebuilding the ISO with the same toolchain and epoch produces identical
  SHA-256 digests for `kernel.elf`, `BOOTX64.EFI`, `efiboot.img`, and the ISO.
  The exact digests of the tested build are recorded in `PROJECT_STATUS.md`.
- YEF containers are deterministic: the default build timestamp is `0`, and
  `SOURCE_DATE_EPOCH` sets a fixed timestamp. `tests/yef_test.py` verifies that
  two identical invocations produce byte-identical `.yee` files.

## Debugging

- Serial log: `build/test-artifacts/serial.log` after a test run, or COM1 output
  from `make run`.
- QEMU monitor: the test run uses `build/test-artifacts/run/monitor.sock`
  (launch manually with `-monitor unix:...` if needed).
- Add `-s -S` to a manual QEMU invocation to wait for a GDB stub; the kernel
  ELF symbols are in `build/kernel.elf`. GDB is not required for the automated
  tests in 0.1.0.
- Bootloader diagnostics use COM1 at 115200 8N1 and are emitted before, during,
  and after `ExitBootServices`.

## Common problems

- **`Missing PE compiler`**: install `gcc-mingw-w64-x86-64`. On Ubuntu 24.04 the
  compiler binary is `x86_64-w64-mingw32-gcc-posix`; the Makefile detects it
  automatically or accepts `MINGW_CC=...`.
- **QEMU fails to find OVMF**: install `ovmf` or set `OVMF_DIR` to a directory
  containing `OVMF_CODE_4M.fd` and `OVMF_VARS_4M.fd`.
- **OVMF drops to the UEFI Shell**: the bootable ISO must contain a FAT boot
  image. The current Makefile builds it; raw PE El Torito entries are not
  mountable by OVMF's simple file system driver.
- **`efi-e1000e.rom` missing on minimal toolchains**: the run script and test
  use `-nic none`; no NIC is needed in phase 1.
