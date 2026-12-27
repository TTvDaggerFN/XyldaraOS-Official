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
- **Software bill of materials (SBOM), 0.1.0:** the source inventory consists
  of the files in this repository plus the public-domain font above. Build
  outputs contain YeeYeeOS original code and the font. Host tool versions used
  for the tested build are listed in `documentation/BUILD.md`.
- **Release provenance:** release artifacts are built from tagged source with
  the documented toolchain. Build/test evidence for 0.1.0 is recorded in
  `PROJECT_STATUS.md`. Release signing infrastructure and reproducible image
  packaging are not yet implemented; no release artifact is claimed to be
  signed or bit-reproducible as an ISO.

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
