# Security Model and Known Gaps (0.1.0)

> **Warning:** YeeYeeOS 0.1.0 is an early developer preview. It has no user-mode
> isolation. The shell runs in ring 0. Run it only in QEMU/OVMF or another
> controlled test environment. Do not use it with important data or on a
> production machine.

## 1. What exists now

- **Original boot path:** the kernel validates the ELF64 header, machine,
  program-header bounds, and load addresses before copying segments. `BootInfo`
  is checked for magic, version, and size before use.
- **Privilege boundary from firmware:** the kernel constructs its own page
  tables and loads CR3 before handing physical pages to the allocator.
- **Kernel memory protections in allocator logic:** the physical allocator pins
  the first 1 MiB, the kernel span, and the framebuffer. `pmm_free_pages`
  refuses to free those static ranges.
- **Exception containment:** CPU exceptions route to a panic handler that
  disables interrupts, logs the register state to COM1, paints a panic screen,
  and halts.
- **YEF format validation:** the host tool strictly validates container
  structure, section permissions, overlaps, bounds, entry point, digest, and
  trust flags. A future loader must repeat these checks; host validation is not
  a substitute.
- **Integrity:** YEF uses SHA-256 from FIPS 180-4. This detects accidental or
  simple modification; it is not authentication.
- **No invented cryptography:** the project uses SHA-256 only. Signature
  verification for YEF is not implemented and is reported as unavailable.

## 2. Security gaps that must be closed before real use

### Process and privilege isolation

- No ring-3 execution, processes, threads, or system calls.
- No TSS/IST; no separate double-fault stack.
- IDT has only ring-0 gates; user selectors in the GDT are unused placeholders.
- No kernel/user pointer validation, copy-from-user, or capability checks.
- No sandboxing, application permissions, or user accounts.

### Memory protection

- Identity map covers 0–4 GiB with 2 MiB pages marked present, writable, and
  executable. W^X, NX, and read-only kernel data/rodata are not enforced.
- No KASLR, stack canaries (`-fno-stack-protector`), guard pages, or heap
  hardening. The heap has no locking or double-free detection beyond block
  bounds and a magic value.
- Heap memory is never returned to the physical allocator.
- Framebuffer MMIO is accessed through write-back identity mappings. This works
  in the QEMU test target but needs proper cache attributes (PAT/MTRR or page
  attributes) before physical hardware use.
- Physical memory above 4 GiB is not allocated or mapped.

### Firmware and boot

- UEFI Secure Boot is not integrated. The tested OVMF setup does not establish a
  verified boot chain. `BOOTX64.EFI` and the ISO are unsigned.
- Recovery environment and update rollback protection do not exist.
- Boot configuration and the kernel file are read from the same FAT volume
  without a signature. Anyone who can modify the boot image can replace the
  kernel.
- Boot services' runtime services are not used; NVRAM/TPM measurements are not
  used.

### YEF and application trust

- No kernel-side YEF loader exists yet.
- The signed YEF flag is refused by `yef verify` until a vetted Ed25519
  implementation and key store exist.
- Unsigned developer images are not trust signals; there is no developer-mode
  gate in an OS loader yet because no OS loader exists.

### Devices and networking

- No network stack or network device driver exists, so there is no remote
  attack surface through TCP/IP in 0.1.0. This also means no firewall, TLS,
  authenticated updates, or network permissions exist.
- No storage driver, USB stack, PCI enumeration, or DMA isolation exists.
- PS/2 input and PIT are programmed directly from ring 0.

### Denial of service

- The kernel has a single 64 KiB boot stack and a fixed 128 KiB heap; exhaustion
  is not handled gracefully.
- The kernel log ring is fixed at 96 lines; long output overwrites old lines.
- A fault while handling a fault can triple-fault and reset the machine.

## 3. YeeYee Defender, Bridge, and update system

YeeYee Defender, YeeYee Bridge, the Store, and the update system are **not
implemented** in 0.1.0. No malware detection, ransomware protection, quarantine,
reputation, Windows compatibility, Linux ABI compatibility, or secure update
claim is made. Any future claims must be backed by controlled tests and must not
promise complete malware detection or universal compatibility.

## 4. Reporting and handling

- Use the repository issue tracker for security-relevant bugs and label them
  clearly. Do not include active malware or third-party secrets in reports.
- Since the project has no deployed users or production data, there is no
  incident-response process yet. A real disclosure policy and security contact
  must be added before any production release.
- Security fixes must preserve working functionality and add or update evidence
  in `PROJECT_STATUS.md`.

## 5. Hardening backlog (priority order)

1. Ring-3 user mode with per-process address spaces, TSS/IST, and validated
   syscall entry.
2. Kernel page permissions: NX for data/heap/stack, read-only rodata, W^X, guard
   pages, kernel stack canaries (requires a freestanding stack guard handler).
3. Cache attributes for framebuffer/MMIO and correct mapping of >4 GiB RAM.
4. Signed kernel/boot chain (Secure Boot and/or measured boot) with vetted
   cryptography.
5. YEF loader validation repeated in kernel plus signature verification using an
   audited Ed25519 implementation and a trusted key store.
6. Capability enforcement for every kernel service, plus audit logging.
7. Storage, USB, PCIe, and networking drivers designed with DMA isolation and
   input validation before network features are enabled.
8. Fuzzing for the kernel ELF loader, BootInfo parser, YEF parser, and future
   filesystem code.
