#!/usr/bin/env bash
# SPDX-License-Identifier: LicenseRef-XyldaraOS-Proprietary
# Build the XYLDARA OS stable ISO (x86_64, UEFI systemd-boot).
#
# The build uses the Arch Linux environment prepared by setup-arch-env.sh.
# It runs in three proot phases so that no real root privileges, mounts, or
# chroots are needed on the host:
#   1. install Arch packages into the live root filesystem (--noscriptlet)
#   2. run the post-install steps inside a proot rooted at the live rootfs
#      (ldconfig, sysusers, mkinitcpio with the archiso hook)
#   3. build airootfs.sfs, the FAT EFI system partition, and the ISO with xorriso
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
BUILD="$ROOT_DIR/build"
ROOTS="$BUILD/arch/root.x86_64"
PROOT="$BUILD/tools/proot"
PROFILE="$ROOT_DIR/linux/archiso/profile"
WORK="$BUILD/iso-work"
OUT="$BUILD/iso-out"
CACHE="$BUILD/pacman-cache"
AIROOT="$WORK/airootfs"
ISOF="$WORK/isofs"
EPOCH="${SOURCE_DATE_EPOCH:-1767225600}"
ISO_UUID="$(TZ=UTC date --date="@$EPOCH" +%Y-%m-%d-%H-%M-%S-00)"
ISO_LABEL="XYLDARA_$(TZ=UTC date --date="@$EPOCH" +%Y%m)"
ISO_VERSION="$(TZ=UTC date --date="@$EPOCH" +%Y.%m.%d)"
ISO_NAME="xyldaraos-1.0.0-x86_64.iso"

if [ ! -x "$PROOT" ] || [ ! -x "$ROOTS/usr/bin/pacman" ]; then
    echo "Arch build environment is missing; run linux/scripts/setup-arch-env.sh first." >&2
    exit 1
fi
if [ ! -x "$ROOTS/usr/bin/g++" ] || [ ! -x "$ROOTS/usr/bin/cmake" ] || [ ! -d "$ROOTS/usr/lib/cmake/Qt6Quick" ] || [ ! -d "$ROOTS/usr/lib/cmake/Qt6WebEngineQuick" ] || [ ! -d "$ROOTS/usr/lib/cmake/LayerShellQt" ] \
    || [ ! -x "$ROOTS/usr/bin/wayland-scanner" ] || [ ! -f "$ROOTS/usr/include/security/pam_appl.h" ] \
    || [ ! -f "$ROOTS/usr/share/wayland-protocols/staging/ext-session-lock/ext-session-lock-v1.xml" ]; then
    echo "Qt 6 / layer-shell-qt / Wayland / PAM build tools are missing; run linux/scripts/setup-arch-env.sh to update the build environment." >&2
    exit 1
fi

echo "[build] SOURCE_DATE_EPOCH=$EPOCH iso_uuid=$ISO_UUID"
rm -rf "$WORK"
mkdir -p "$WORK" "$AIROOT/var/lib/pacman/local" "$AIROOT/var/lib/pacman/sync" "$AIROOT/var/log" \
         "$AIROOT/etc/pacman.d" "$AIROOT/etc/pacman.d/hooks" "$CACHE" "$OUT"
cp -a "$ROOTS/var/lib/pacman/sync/." "$AIROOT/var/lib/pacman/sync/"

PACKAGES=$(grep -v '^[[:space:]]*#' "$PROFILE/packages.x86_64" | awk 'NF {print $1}' | tr '\n' ' ')

echo "[build] phase 1: installing Arch packages into the live rootfs"
# shellcheck disable=SC2086
"$PROOT" -0 -r "$ROOTS" \
    -b /proc -b /dev -b /sys \
    -b "$AIROOT:/airoot" \
    -b "$CACHE:/cache" \
    -b "$PROFILE:/profile" \
    -w / /bin/bash -c "
        set -e
        pacman --root /airoot --dbpath /airoot/var/lib/pacman --cachedir /cache \
            --config /profile/pacman.conf --gpgdir /etc/pacman.d/gnupg \
            --hookdir /airoot/etc/pacman.d/hooks \
            --noscriptlet --noconfirm --needed -S $PACKAGES
    "
# Firmware packages are large and are needed only in the live root, not in the
# build cache; remove them so the build fits on small disks.
find "$CACHE" -maxdepth 1 -name 'linux-firmware-*.pkg.tar.zst' -delete

echo "[build] phase 2: copying profile overlay and running post-install tasks"
cp -a "$PROFILE/airootfs/." "$AIROOT/"
cp -a "$ROOTS/etc/pacman.d/gnupg" "$AIROOT/etc/pacman.d/gnupg"
printf 'uninitialized\n' > "$AIROOT/etc/machine-id"
chmod 0444 "$AIROOT/etc/machine-id"
rm -f "$AIROOT/etc/resolv.conf"
ln -sfn ../run/systemd/resolve/stub-resolv.conf "$AIROOT/etc/resolv.conf"

"$PROOT" -0 -r "$AIROOT" -b /proc -b /dev -b /sys -w / /bin/bash -c '
    set -e
    if [ -x /usr/bin/ldconfig ]; then /usr/bin/ldconfig; fi
    if [ -x /usr/bin/systemd-sysusers ]; then /usr/bin/systemd-sysusers; fi
    # Live image desktop passwords. The login manager checks them with PAM
    # and its session picker lists both accounts; docs/README and the login
    # screen show them for this developer preview live image. root and xyldara
    # have different passwords, so the PAM check differs per account.
    printf "root:xyldara\\n" | /usr/bin/chpasswd
    if ! /usr/bin/id xyldara >/dev/null 2>&1; then
        /usr/bin/useradd -m -s /bin/bash -G seat,audio,video,input,render xyldara
    fi
    printf "xyldara:xyldarauser\\n" | /usr/bin/chpasswd
    KVER=$(ls /usr/lib/modules | head -n 1)
    /usr/bin/depmod -a "$KVER"
    cp /usr/lib/modules/"$KVER"/vmlinuz /boot/vmlinuz-linux
    /usr/bin/mkinitcpio -g /boot/initramfs-linux.img -k /boot/vmlinuz-linux
    if [ -x /usr/bin/fc-cache ]; then /usr/bin/fc-cache -f >/dev/null 2>&1 || true; fi
    # Generate the locales listed in /etc/locale.gen (en_US.UTF-8 and
    # de_DE.UTF-8) for the Xyldara Control SYSTEM pane language choices.
    if [ -x /usr/bin/locale-gen ]; then /usr/bin/locale-gen; fi
    mkdir -p /var/lib/systemd/network
'

# The kernel package installs vmlinuz under /usr/lib/modules; /boot/vmlinuz-linux
# is normally made by its scriptlet, which does not run in phase 1.
if [ ! -e "$AIROOT/boot/vmlinuz-linux" ]; then
    KERNEL_IMAGE=$(find "$AIROOT/usr/lib/modules" -maxdepth 2 -name vmlinuz 2>/dev/null | head -n 1 || true)
    if [ -z "$KERNEL_IMAGE" ]; then
        echo "[build] ERROR: Linux kernel image not found in airootfs" >&2
        exit 1
    fi
    cp -L "$KERNEL_IMAGE" "$AIROOT/boot/vmlinuz-linux"
fi
if [ ! -s "$AIROOT/boot/initramfs-linux.img" ]; then
    echo "[build] ERROR: initramfs-linux.img was not generated" >&2
    exit 1
fi

echo "[build] phase 2b: building the XYLDARA OS components (Qt 6 / QML) and installing them into the live rootfs"
build_component() {
    local src="$1" binary="$2" qml_dst="$3"
    local bdir="$BUILD/component-build"
    rm -rf "$bdir"
    mkdir -p "$bdir"
    "$PROOT" -0 -r "$ROOTS" -b /proc -b /dev -b /sys \
        -b "$ROOT_DIR/$src:/src" \
        -b "$bdir:/build" \
        -w /build /bin/bash -c '
            set -e
            cmake -S /src -B /build -DCMAKE_BUILD_TYPE=Release
            cmake --build /build --parallel 2
        '
    install -Dm755 "$bdir/$binary" "$AIROOT/usr/local/bin/$binary"
    if [ -n "$qml_dst" ]; then
        mkdir -p "$AIROOT/usr/share/xyldara/$qml_dst"
        cp -a "$ROOT_DIR/$src/qml/." "$AIROOT/usr/share/xyldara/$qml_dst/"
    fi
    rm -rf "$bdir"
}
build_component linux/shell xyldara-shell shell
build_component linux/hwd xyldara-hwd ""
build_component linux/settings xyldara-control settings
build_component linux/files xyldara-files files
build_component linux/store xyldara-store store
build_component linux/browser xyldara-browser browser
build_component linux/defender xyldara-defender defender
build_component linux/login xyldara-lockscreen ""
build_component linux/xyr xyldara-xyr ""
build_component linux/xyr-sample xyldara-xyr-sample ""
build_component linux/ai xyldara-ai ai
build_component linux/perf xyldara-perf perf
build_component linux/security xyldara-security security
build_component linux/recovery xyldara-recovery ""
build_component linux/installer xyldara-installer installer
build_component linux/updater xyldara-updater updater

# Xyldara AI OS integration: install the Xyldara AI 0.2.0 Python backend
# (standard library only) at /usr/share/xyldara/ai for the xyldara-ai window
# and CLI. No language model is bundled; the integration answers offline with
# read-only OS tools until a local GGUF model and llama-server are installed.
mkdir -p "$AIROOT/usr/share/xyldara/ai"
cp -a "$ROOT_DIR/XyldaraAI/xyldara_ai" "$AIROOT/usr/share/xyldara/ai/"
cp -a "$ROOT_DIR/XyldaraAI/xyai" "$ROOT_DIR/XyldaraAI/LICENSE" "$ROOT_DIR/XyldaraAI/THIRD_PARTY.md" \
    "$ROOT_DIR/XyldaraAI/VERSION" "$AIROOT/usr/share/xyldara/ai/"
find "$AIROOT/usr/share/xyldara/ai" -name '__pycache__' -type d -prune -exec rm -rf {} +
find "$AIROOT/usr/share/xyldara/ai" -name '*.pyc' -delete
chmod -R a+rX "$AIROOT/usr/share/xyldara/ai"
chmod 755 "$AIROOT/usr/share/xyldara/ai/xyai"

# Compatibility aliases: scripts and existing YeeYeeOS development
# installations that call the old /usr/local/bin/yee-* names keep working.
for pair in             "yee-shell:xyldara-shell" "yee-settings:xyldara-control" \
            "yee-files:xyldara-files" "yee-store:xyldara-store" "yee-browser:xyldara-browser" \
            "yee-defender:xyldara-defender" "yee-ai:xyldara-ai" "yee-perf:xyldara-perf" \
            "yee-security:xyldara-security" "yee-recovery:xyldara-recovery" \
            "yee-installer:xyldara-installer" \
            "yee-updater:xyldara-updater" \
            "yee-hwd:xyldara-hwd" \
            "yee-lockscreen:xyldara-lockscreen" "yee-login:xyldara-login" \
            "yee-session:xyldara-session" "yee-welcome:xyldara-welcome" \
            "yee-release:xyldara-release" "yee-wifi-sim:xyldara-wifi-sim" \
            "yee-hw-report:xyldara-hw-report"; do
    old_alias="${pair%%:*}"
    new_name="${pair##*:}"
    ln -sfn "$new_name" "$AIROOT/usr/local/bin/$old_alias"
done
# Legacy PAM service name for older lock screens and login scripts.
cp "$AIROOT/etc/pam.d/xyldara-login" "$AIROOT/etc/pam.d/yee-login"
# XYLDARA brand assets (SVG) and the application icon.
mkdir -p "$AIROOT/usr/share/xyldara/branding" "$AIROOT/usr/share/icons/hicolor/scalable/apps"
cp -a "$ROOT_DIR"/branding/*.svg "$AIROOT/usr/share/xyldara/branding/"
cp "$ROOT_DIR/branding/xyldara-app-icon.svg" "$AIROOT/usr/share/icons/hicolor/scalable/apps/xyldara-app-icon.svg"
# Xyldara Runtime (XYR): pack and sign the sample .xyldara packages for this
# build, install the build's signing public key as a trusted key, and build
# the signed Xyldara Store repository for the live image.
XYLDARA_PROOT="$PROOT" XYLDARA_ROOTFS="$AIROOT" \
    bash "$ROOT_DIR/linux/scripts/build-xyr-packages.sh" "$AIROOT" "$ROOT_DIR" "$EPOCH"
# Xyldara Defender: sign the test signature database and the integrity
# baseline of the key XYLDARA OS files, and install the Defender trusted key.
bash "$ROOT_DIR/linux/scripts/build-defender-db.sh" "$AIROOT" "$ROOT_DIR" "$EPOCH"

for unit in \
    "$AIROOT/usr/lib/systemd/system/NetworkManager.service" \
    "$AIROOT/usr/lib/systemd/system/systemd-resolved.service" \
    "$AIROOT/usr/local/bin/xyldara-login" \
    "$AIROOT/usr/local/bin/xyldara-lockscreen" \
    "$AIROOT/usr/local/bin/xyldara-shell" \
    "$AIROOT/usr/local/bin/xyldara-hwd" \
    "$AIROOT/usr/local/bin/xyldara-hw-report" \
    "$AIROOT/usr/local/bin/xyldara-splash" \
    "$AIROOT/etc/systemd/system/xyldara-splash.service" \
    "$AIROOT/usr/local/bin/yee-shell" \
    "$AIROOT/usr/local/bin/yee-settings" \
    "$AIROOT/etc/pam.d/yee-login" \
    "$AIROOT/usr/share/applications/xyldara-control.desktop" \
    "$AIROOT/usr/share/applications/xyldara-files.desktop" \
    "$AIROOT/usr/share/applications/xyldara-store.desktop" \
    "$AIROOT/usr/share/applications/xyldara-browser.desktop" \
    "$AIROOT/usr/share/applications/xyldara-defender.desktop" \
    "$AIROOT/usr/share/xyldara/branding/xyldara-emblem.svg" \
    "$AIROOT/usr/share/xyldara/branding/xyldara-boot-splash.svg" \
    "$AIROOT/usr/share/icons/hicolor/scalable/apps/xyldara-app-icon.svg" \
    "$AIROOT/usr/share/xyldara/shell/XyldaraEmblem.qml" \
    "$AIROOT/usr/share/xyldara/settings/XyldaraEmblem.qml" \
    "$AIROOT/usr/share/xyldara/files/XyldaraEmblem.qml" \
    "$AIROOT/usr/share/xyldara/sounds/test-tone.wav" \
    "$AIROOT/usr/local/bin/xyldara-control" \
    "$AIROOT/usr/local/bin/xyldara-files" \
    "$AIROOT/usr/local/bin/xyldara-store" \
    "$AIROOT/usr/local/bin/xyldara-defender" \
    "$AIROOT/usr/local/bin/xyldara-xyr" \
    "$AIROOT/usr/local/bin/xyldara-xyr-sample" \
    "$AIROOT/usr/bin/bwrap" \
    "$AIROOT/usr/bin/openssl" \
    "$AIROOT/usr/bin/unsquashfs" \
    "$AIROOT/usr/share/xyldara/apps/xyldara-xyr-sample.xyldara" \
    "$AIROOT/usr/share/xyldara/apps/xyldara-xyr-probe.xyldara" \
    "$AIROOT/usr/share/xyldara/apps/xyldara-xyr-probe-open.xyldara" \
    "$AIROOT/etc/xyldara/xyr/trusted/xyldara-live.pem" \
    "$AIROOT/etc/xyldara/store/trusted/xyldara-live.pem" \
    "$AIROOT/etc/xyldara/store/sources.conf" \
    "$AIROOT/usr/share/xyldara/store/repo/index.json" \
    "$AIROOT/usr/share/xyldara/store/repo/index.json.sig" \
    "$AIROOT/usr/share/xyldara/store/repo/packages/xyldara-xyr-sample.xyldara" \
    "$AIROOT/usr/share/xyldara/store/repo/packages/xyldara-xyr-probe.xyldara" \
    "$AIROOT/usr/share/xyldara/store/repo/packages/xyldara-xyr-probe-open-0.1.0.xyldara" \
    "$AIROOT/home/xyldara/.bashrc" \
    "$AIROOT/usr/share/xyldara/shell/main.qml" \
    "$AIROOT/usr/share/xyldara/settings/main.qml" \
    "$AIROOT/usr/share/xyldara/settings/NetButton.qml" \
    "$AIROOT/usr/share/xyldara/files/main.qml" \
    "$AIROOT/usr/share/xyldara/store/main.qml" \
    "$AIROOT/usr/share/xyldara/store/StoreButton.qml" \
    "$AIROOT/usr/share/xyldara/store/XyldaraEmblem.qml" \
    "$AIROOT/usr/share/xyldara/browser/main.qml" \
    "$AIROOT/usr/share/xyldara/browser/BrowserButton.qml" \
    "$AIROOT/usr/share/xyldara/browser/XyldaraEmblem.qml" \
    "$AIROOT/etc/xyldara/browser/blocklist.conf" \
    "$AIROOT/etc/xyldara/defender/signatures.json" \
    "$AIROOT/etc/xyldara/defender/signatures.json.sig" \
    "$AIROOT/etc/xyldara/defender/trusted/xyldara-defender-live.pem" \
    "$AIROOT/usr/share/xyldara/defender/integrity.sha256" \
    "$AIROOT/usr/share/xyldara/defender/integrity.sha256.sig" \
    "$AIROOT/usr/share/xyldara/defender/main.qml" \
    "$AIROOT/usr/share/xyldara/defender/DefenderButton.qml" \
    "$AIROOT/usr/share/xyldara/defender/XyldaraEmblem.qml" \
    "$AIROOT/usr/local/bin/xyldara-ai" \
    "$AIROOT/usr/share/applications/xyldara-ai.desktop" \
    "$AIROOT/usr/share/xyldara/ai/main.qml" \
    "$AIROOT/usr/share/xyldara/ai/AiButton.qml" \
    "$AIROOT/usr/share/xyldara/ai/XyldaraEmblem.qml" \
    "$AIROOT/usr/share/xyldara/ai/xyai" \
    "$AIROOT/usr/share/xyldara/ai/xyldara_ai/os_integration.py" \
    "$AIROOT/usr/local/bin/xyldara-perf" \
    "$AIROOT/usr/share/applications/xyldara-perf.desktop" \
    "$AIROOT/usr/share/xyldara/perf/main.qml" \
    "$AIROOT/usr/share/xyldara/perf/PerfButton.qml" \
    "$AIROOT/usr/share/xyldara/perf/XyldaraEmblem.qml" \
    "$AIROOT/usr/local/bin/xyldara-security" \
    "$AIROOT/usr/share/applications/xyldara-security.desktop" \
    "$AIROOT/usr/share/xyldara/security/main.qml" \
    "$AIROOT/usr/share/xyldara/security/SecurityButton.qml" \
    "$AIROOT/usr/share/xyldara/security/XyldaraEmblem.qml" \
    "$AIROOT/etc/sysctl.d/80-xyldara-security.conf" \
    "$AIROOT/etc/systemd/system/xyldara-security-audit.service" \
    "$AIROOT/etc/systemd/system/xyldara-security-audit.timer" \
    "$AIROOT/usr/local/bin/xyldara-recovery" \
    "$AIROOT/usr/local/bin/yee-recovery" \
    "$AIROOT/usr/local/bin/xyldara-installer" \
    "$AIROOT/usr/local/bin/yee-installer" \
    "$AIROOT/usr/share/applications/xyldara-installer.desktop" \
    "$AIROOT/usr/share/xyldara/installer/main.qml" \
    "$AIROOT/usr/share/xyldara/installer/InstallerButton.qml" \
    "$AIROOT/usr/share/xyldara/installer/XyldaraEmblem.qml" \
    "$AIROOT/usr/local/bin/xyldara-updater" \
    "$AIROOT/usr/local/bin/yee-updater" \
    "$AIROOT/usr/share/applications/xyldara-updater.desktop" \
    "$AIROOT/usr/share/xyldara/updater/main.qml" \
    "$AIROOT/usr/share/xyldara/updater/UpdaterButton.qml" \
    "$AIROOT/usr/share/xyldara/updater/XyldaraEmblem.qml" \
    "$AIROOT/etc/xyldara/updater/trusted/xyldara-updates.pem" \
    "$AIROOT/usr/bin/unsquashfs" \
    "$AIROOT/usr/bin/foot" \
    "$AIROOT/usr/share/applications/foot.desktop" \
    "$AIROOT/usr/bin/python3" \
    "$AIROOT/usr/local/bin/xyldara-browser" \
    "$AIROOT/usr/lib/libQt6WebEngineCore.so.6" \
    "$AIROOT/usr/lib/libQt6WebEngineQuick.so.6" \
    "$AIROOT/usr/lib/qt6/QtWebEngineProcess" \
    "$AIROOT/usr/bin/labwc" \
    "$AIROOT/usr/bin/seatd" \
    "$AIROOT/usr/bin/runuser" \
    "$AIROOT/usr/bin/dbus-daemon" \
    "$AIROOT/usr/bin/unix_chkpwd" \
    "$AIROOT/usr/share/zoneinfo/Europe/Berlin" \
    "$AIROOT/usr/bin/timedatectl" \
    "$AIROOT/usr/bin/localectl" \
    "$AIROOT/usr/bin/NetworkManager" \
    "$AIROOT/usr/bin/nmcli" \
    "$AIROOT/usr/bin/wpa_supplicant" \
    "$AIROOT/usr/bin/pipewire" \
    "$AIROOT/usr/bin/wireplumber" \
    "$AIROOT/usr/lib/security/pam_unix.so" \
    "$AIROOT/etc/pam.d/xyldara-login" \
    "$AIROOT/etc/xyldara-login/labwc/rc.xml" \
    "$AIROOT/etc/NetworkManager/NetworkManager.conf" \
    "$AIROOT/etc/xdg/labwc/rc.xml" \
    "$AIROOT/etc/xdg/labwc/autostart" \
    "$AIROOT/usr/share/themes/Xyldara/openbox-3/themerc"; do
    if [ ! -e "$unit" ]; then
        echo "[build] ERROR: expected file missing from live rootfs: $unit" >&2
        exit 1
    fi
done
# seatd.service is a symlink in the profile overlay (its absolute target only
# resolves inside the live root, so it is checked as a link here).
if [ ! -L "$AIROOT/etc/systemd/system/multi-user.target.wants/seatd.service" ]; then
    echo "[build] ERROR: seatd.service is not enabled in the live rootfs" >&2
    exit 1
fi
# getty@tty1 starts the login manager on tty1. The live ISO used to get this
# link from systemd's first-boot presets (machine-id "uninitialized"); an
# installed system has a real machine-id, so the link must be in the image.
if [ ! -L "$AIROOT/etc/systemd/system/getty.target.wants/getty@tty1.service" ]; then
    echo "[build] ERROR: getty@tty1.service is not enabled in the live rootfs" >&2
    exit 1
fi
if [ ! -L "$AIROOT/etc/systemd/system/multi-user.target.wants/xyldara-splash.service" ]; then
    echo "[build] ERROR: xyldara-splash.service is not enabled in the live rootfs" >&2
    exit 1
fi
if [ ! -L "$AIROOT/etc/systemd/system/timers.target.wants/xyldara-security-audit.timer" ]; then
    echo "[build] ERROR: xyldara-security-audit.timer is not enabled in the live rootfs" >&2
    exit 1
fi

# Directories created by build tools and tar extraction can carry mode 0700.
# A live OS needs world-searchable system directories so non-root services
# (dbus-broker, systemd-networkd, iwd) can execute binaries and load libraries.
find "$AIROOT" -type d -exec chmod 755 {} +

# The build runs through proot, so mksquashfs stores every file as root:root.
# A pseudo-file modify list gives the xyldara account (uid 1000) its home
# directory and skel files, so xyldara can save per-user settings (clock format,
# keyboard layout, proxy) under /home/xyldara/.config.
: > "$WORK/xyldara-home.pf"
printf 'home/xyldara m 700 1000 1000\n' >> "$WORK/xyldara-home.pf"
( cd "$AIROOT" && find home/xyldara -mindepth 1 -type d -printf '%p m 755 1000 1000\n' >> "$WORK/xyldara-home.pf" )
( cd "$AIROOT" && find home/xyldara -mindepth 1 -type f -printf '%p m 644 1000 1000\n' >> "$WORK/xyldara-home.pf" )
if [ "$(wc -l < "$WORK/xyldara-home.pf")" -lt 2 ]; then
    echo "[build] ERROR: xyldara home pseudo-file list is empty" >&2
    exit 1
fi

echo "[build] phase 3: creating squashfs, EFI system partition, and ISO"
"$PROOT" -0 -r "$ROOTS" -b /proc -b /dev -b /sys -b "$WORK:/work" -b "$OUT:/out" -b "$PROFILE:/profile" -w / /bin/bash -c "
    set -e
    export SOURCE_DATE_EPOCH=$EPOCH
    AIROOT=/work/airootfs
    ISOF=/work/isofs
    BOOT=/work/boot

    rm -rf \"\$ISOF\" \"\$BOOT\" /work/efiboot.img
    rm -f /out/$ISO_NAME
    mkdir -p \"\$ISOF/xyldara/x86_64\" \"\$ISOF/xyldara/boot/x86_64\" \"\$ISOF/EFI/BOOT\" \"\$ISOF/loader/entries\" \"\$BOOT\"

    # Clean live root before packing it.
    rm -rf \"\$AIROOT/var/cache/pacman/pkg\"/* \"\$AIROOT/var/lib/pacman/sync\"/*
    rm -f \"\$AIROOT/var/log\"/*.log \"\$AIROOT/var/log/journal\"/* 2>/dev/null || true
    mkdir -p \"\$BOOT\"
    cp -a \"\$AIROOT/boot/vmlinuz-linux\" \"\$AIROOT/boot/initramfs-linux.img\" \"\$BOOT/\"
    rm -f \"\$AIROOT/boot/vmlinuz-linux\" \"\$AIROOT/boot/initramfs-linux.img\"

    mksquashfs \"\$AIROOT\" \"\$ISOF/xyldara/x86_64/airootfs.sfs\" -noappend -comp zstd -Xcompression-level 15 -b 1M -pf /work/xyldara-home.pf
    (cd \"\$ISOF/xyldara/x86_64\" && sha512sum airootfs.sfs > airootfs.sha512)

    cp \"\$BOOT/vmlinuz-linux\" \"\$BOOT/initramfs-linux.img\" \"\$ISOF/xyldara/boot/x86_64/\"
    cp \"\$AIROOT/usr/lib/systemd/boot/efi/systemd-bootx64.efi\" \"\$ISOF/EFI/BOOT/BOOTX64.EFI\"
    # The live root is no longer needed once airootfs.sfs and the boot files
    # are copied out; remove it before ISO assembly to keep peak disk use low.
    rm -rf \"\$AIROOT\"

    cp /profile/efiboot/loader/loader.conf \"\$ISOF/loader/loader.conf\"
    for conf in /profile/efiboot/loader/entries/*.conf; do
        sed -e 's|%ARCHISO_UUID%|$ISO_UUID|g' -e 's|%INSTALL_DIR%|xyldara|g' -e 's|%ARCH%|x86_64|g' -e 's|%KERNEL_PARAMS%||g' \
            \"\$conf\" > \"\$ISOF/loader/entries/\$(basename \"\$conf\")\"
    done

    # FAT EFI system partition image.
    SIZE_BYTES=\$(( \$(du -bc \"\$BOOT/vmlinuz-linux\" \"\$BOOT/initramfs-linux.img\" \"\$ISOF/EFI/BOOT/BOOTX64.EFI\" \"\$ISOF/loader/loader.conf\" \"\$ISOF/loader/entries\" | tail -1 | cut -f1) + 16*1024*1024 ))
    SIZE_KIB=\$(( (SIZE_BYTES / 1024 + 1023) / 1024 * 1024 ))
    mkfs.fat -C -n XYLDARA_EFI /work/efiboot.img \"\$SIZE_KIB\" >/dev/null
    mmd -i /work/efiboot.img ::/EFI ::/EFI/BOOT ::/loader ::/loader/entries ::/xyldara ::/xyldara/boot ::/xyldara/boot/x86_64
    mcopy -i /work/efiboot.img \"\$ISOF/EFI/BOOT/BOOTX64.EFI\" ::/EFI/BOOT/BOOTX64.EFI
    mcopy -i /work/efiboot.img \"\$ISOF/loader/loader.conf\" ::/loader/loader.conf
    mcopy -i /work/efiboot.img \"\$ISOF/loader/entries/\"*.conf ::/loader/entries/
    mcopy -i /work/efiboot.img \"\$BOOT/vmlinuz-linux\" \"\$BOOT/initramfs-linux.img\" ::/xyldara/boot/x86_64/

    xorriso -no_rc -as mkisofs \
        -iso-level 3 -full-iso9660-filenames -joliet -joliet-long -rational-rock \
        -volid '$ISO_LABEL' \
        -appid 'XYLDARA OS 1.0.0' \
        -publisher 'YeeYeeDevelopment' \
        -preparer 'prepared by XYLDARA OS build-iso.sh' \
        -partition_offset 16 \
        -append_partition 2 C12A7328-F81F-11D2-BA4B-00A0C93EC93B /work/efiboot.img \
        -appended_part_as_gpt \
        -eltorito-alt-boot -e --interval:appended_partition_2:all:: -no-emul-boot \
        -eltorito-catalog EFI/boot.cat \
        -output /out/$ISO_NAME \"\$ISOF/\"
"

(
    cd "$OUT"
    sha256sum "$ISO_NAME" > "$ISO_NAME.sha256"
)
if [ "${XYLDARA_KEEP_WORK:-${YEE_KEEP_WORK:-0}}" != "1" ]; then
    rm -rf "$WORK" "$BUILD/component-build"
fi
echo "[build] wrote $OUT/$ISO_NAME"
ls -lh "$OUT/$ISO_NAME"
