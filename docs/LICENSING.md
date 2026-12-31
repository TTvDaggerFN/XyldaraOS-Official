# Licensing and third-party components

## Proprietary XYLDARA OS code

Original XYLDARA OS source, scripts, documentation, and branding in this
repository are proprietary under `LicenseRef-XyldaraOS-Proprietary` (see
`LICENSE`). No open-source license is granted for Xyldara code.

The license identifier `LicenseRef-XyldaraOS-Proprietary` supersedes the
earlier `LicenseRef-YeeYeeOS-Proprietary` identifier used before the
XYLDARA OS rebrand. All XYLDARA OS brand assets (logos, emblem, boot splash,
app icon, wallpaper) in `branding/` are original works of YeeYeeDevelopment
under the same proprietary terms.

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

- Keep proprietary Xyldara components in their own directories/packages.
- Do not copy third-party code into proprietary files without recording the
  license and attribution.
- Do not claim ownership of Arch Linux, Linux, systemd, Qt, Wayland,
  NetworkManager, PipeWire, or other third-party projects.
- The old custom-kernel sources remain in the original `TTvDaggerFN/YeeYeeOS`
  repository under the same proprietary terms (earlier license reference
  `LicenseRef-YeeYeeOS-Proprietary`); third-party components there keep their
  own terms.

## Trademarks

"XYLDARA OS", "Xyldara", "Beyond the Expected.", "YeeYeeDevelopment",
"Xyldara Desktop", "Xyldara Launcher", "Xyldara Control", "Xyldara Files",
"Xyldara Browser", "Xyldara AI", "Xyldara Runtime", "XYR", and "Xyldara Store"
and related names and logos are project names of YeeYeeDevelopment. "Arch Linux", "Linux", "Qt", and other
names belong to their respective owners.
