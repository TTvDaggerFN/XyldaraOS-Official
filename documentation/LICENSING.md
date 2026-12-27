# Licensing and Ownership

YeeYeeOS is intended to be a proprietary operating system product.

## Original YeeYeeOS code

All original YeeYeeOS source files carry the SPDX identifier:

```text
SPDX-License-Identifier: LicenseRef-YeeYeeOS-Proprietary
```

The full proprietary notice is in [LICENSE](../LICENSE): copyright (c) 2026
TTvDaggerFN, all rights reserved. No rights are granted except by separate
written permission from the copyright owner.

This repository is publicly visible for project development and review. Public
visibility does not make the original code open source.

## Third-party components

- `shared/font8x8_basic.h` is public domain (Daniel Hepper, based on Marcel
  Sondaar / IBM public-domain VGA fonts). Its original notice is preserved in
  the header and its use is recorded in [THIRD_PARTY.md](../THIRD_PARTY.md).
- UEFI firmware (OVMF), QEMU, compilers, mtools, dosfstools, xorriso, and Python
  are host build/test tools or test firmware. They are not part of the
  YeeYeeOS bootloader or kernel and remain under their own licenses.

## Ownership and provenance records

- **Original code ownership:** original bootloader, kernel, YEF specification,
  YEF host tool, shared helpers, build scripts, tests, and documentation are
  authored for the YeeYeeOS project. Third-party code is kept separate and
  attributed.
- **Third-party dependency inventory:** [THIRD_PARTY.md](../THIRD_PARTY.md).
- **Software bill of materials (SBOM), 0.3.0:** the source inventory consists
  of the files in this repository plus the public-domain font above. That
  includes the 0.3.0 ring-3 demo and static ELF64 child (`user/`, `user/sdk/`),
  scheduler, ELF64 loader, IPC, syscall layer, and `shared/yee_syscall.h`, which
  are original YeeYeeOS code. Build outputs contain YeeYeeOS original code and
  the font. Host tool versions used for the tested build are listed in
  `documentation/BUILD.md`. `YeeYeeAI/` remains a separate product with its own
  license and SBOM notes.
- **Release provenance:** local artifacts are built from the verified source
  tree with the documented toolchain and a fixed `SOURCE_DATE_EPOCH`. Two clean
  0.3.0 builds produced identical SHA-256 digests for the bootloader, kernel,
  user demo binary, child ELF, FAT boot image, ISO, and YEF tool; the tested
  ISO matches. Hashes and test evidence are in `PROJECT_STATUS.md`. No artifact
  is claimed to be signed; release signing infrastructure (and YEF image
  signing) is not implemented.

## Rules for adding code

1. Do not copy code from Linux, Windows, macOS, or another OS into YeeYeeOS
   without an explicit, documented decision and a compatible license review.
2. Record every new third-party dependency in `THIRD_PARTY.md` with license and
   attribution.
3. Keep reused open-source components in clearly separated locations with
   their license files.
4. Do not claim ownership of reused open-source components.
5. Do not add cryptographic algorithms written from scratch; use reviewed,
   established implementations and record their licenses.
