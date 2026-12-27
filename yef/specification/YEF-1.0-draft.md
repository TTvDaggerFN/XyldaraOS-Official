# YEE Executable Format (YEF) 1.0-draft

Status: **draft introduced with YeeYeeOS 0.1.0 Developer Preview; host tool version 0.1.0 (unchanged in 0.2.0)**
Owner: YeeYeeOS project (proprietary specification)
Host implementation: `yef/tools/yef.c` (`yef 0.1.0`)

YEF is the native container format for YeeYeeOS applications. Files use the
`.yee` extension. YEF is an original format and is not a renamed PE, ELF,
Mach-O, or other existing executable container.

> Status in YeeYeeOS 0.2.0: the format and host packager/validator exist. The
> kernel-side YEF loader, dependency resolution, capability enforcement, and
> signature verification do **not** exist yet. YeeYeeOS 0.2.0 adds ring-3 user
> mode and runs an embedded native test program, but it does not load or run
> YEF files. Do not treat unsigned YEF files as trusted applications.

## 1. Conventions

- All integer fields are unsigned little-endian unless stated otherwise.
- Offsets and sizes are bytes. RVAs (relative virtual addresses) are offsets
  from `image_base`.
- Strings are NUL-terminated UTF-8/ASCII byte sequences.
- Reserved fields must be zero in images accepted by a 1.0-draft loader.
- Unknown header flags, unknown section types, and unknown section permission
  bits must cause rejection by a 1.0-draft loader.

## 2. File layout

```text
+------------------------+ 0x0000
| Header (160 bytes)     |
+------------------------+ 0x00A0  (160)
| Section table (48*N)   |
+------------------------+
| Padding to 8 bytes     |
| String table           |
+------------------------+
| Padding to 8 bytes     |
| Manifest (UTF-8 text)  |
+------------------------+
| Padding to 16 bytes    |
| Section payloads ...   |  (each aligned, non-overlapping)
+------------------------+
| Optional signature rec |
+------------------------+
```

- Header: fixed 160 bytes at file offset 0.
- Section table: exactly `section_count` entries, 48 bytes each, starting at
  `section_table_offset` (must be 160 in 1.0-draft).
- String table: NUL-terminated section names; the last byte must be NUL.
- Manifest: non-empty UTF-8 text, no NUL bytes. Required lines:
  `format=yef-manifest/1`, `name=<value>`, `version=<value>`.
- Section payloads: file ranges must lie after the header table and must not
  overlap each other, the string table, manifest, or signature record.
- Virtual ranges of sections must not overlap, must stay inside
  `[0, image_size)`, and each section's RVA must be aligned to its declared
  alignment (power of two, 16 bytes to 2 MiB).

## 3. Header (160 bytes)

| Offset | Size | Type | Field | Notes |
| --- | --- | --- | --- | --- |
| 0x00 | 8 | bytes | `magic` | `59 45 45 59 45 46 0D 0A` = `"YEEYEF\r\n"` |
| 0x08 | 4 | u32 | `header_size` | Must be 160 |
| 0x0C | 2 | u16 | `format_major` | 1 |
| 0x0E | 2 | u16 | `format_minor` | 0 (1.0-draft) |
| 0x10 | 2 | u16 | `abi_version` | 1 |
| 0x12 | 2 | u16 | `image_type` | 1 = executable, 2 = shared library |
| 0x14 | 2 | u16 | `arch` | `0x8664` = x86-64 |
| 0x16 | 2 | u16 | `flags` | bit 0 signed, bit 1 developer-unsigned, bit 2 relocatable |
| 0x18 | 8 | u64 | `entry_rva` | Must lie inside a code section for executables |
| 0x20 | 8 | u64 | `image_base` | Non-zero, 4 KiB aligned (default `0x400000`) |
| 0x28 | 8 | u64 | `image_size` | Non-zero 4 KiB multiple, covers all sections |
| 0x30 | 4 | u32 | `section_count` | 1..64 |
| 0x34 | 4 | u32 | `section_table_offset` | Must be 160 |
| 0x38 | 8 | u64 | `string_table_offset` | File offset |
| 0x40 | 8 | u64 | `string_table_size` | Includes final NUL |
| 0x48 | 8 | u64 | `manifest_offset` | File offset |
| 0x50 | 8 | u64 | `manifest_size` | Bytes, > 0 |
| 0x58 | 8 | u64 | `signature_offset` | 0 when unsigned |
| 0x60 | 8 | u64 | `signature_size` | 0 when unsigned |
| 0x68 | 8 | u64 | `file_size` | Must equal the actual file length |
| 0x70 | 4 | u32 | `capabilities` | Capability bitmask (reserved for the kernel loader) |
| 0x74 | 4 | u32 | `reserved0` | Must be 0 |
| 0x78 | 32 | bytes | `content_digest` | SHA-256, see section 7 |
| 0x98 | 8 | u64 | `build_timestamp` | Unix seconds; 0 or `SOURCE_DATE_EPOCH` for reproducible builds |

Flag rules:

- Bit 0 (`YEF_FLAG_SIGNED`) requires a valid signature record and must not be
  combined with bit 1.
- Bit 1 (`YEF_FLAG_DEV_UNSIGNED`) marks a developer image that is only allowed
  when the OS is in an explicit restricted developer mode. It is not a trust
  signal and must never be accepted as a release-signed application.
- Bit 2 (`YEF_FLAG_RELOCATABLE`) is reserved; current images carry no relocation
  table and must be loaded at `image_base`.
- A loader must reject an image that has neither bit 0 nor bit 1 set unless a
  future policy explicitly defines trust for such an image.

## 4. Section table entry (48 bytes)

| Offset | Size | Type | Field | Notes |
| --- | --- | --- | --- | --- |
| 0x00 | 4 | u32 | `name_offset` | Byte offset into string table; NUL-terminated name |
| 0x04 | 4 | u32 | `section_type` | 1 code, 2 rodata, 3 data, 4 resource, 5 bss |
| 0x08 | 8 | u64 | `virtual_address` | RVA from `image_base`, aligned to `alignment` |
| 0x10 | 8 | u64 | `virtual_size` | > 0; RVA range must fit `image_size` |
| 0x18 | 8 | u64 | `file_offset` | File offset of payload |
| 0x20 | 8 | u64 | `file_size` | 0 for BSS; otherwise 1..`virtual_size` |
| 0x28 | 4 | u32 | `flags` | bit 0 R, bit 1 W, bit 2 X |
| 0x2C | 4 | u32 | `alignment` | Power of two from 16 to 2,097,152 |

Rules:

- Every image must contain at least one code section (this also applies to `image_type = 2` in 1.0-draft).
- A code section must have `X` set and `W` clear. Non-code sections must not
  have `X` set.
- BSS sections have `file_size = 0`; the loader zero-fills `virtual_size` bytes.
- Names are informational but must be non-empty in 1.0-draft.
- `yef create` emits `.text` (type 1, flags `R-X`, RVA `0x1000`) and optional
  `.rsrc` (type 4, flags `R--`, next 4 KiB-aligned RVA).

## 5. Manifest

The manifest is a small line-oriented UTF-8 text document. It is intentionally
simple in 1.0-draft so the bootloader-independent host tool and the future
kernel parser can validate it without a general-purpose JSON library.

Required lines (exact key prefixes at the start of a line):

```text
format=yef-manifest/1
name=<application-name>
version=<semantic-version>
```

`yef create` also writes:

```text
publisher=YeeYeeOS SDK developer build
architecture=x86-64
trust=unsigned-developer
capabilities=0x00000000
entry_rva=0x1000
dependencies=
```

A future revision will define structured dependency and permission records.
No claim is made that the 0.1.0 host tool installs dependencies.

## 6. Signature record (specified, not verified in 0.1.0)

When `flags` bit 0 is set, `signature_offset` points to a record of at least 88
bytes:

| Offset | Size | Type | Field |
| --- | --- | --- | --- |
| 0x00 | 8 | bytes | Magic `"YEEYSIG1"` |
| 0x08 | 2 | u16 | Algorithm id: 1 = Ed25519 |
| 0x0A | 2 | u16 | Signature flags (reserved, 0) |
| 0x0C | 4 | u32 | Key identifier (publisher key id) |
| 0x10 | 64 | bytes | Ed25519 signature |
| 0x50 | 8 | u64 | Covered region offset |
| 0x58 | 8 | u64 | Covered region size |

Future signed-image rule: the signature covers the file bytes excluding the
signature record and the `content_digest` field, using a vetted Ed25519
implementation and a trusted publisher key store. **No cryptographic algorithm
in YEF is invented by this project.**

Current implementation status:

- `yef create` produces unsigned developer images only.
- `yef verify` validates the record shape when the signed flag is set, then
  returns exit code 3 and prints
  `SIGNED_UNAVAILABLE (signature verification is not implemented; image not accepted)`.
- `yef extract` refuses images carrying the signed flag.
- No signing keys, key store, or release signatures exist in 0.1.0.

## 7. Content digest and integrity

`content_digest` is SHA-256 (FIPS 180-4) over:

1. header bytes `[0x00, 0x78)` (everything before the digest field), then
2. bytes `[0x98, file_size)` (build timestamp and the rest of the file).

The 32 digest bytes at `[0x78, 0x98)` are excluded to avoid a circular hash.
The digest protects the header fields, manifest, string table, section table,
section payloads, and (if present) the signature record against accidental or
simple malicious modification. It is **not** a signature and provides no
publisher authentication.

Validation order in a loader:

1. Check file size limits and magic.
2. Validate header version, ABI, image type, architecture, flags, reserved
   fields, `file_size`, and table bounds.
3. Validate string table, manifest required keys, and signature record bounds.
4. Validate each section's type, permissions, alignment, virtual range, file
   range, and overlap constraints.
5. Validate entry point is inside a code section (executables).
6. Recompute `content_digest` and compare in constant time.
7. Apply trust policy: developer mode + developer flag, or verified signature.
   Never map code before steps 1–7 pass.

## 8. Loading model (planned kernel contract)

The future YEF loader must:

- validate the image with the checks above before allocating executable pages;
- reserve a user address-space range for `image_base` through
  `image_base + image_size`, mapping code sections RX, read-only sections R,
  data sections RW, and zero-filling BSS;
- never map writable and executable pages from the same section;
- reject code sections with virtual ranges outside `image_size`, overlapping
  sections, and entry points outside code;
- copy validated manifests and capability requests into kernel-owned memory;
- enforce the capability bitmask in the kernel (capabilities are advisory claims
  until the kernel grants them);
- load at `image_base` in 1.0-draft (no relocation handler yet);
- keep unsigned developer images behind a kernel-enforced developer-mode switch.

None of this loader behavior is implemented in 0.1.0. It is the contract for
the phase-5 work.

## 9. Host tool reference

```text
yef create <out.yee> --code <file> [--resource <file>] [--manifest <file>]
           [--name <name>] [--version <ver>] [--capabilities <hex>]
           [--entry-rva <hex>] [--image-base <hex>]
yef inspect <file.yee>
yef verify <file.yee>
yef extract <file.yee> --code <out> [--manifest <out>] [--resource <out>]
yef version
```

Exit codes for `yef verify`: `0` integrity OK and unsigned developer image;
`2` invalid or untrusted image; `3` signed image refused because signature
verification is unavailable.

## 10. Test vector (host tool)

Generated with `SOURCE_DATE_EPOCH=1767225600`:

- Code payload (`.text`): `b8 2a 00 00 00 c3` (7 bytes; `mov eax, 42; ret`)
- Resource payload (`.rsrc`): ASCII `YeeYeeOS resource blob\n` then `00 01 02 03`
- Options: `--name HelloYee --version 0.1.0 --capabilities 0x3`
- File size: 512 bytes
- Sections: 2 (`.text` RVA `0x1000`, `.rsrc` RVA `0x2000`)
- `content_sha256`:
  `43ac112c83459e7c064b746287756fed64becf00aa2bd773773d368241a8bc46`
- `yef verify`: exit 0, `integrity: OK (SHA-256 matches)`

The automated test `tests/yef_test.py` regenerates this image, checks the
digest independently with Python's `hashlib`, and runs tamper, truncation,
bad-offset, wrong-architecture, signed-flag, bad-entry, and manifest tests.
