# Licensing and third-party components

## Proprietary YeeYeeOS code

Original YeeYeeOS Linux source, scripts, documentation, and branding in this
repository are proprietary under `LicenseRef-YeeYeeOS-Proprietary` (see
`LICENSE`). No open-source license is granted for YeeYee code.

## Arch Linux foundation

The live image is built from official Arch Linux packages. Each package keeps
its own license (for example GPL, LGPL, MIT, BSD, Apache). The repository does
not relicense those packages.

When a live ISO or binary distribution is published, GPL and other
source-required components must be accompanied by the corresponding source
offer (for example a link to the exact package sources and Arch package
snapshots). Arch package metadata and `/usr/share/licenses/` inside the live
root carry the per-package license files.

## Separation rules

- Keep proprietary YeeYee components in their own directories/packages.
- Do not copy third-party code into proprietary files without recording the
  license and attribution.
- Do not claim ownership of Arch Linux, Linux, systemd, Qt, Wayland,
  NetworkManager, PipeWire, or other third-party projects.
- The old custom-kernel sources remain on `main` and related refs under the
  same proprietary license; third-party components there keep their own terms.

## Trademarks

"YeeYeeOS", "YeeYeeDevelopment", "YeeYee Desktop", "YYR", and related names
are project names of YeeYeeDevelopment. "Arch Linux", "Linux", "Qt", and other
names belong to their respective owners.
