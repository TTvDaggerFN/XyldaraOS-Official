#!/usr/bin/env bash
# SPDX-License-Identifier: LicenseRef-XyldaraOS-Proprietary
# Build the Xyldara Defender 0.1 signature database and integrity baseline
# for a live rootfs, and sign both with a per-build Ed25519 key.
#
# Usage: build-defender-db.sh AIROOT ROOT_DIR [SOURCE_DATE_EPOCH]
#
# Installs:
#   /etc/xyldara/defender/signatures.json (+ .sig)  test signature rules
#   /etc/xyldara/defender/trusted/xyldara-defender-live.pem
#   /usr/share/xyldara/defender/integrity.sha256 (+ .sig)  baseline hashes
#
# The private key is discarded; only the public key is installed. The
# signature rules are test rules (one ASCII pattern and two SHA-256 hashes:
# a fixed test file and the EICAR antivirus test file). They are not a real
# malware feed.
set -euo pipefail

AIROOT="$1"
ROOT_DIR="$2"
EPOCH="${3:-1767225600}"
DEF_CONF="$AIROOT/etc/xyldara/defender"
DEF_TRUST="$DEF_CONF/trusted"
DEF_SHARE="$AIROOT/usr/share/xyldara/defender"

command -v openssl >/dev/null || { echo "[defender] openssl is required to sign the databases" >&2; exit 1; }
mkdir -p "$DEF_TRUST" "$DEF_SHARE"

work="$(mktemp -d)"
trap 'rm -rf "$work"' EXIT

openssl genpkey -algorithm ED25519 -out "$work/live-key.pem" 2>/dev/null
openssl pkey -in "$work/live-key.pem" -pubout -out "$DEF_TRUST/xyldara-defender-live.pem" 2>/dev/null
chmod 644 "$DEF_TRUST/xyldara-defender-live.pem"

hash_marker="$(printf 'XYLDARA_DEFENDER_HASH_TEST_FILE\n' | sha256sum | cut -d' ' -f1)"
eicar='X5O!P%@AP[4\PZX54(P^)7CC)7}$EICAR-STANDARD-ANTIVIRUS-TEST-FILE!$H+H*'
hash_eicar="$(printf '%s\n' "$eicar" | sha256sum | cut -d' ' -f1)"

cat > "$DEF_CONF/signatures.json" <<EOF
{
  "version": 1,
  "name": "XYLDARA Defender Test Signatures",
  "updated": "2026-12-31",
  "rules": [
    {
      "id": "XYD-TEST-MARKER",
      "name": "XYLDARA Defender test marker",
      "kind": "pattern",
      "pattern": "XYLDARA_DEFENDER_TEST_MARKER"
    },
    {
      "id": "XYD-TEST-HASH",
      "name": "XYLDARA Defender test file (hash)",
      "kind": "sha256",
      "sha256": "$hash_marker"
    },
    {
      "id": "XYD-EICAR",
      "name": "EICAR antivirus test file",
      "kind": "sha256",
      "sha256": "$hash_eicar"
    }
  ]
}
EOF
chmod 644 "$DEF_CONF/signatures.json"
openssl pkeyutl -sign -inkey "$work/live-key.pem" -rawin \
    -in "$DEF_CONF/signatures.json" -out "$DEF_CONF/signatures.json.sig"
chmod 644 "$DEF_CONF/signatures.json.sig"

# Integrity baseline: key XYLDARA OS files that exist in the live image.
files=(
    usr/local/bin/xyldara-shell
    usr/local/bin/xyldara-control
    usr/local/bin/xyldara-files
    usr/local/bin/xyldara-store
    usr/local/bin/xyldara-browser
    usr/local/bin/xyldara-defender
    usr/local/bin/xyldara-xyr
    usr/local/bin/xyldara-hwd
    usr/local/bin/xyldara-lockscreen
    usr/lib/os-release
    etc/xyldara/browser/blocklist.conf
    etc/xyldara/defender/signatures.json
    etc/xyldara/xyr/trusted/xyldara-live.pem
    etc/xyldara/store/trusted/xyldara-live.pem
    etc/xyldara/store/sources.conf
    usr/share/xyldara/store/repo/index.json
    usr/share/xyldara/store/repo/index.json.sig
    usr/share/xyldara/defender/main.qml
    usr/share/xyldara/defender/DefenderButton.qml
    usr/share/xyldara/defender/XyldaraEmblem.qml
    usr/local/bin/xyldara-ai
    usr/share/xyldara/ai/xyai
    usr/share/xyldara/ai/xyldara_ai/os_integration.py
    usr/share/xyldara/ai/main.qml
    usr/local/bin/xyldara-perf
    usr/share/xyldara/perf/main.qml
    usr/local/bin/xyldara-security
    usr/share/xyldara/security/main.qml
    usr/local/bin/xyldara-recovery
)
for f in "${files[@]}"; do
    if [ ! -f "$AIROOT/$f" ]; then
        echo "[defender] ERROR: baseline file missing from live rootfs: $f" >&2
        exit 1
    fi
done
( cd "$AIROOT" && sha256sum "${files[@]}" ) \
    | sed 's|^\([0-9a-f]\{64\}\)  |\1  /|' > "$DEF_SHARE/integrity.sha256"
chmod 644 "$DEF_SHARE/integrity.sha256"
openssl pkeyutl -sign -inkey "$work/live-key.pem" -rawin \
    -in "$DEF_SHARE/integrity.sha256" -out "$DEF_SHARE/integrity.sha256.sig"
chmod 644 "$DEF_SHARE/integrity.sha256.sig"

echo "[defender] signatures: 3 rules (1 pattern, 2 sha256); integrity baseline: ${#files[@]} files"
