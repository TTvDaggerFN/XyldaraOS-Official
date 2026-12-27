#!/usr/bin/env bash
# SPDX-License-Identifier: LicenseRef-YeeYeeOS-Proprietary
# Launch YeeYeeOS in QEMU with OVMF (interactive display + serial console).
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
ISO="${1:-$ROOT/build/YeeYeeOS-0.2.0-devpreview-x86_64.iso}"

if [[ -f "${YEE_TOOLCHAIN_ENV:-$HOME/toolchain/env.sh}" ]]; then
    # Optional sandbox toolchain used by CI; normal systems do not need it.
    # shellcheck disable=SC1090
    source "${YEE_TOOLCHAIN_ENV:-$HOME/toolchain/env.sh}"
fi

if [[ ! -f "$ISO" ]]; then
    echo "ISO not found: $ISO" >&2
    echo "Run 'make image' first." >&2
    exit 1
fi
command -v qemu-system-x86_64 >/dev/null || { echo "qemu-system-x86_64 not found" >&2; exit 1; }

OVMF_DIR="${OVMF_DIR:-}"
if [[ -z "$OVMF_DIR" ]]; then
    for d in /usr/share/OVMF /usr/share/ovmf /usr/share/edk2/ovmf "$HOME/toolchain/root/usr/share/OVMF"; do
        if [[ -f "$d/OVMF_CODE_4M.fd" ]]; then OVMF_DIR="$d"; break; fi
    done
fi
OVMF_CODE="${OVMF_CODE:-$OVMF_DIR/OVMF_CODE_4M.fd}"
OVMF_VARS_TEMPLATE="${OVMF_VARS:-$OVMF_DIR/OVMF_VARS_4M.fd}"
[[ -f "$OVMF_CODE" ]] || { echo "OVMF code not found: $OVMF_CODE" >&2; exit 1; }
[[ -f "$OVMF_VARS_TEMPLATE" ]] || { echo "OVMF vars not found: $OVMF_VARS_TEMPLATE" >&2; exit 1; }

mkdir -p "$ROOT/build"
VARS="$ROOT/build/OVMF_VARS_run.fd"
cp "$OVMF_VARS_TEMPLATE" "$VARS"

QEMU_ARGS=(
    -machine q35 -m 256M -smp 1 -nic none
    -drive "if=pflash,format=raw,unit=0,readonly=on,file=$OVMF_CODE"
    -drive "if=pflash,format=raw,unit=1,file=$VARS"
    -cdrom "$ISO" -boot d -vga std
    -serial stdio -monitor none -no-reboot
)
if [[ -n "${QEMU_DATADIR:-}" ]]; then
    QEMU_ARGS+=(-L "$QEMU_DATADIR")
fi
if [[ -w /dev/kvm && "${YEE_TCG:-0}" != "1" ]]; then
    QEMU_ARGS+=(-accel kvm -cpu host)
else
    QEMU_ARGS+=(-accel tcg -cpu qemu64)
fi

echo "Booting YeeYeeOS from $ISO (Ctrl+Alt+G releases the mouse, Ctrl+C stops QEMU)."
exec qemu-system-x86_64 "${QEMU_ARGS[@]}"
