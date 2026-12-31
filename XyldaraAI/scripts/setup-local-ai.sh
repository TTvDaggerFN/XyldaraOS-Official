#!/usr/bin/env bash
# SPDX-License-Identifier: LicenseRef-XyldaraAI-Proprietary
# Download and verify the pinned local inference runtime and starter model.
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
CACHE_DIR="${XYLDARA_AI_CACHE_DIR:-$ROOT/.cache}"
LLAMA_BUILD="b13729"
LLAMA_ARCHIVE="llama-${LLAMA_BUILD}-bin-ubuntu-x64.tar.gz"
LLAMA_URL="https://github.com/ggml-org/llama.cpp/releases/download/${LLAMA_BUILD}/${LLAMA_ARCHIVE}"
LLAMA_SHA256="13beb4f4e63e957da0488131eaf19358097f2870ecb690e42eac845575c65d9e"
MODEL_FILE="qwen2.5-0.5b-instruct-q4_k_m.gguf"
MODEL_URL="https://huggingface.co/Qwen/Qwen2.5-0.5B-Instruct-GGUF/resolve/main/${MODEL_FILE}"
MODEL_SHA256="74a4da8c9fdbcd15bd1f6d01d621410d31c6fc00986f5eb687824e7b93d7a9db"

RUNTIME_DIR="$CACHE_DIR/llama.cpp"
MODEL_DIR="$CACHE_DIR/models"
RUNTIME="$RUNTIME_DIR/llama-server"
MODEL="$MODEL_DIR/$MODEL_FILE"

require_tool() {
    command -v "$1" >/dev/null 2>&1 || { echo "Missing required tool: $1" >&2; exit 1; }
}

require_tool curl
require_tool tar
require_tool sha256sum

mkdir -p "$RUNTIME_DIR" "$MODEL_DIR"

verify_sha256() {
    local file="$1" expected="$2" actual
    actual="$(sha256sum "$file" | awk '{print $1}')"
    if [[ "$actual" != "$expected" ]]; then
        echo "SHA-256 mismatch for $file" >&2
        echo "  expected: $expected" >&2
        echo "  actual:   $actual" >&2
        exit 1
    fi
}

if [[ ! -x "$RUNTIME" ]]; then
    echo "[1/2] Downloading llama.cpp ${LLAMA_BUILD} (24 MB)…"
    archive="$CACHE_DIR/$LLAMA_ARCHIVE"
    if [[ ! -f "$archive" ]]; then
        curl -L --fail --retry 2 -o "$archive.part" "$LLAMA_URL"
        mv "$archive.part" "$archive"
    fi
    verify_sha256 "$archive" "$LLAMA_SHA256"
    tar -xzf "$archive" -C "$RUNTIME_DIR" --strip-components=1
    chmod +x "$RUNTIME"
else
    echo "[1/2] llama.cpp runtime already present: $RUNTIME"
fi

if [[ ! -s "$MODEL" ]]; then
    echo "[2/2] Downloading ${MODEL_FILE} (469 MiB)…"
    curl -L --fail --retry 2 -C - -o "$MODEL.part" "$MODEL_URL" || {
        echo "Download interrupted. The .part file is kept for resume." >&2
        exit 1
    }
    mv "$MODEL.part" "$MODEL"
else
    echo "[2/2] Model already present: $MODEL"
fi
verify_sha256 "$MODEL" "$MODEL_SHA256"

if [[ ! -x "$RUNTIME" ]]; then
    echo "Runtime was not extracted correctly: $RUNTIME" >&2
    exit 1
fi

echo
echo "Xyldara AI local runtime is ready."
echo "  Cache:   $CACHE_DIR"
echo "  Runtime: $RUNTIME"
echo "  Model:   $MODEL"
echo
echo "Next steps:"
echo "  export XYLDARA_AI_CACHE_DIR=\"$CACHE_DIR\"   # only needed if you changed the default"
echo "  cd \"$ROOT\" && ./xyai doctor"
echo "  cd \"$ROOT\" && ./xyai chat"
echo "  cd \"$ROOT\" && ./xyai web"
