#!/usr/bin/env bash
# SPDX-License-Identifier: LicenseRef-YeeYeeOS-Proprietary
# Verify that required build and test tools are present.
set -u

if [[ -f "${YEE_TOOLCHAIN_ENV:-$HOME/toolchain/env.sh}" ]]; then
    # shellcheck disable=SC1090
    source "${YEE_TOOLCHAIN_ENV:-$HOME/toolchain/env.sh}"
fi

missing=0
check() {
    local name="$1"
    shift
    if command -v "$name" >/dev/null 2>&1; then
        printf '  [ OK ] %-28s %s\n' "$name" "$(command -v "$name")"
    elif "$@" >/dev/null 2>&1; then
        printf '  [ OK ] %-28s (alternate)\n' "$name"
    else
        printf '  [MISS] %s\n' "$name"
        missing=1
    fi
}

echo "YeeYeeOS toolchain check:"
check gcc gcc --version
check ld ld --version
check x86_64-w64-mingw32-gcc-posix x86_64-w64-mingw32-gcc --version
check mkfs.fat mkfs.fat --help
check mcopy mcopy --version
check mmd mmd --version
check xorriso xorriso --version
check qemu-system-x86_64 qemu-system-x86_64 --version
check python3 python3 --version
check make make --version

OVMF_DIR="${OVMF_DIR:-}"
if [[ -z "$OVMF_DIR" ]]; then
    for d in /usr/share/OVMF /usr/share/ovmf /usr/share/edk2/ovmf "$HOME/toolchain/root/usr/share/OVMF"; do
        if [[ -f "$d/OVMF_CODE_4M.fd" && -f "$d/OVMF_VARS_4M.fd" ]]; then OVMF_DIR="$d"; break; fi
    done
fi
if [[ -n "$OVMF_DIR" && -f "$OVMF_DIR/OVMF_CODE_4M.fd" ]]; then
    printf '  [ OK ] %-28s %s\n' "OVMF" "$OVMF_DIR"
else
    printf '  [MISS] OVMF_CODE_4M.fd / OVMF_VARS_4M.fd\n'
    missing=1
fi

exit "$missing"
