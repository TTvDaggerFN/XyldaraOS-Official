# Third-Party Inventory and Notices

YeeYeeOS original code is proprietary (see `LICENSE`). This file lists
third-party components and host tools used by the repository so that ownership
and license obligations stay explicit. It is an engineering inventory, not legal
advice.

## Components included in the repository or built image

| Component | Path | Author / origin | License | Use |
| --- | --- | --- | --- | --- |
| 8x8 bitmap font (`font8x8_basic.h`) | `shared/font8x8_basic.h` | Daniel Hepper, based on Marcel Sondaar / IBM public-domain VGA fonts | Public Domain | Text glyphs in bootloader splash, kernel console UI, and panic screen |

The font header retains its original attribution and public-domain notice. It
is the only third-party source or data embedded in the YeeYeeOS build outputs at
0.2.0. The ring-3 demo (`user/demo.c`, `user/linker.ld`), scheduler, syscall
layer, and shared syscall header are original YeeYeeOS code, not third-party
components. The font is not claimed as YeeYeeOS ownership.

## YeeYee AI 0.2.0 (separate product in `YeeYeeAI/`)

YeeYee AI has its own proprietary license at `YeeYeeAI/LICENSE`. It does not
bundle third-party Python or JavaScript packages and does not store an inference
engine or model in git. Its optional OpenAI-compatible cloud provider is a
stdlib HTTP client for an external service chosen by the operator; no cloud SDK
is bundled, no cloud key is stored, and no external provider was live-tested.
Its `scripts/setup-local-ai.sh` downloads two pinned third-party files into a
local cache after SHA-256 verification:

- **llama.cpp** prebuilt Ubuntu x64 runtime, build `b13729` — MIT License,
  Copyright (c) 2023-2026 The ggml authors; SHA-256
  `13beb4f4e63e957da0488131eaf19358097f2870ecb690e42eac845575c65d9e`.
- **Qwen2.5-0.5B-Instruct-GGUF** file `qwen2.5-0.5b-instruct-q4_k_m.gguf` —
  Apache License 2.0, Copyright 2024 Alibaba Cloud; SHA-256
  `74a4da8c9fdbcd15bd1f6d01d621410d31c6fc00986f5eb687824e7b93d7a9db`.

These components remain under their own licenses and are not YeeYeeDevelopment
ownership. The UI's circular gold/white Y emblem is original project artwork
(an interim mark, not the supplied design-request picture). The full YeeYee AI
inventory, upstream links, and handling notes are in
[YeeYeeAI/THIRD_PARTY.md](YeeYeeAI/THIRD_PARTY.md).

## Host build and test tools (not distributed inside YeeYeeOS)

These tools are used on the development host to build or test the image. They
are not linked into `BOOTX64.EFI`, `kernel.elf`, the FAT boot image, or the ISO.

| Tool / package | Version tested | License (upstream) | Role |
| --- | --- | --- | --- |
| GCC | 13.3.0 | GPL-3.0-or-later with GCC Runtime Library Exception | Kernel, ring-3 demo, and host tools |
| GNU binutils (ld, as, objcopy) | 2.42 | GPL-3.0-or-later | ELF assembly, linking, object inspection, user blob conversion |
| mingw-w64 GCC | 13.2.0 | GPL-3.0-or-later with runtime exception; mingw-w64 runtime ZPL-2.1 | Compiles UEFI PE32+ bootloader |
| GNU Make | host version | GPL-3.0-or-later | Build automation |
| dosfstools (`mkfs.fat`) | 4.2 | GPL-2.0-or-later | Creates FAT12 boot image |
| mtools (`mmd`, `mcopy`, `mdir`) | 4.0.43 | GPL-3.0-or-later | Populates FAT boot image |
| xorriso | 1.5.6 | GPL-3.0-or-later | Creates El Torito ISO |
| QEMU | 8.2.2 | GPL-2.0-only (upstream) | Test emulator |
| OVMF / EDK II firmware | 2024.02 (Ubuntu package) | BSD-2-Clause-Patent and other permissive licenses | UEFI test firmware; not part of YeeYeeOS distribution |
| Python | 3.x | PSF-2.0 | Test harness, no third-party Python packages |

No GRUB, Limine, GNU-EFI, EDK II source, Linux kernel, Windows NT, XNU, or
ReactOS code is included or linked in the YeeYeeOS bootloader or kernel.

## Protocol and specification references

The bootloader was written against public specifications:

- UEFI Specification 2.x (GUIDs, protocol layouts, memory types, GOP, Simple
  File System, Loaded Image, memory map, configuration table).
- Intel 64 and IA-32 Architectures Software Developer's Manuals and the AMD64
  Architecture Programmer's Manuals (x86-64 exception/interrupt frames, GDT/IDT,
  4-level paging, 2 MiB pages, TSS/IST, SYSCALL/SYSRET, NX, CR0.WP).
- ACPI Specification (RSDP signature and configuration table GUID lookup only;
  AML is not parsed yet).
- FIPS 180-4 for SHA-256 in the YEF host tool.

These specifications are reference material; their text is not copied into the
repository.

## Planned third-party policy

- New dependencies must be recorded here with version, origin, license, and
  whether they are linked into the OS or used only on the host.
- Reused open-source code or drivers must be kept in clearly separated
  directories with their own license texts and notices.
- Cryptography must come from established, reviewed implementations. The
  project must not invent cryptographic algorithms.
- Compatibility work (for example a Wine-based layer) requires a separate legal
  and technical review before any code is imported.
