# XYLDARA OS updates

This orphan branch is the signed whole-OS update repository for XYLDARA OS.

- `index.json`: release index (format 1)
- `index.json.sig`: Ed25519 signature over the exact bytes of `index.json`

Do not edit by hand. The `Publish Updates` GitHub Actions workflow rebuilds
and signs these files from the GitHub releases of the repository.

Latest release: 1.0.3 (xyldaraos-1.0.3-x86_64.iso, 1366382592 bytes, SHA-256 `e4adb3dc4700fc1f768cb4f235cf263e9ec53670db405ebabd5803b1bad62e3b`)
