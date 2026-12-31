#!/usr/bin/env bash
# SPDX-License-Identifier: LicenseRef-XyldaraOS-Proprietary
# Build the sample .xyldara packages for the Xyldara Runtime (XYR) and install
# them plus the build's signing public key into a live rootfs.
#
# Usage: build-xyr-packages.sh AIROOT ROOT_DIR [SOURCE_DATE_EPOCH]
#
# The Ed25519 signing key is generated per build and its private half is
# discarded; only the public key is installed in /etc/xyldara/xyr/trusted.
# The unsigned third package exercises the --allow-unsigned path.
#
# The same script fills the Xyldara Store repository at
# /usr/share/xyldara/store/repo: the signed sample and no-permission probe,
# plus a signed copy of the probe-open package, with a signed index.json.
# The build's public key becomes a trusted Store key, and sources.conf lists
# the repository. XYLDARA_PROOT and XYLDARA_ROOTFS let the script run the
# freshly built `xyldara-store build-index` inside the live rootfs.
set -euo pipefail

AIROOT="$1"
ROOT_DIR="$2"
EPOCH="${3:-1767225600}"
APPS="$AIROOT/usr/share/xyldara/apps"
TRUST="$AIROOT/etc/xyldara/xyr/trusted"
SRC="$ROOT_DIR/linux/xyr/packages"

command -v openssl >/dev/null || { echo "[xyr] openssl is required to sign packages" >&2; exit 1; }
command -v tar >/dev/null || { echo "[xyr] tar is required to build packages" >&2; exit 1; }
mkdir -p "$APPS" "$TRUST"

work="$(mktemp -d)"
trap 'rm -rf "$work"' EXIT

openssl genpkey -algorithm ED25519 -out "$work/live-key.pem" 2>/dev/null
openssl pkey -in "$work/live-key.pem" -pubout -out "$TRUST/xyldara-live.pem" 2>/dev/null
chmod 644 "$TRUST/xyldara-live.pem"

pack() {
    local stage="$1" out="$2" sign="$3"
    # SHA-256 list of every payload file, relative to the package root.
    ( cd "$stage" && find app -type f -print0 | LC_ALL=C sort -z | xargs -0 sha256sum ) > "$stage/files.sha256"
    local entries=(xyldara.json files.sha256)
    if [ "$sign" = "yes" ]; then
        # Detached Ed25519 signature over the exact xyldara.json bytes.
        openssl pkeyutl -sign -inkey "$work/live-key.pem" -rawin \
            -in "$stage/xyldara.json" -out "$stage/manifest.sig"
        entries+=(manifest.sig)
    fi
    entries+=(app)
    tar --sort=name --owner=0 --group=0 --numeric-owner --mtime="@$EPOCH" \
        -C "$stage" -cf "$out" "${entries[@]}"
    chmod 644 "$out"
    echo "[xyr] package $(basename "$out") ($([ "$sign" = yes ] && echo signed || echo unsigned))"
}

# 1. Signed GUI sample: manifest + the compiled Qt Quick sample inside the payload.
stage="$work/sample"; mkdir -p "$stage/app/bin"
cp "$SRC/sample/xyldara.json" "$stage/xyldara.json"
cp "$AIROOT/usr/local/bin/xyldara-xyr-sample" "$stage/app/bin/xyldara-xyr-sample"
chmod 755 "$stage/app/bin/xyldara-xyr-sample"
pack "$stage" "$APPS/xyldara-xyr-sample.xyldara" yes

# 2. Signed console sandbox probe with no permissions.
stage="$work/probe"; mkdir -p "$stage/app/bin"
cp "$SRC/probe/xyldara.json" "$stage/xyldara.json"
cp "$SRC/probe/app/bin/probe" "$stage/app/bin/probe"
chmod 755 "$stage/app/bin/probe"
pack "$stage" "$APPS/xyldara-xyr-probe.xyldara" yes

# 3. Unsigned console probe with the network and storage permissions.
stage="$work/probe-open"; mkdir -p "$stage/app/bin"
cp "$SRC/probe-open/xyldara.json" "$stage/xyldara.json"
cp "$SRC/probe/app/bin/probe" "$stage/app/bin/probe"
chmod 755 "$stage/app/bin/probe"
pack "$stage" "$APPS/xyldara-xyr-probe-open.xyldara" no

# 4. Xyldara Store repository: signed packages, signed Ed25519 index, trusted
#    index key, and the repository list. The live image ships the signed sample,
#    the signed no-permission probe, and a signed copy of probe-open (its
#    network/storage permissions stay declared in the manifest; the standalone
#    probe-open package in /usr/share/xyldara/apps stays unsigned for the
#    --allow-unsigned test).
STORE="$AIROOT/usr/share/xyldara/store"
STORE_TRUST="$AIROOT/etc/xyldara/store/trusted"
mkdir -p "$STORE/repo/packages" "$STORE_TRUST"
stage="$work/store-probe-open"; mkdir -p "$stage/app/bin"
cp "$SRC/probe-open/xyldara.json" "$stage/xyldara.json"
cp "$SRC/probe/app/bin/probe" "$stage/app/bin/probe"
chmod 755 "$stage/app/bin/probe"
pack "$stage" "$work/store-probe-open.xyldara" yes
cp "$APPS/xyldara-xyr-sample.xyldara" "$STORE/repo/packages/"
cp "$APPS/xyldara-xyr-probe.xyldara" "$STORE/repo/packages/"
cp "$work/store-probe-open.xyldara" "$STORE/repo/packages/xyldara-xyr-probe-open-0.1.0.xyldara"
cp "$TRUST/xyldara-live.pem" "$STORE_TRUST/xyldara-live.pem"
chmod 644 "$STORE_TRUST/xyldara-live.pem" "$STORE/repo/packages/"*.xyldara
printf '# Xyldara Store repositories (one directory per line).\n/usr/share/xyldara/store/repo\n' \
    > "$AIROOT/etc/xyldara/store/sources.conf"
chmod 644 "$AIROOT/etc/xyldara/store/sources.conf"
if [ -n "${XYLDARA_PROOT:-}" ] && [ -n "${XYLDARA_ROOTFS:-}" ]; then
    "$XYLDARA_PROOT" -0 -r "$XYLDARA_ROOTFS" -b /proc -b /dev -b /sys \
        -b "$work:/store-sign" -w / \
        /usr/bin/env PATH=/usr/local/bin:/usr/bin:/bin \
        /usr/local/bin/xyldara-store build-index --sign /store-sign/live-key.pem \
        --name "XYLDARA OS Live Repository" /usr/share/xyldara/store/repo
else
    echo "[store] XYLDARA_PROOT and XYLDARA_ROOTFS are required to build the signed repository index" >&2
    exit 1
fi
