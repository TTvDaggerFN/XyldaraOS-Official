#!/usr/bin/env bash
# SPDX-License-Identifier: LicenseRef-XyldaraOS-Proprietary
# Prepare an Arch Linux build environment under build/arch/root.x86_64 using
# the official Arch bootstrap tarball and a static proot binary. This lets a
# non-root Linux host run pacman, mkinitcpio, and compile the Qt 6/QML shell.
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
BUILD="$ROOT_DIR/build"
ARCH_DIR="$BUILD/arch"
ROOTS="$ARCH_DIR/root.x86_64"
PROOT="$BUILD/tools/proot"
BOOTSTRAP_URL="${XYLDARA_BOOTSTRAP_URL:-https://geo.mirror.pkgbuild.com/iso/latest/archlinux-bootstrap-x86_64.tar.zst}"
PROOT_URL="${XYLDARA_PROOT_URL:-https://proot.gitlab.io/proot/bin/proot}"
MIRROR="${XYLDARA_ARCH_MIRROR:-https://geo.mirror.pkgbuild.com}"

mkdir -p "$ARCH_DIR" "$BUILD/tools"

if [ ! -x "$PROOT" ]; then
    echo "[setup] downloading proot"
    curl -fsSL --retry 3 -o "$PROOT" "$PROOT_URL"
    chmod +x "$PROOT"
fi

if [ ! -x "$ROOTS/usr/bin/pacman" ]; then
    echo "[setup] downloading Arch Linux bootstrap"
    curl -fsSL --retry 3 -o "$ARCH_DIR/archlinux-bootstrap.tar.zst" "$BOOTSTRAP_URL"
    rm -rf "$ROOTS"
    mkdir -p "$ROOTS"
    unzstd -q -f "$ARCH_DIR/archlinux-bootstrap.tar.zst" -o "$ARCH_DIR/bootstrap.tar"
    tar --no-same-owner --no-same-permissions --delay-directory-restore \
        --strip-components=1 -C "$ROOTS" -xf "$ARCH_DIR/bootstrap.tar"
    rm -f "$ARCH_DIR/bootstrap.tar"
    chmod u+w "$ROOTS"
fi

# The bootstrap ships an empty mirrorlist and may lack DNS settings.
printf 'Server = %s/$repo/os/$arch\n' "$MIRROR" > "$ROOTS/etc/pacman.d/mirrorlist"
rm -f "$ROOTS/etc/resolv.conf"
cp /etc/resolv.conf "$ROOTS/etc/resolv.conf"

if [ ! -x "$ROOTS/usr/bin/mkarchiso" ]; then
    echo "[setup] initialising pacman keyring and installing archiso (network required)"
    "$PROOT" -0 -r "$ROOTS" -b /proc -b /dev -b /sys -w /root /bin/bash -c '
        set -e
        pacman-key --init
        pacman-key --populate archlinux
        pacman -Sy --noconfirm archlinux-keyring
        pacman -S --noconfirm --needed archiso mkinitcpio \
            gcc cmake make pkgconf qt6-base qt6-declarative qt6-wayland qt6-webengine layer-shell-qt \
            wayland wayland-protocols libxkbcommon pam
        pkill -9 -x gpg-agent 2>/dev/null || true
        pkill -9 -x dirmngr 2>/dev/null || true
    '
fi

# Older environments created before 0.7.0 lack Qt 6 / layer-shell-qt build tools;
# the lock screen also needs wayland-protocols, libxkbcommon and PAM headers.
if [ ! -d "$ROOTS/usr/lib/cmake/Qt6Quick" ] || [ ! -d "$ROOTS/usr/lib/cmake/Qt6WebEngineQuick" ] || [ ! -d "$ROOTS/usr/lib/cmake/LayerShellQt" ] || [ ! -x "$ROOTS/usr/bin/cmake" ] \
    || [ ! -x "$ROOTS/usr/bin/wayland-scanner" ] || [ ! -f "$ROOTS/usr/include/security/pam_appl.h" ] \
    || [ ! -f "$ROOTS/usr/share/wayland-protocols/staging/ext-session-lock/ext-session-lock-v1.xml" ]; then
    echo "[setup] installing Qt 6 / QML, layer-shell-qt, Wayland and PAM build tools (network required)"
    "$PROOT" -0 -r "$ROOTS" -b /proc -b /dev -b /sys -w /root /bin/bash -c '
        set -e
        pacman -Sy --noconfirm archlinux-keyring
        pacman -S --noconfirm --needed gcc cmake make pkgconf qt6-base qt6-declarative qt6-wayland qt6-webengine layer-shell-qt \
            wayland wayland-protocols libxkbcommon pam
        pkill -9 -x gpg-agent 2>/dev/null || true
        pkill -9 -x dirmngr 2>/dev/null || true
    '
fi

# The filesystem package can reset the root directory mode to 0555 during
# package installation; make it writable again before creating work dirs.
chmod u+w "$ROOTS"
mkdir -p "$ROOTS/work" "$ROOTS/out" "$ROOTS/profile"
echo "[setup] Arch build environment ready: $ROOTS"
