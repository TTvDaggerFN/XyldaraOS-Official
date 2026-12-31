#!/usr/bin/env bash
# SPDX-License-Identifier: LicenseRef-XyldaraAI-Proprietary
# Optional manual launch of llama-server for debugging. The xyai CLI normally
# manages this server automatically.
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
CACHE_DIR="${XYLDARA_AI_CACHE_DIR:-$ROOT/.cache}"
RUNTIME="${XYLDARA_AI_RUNTIME:-$CACHE_DIR/llama.cpp/llama-server}"
MODEL="${XYLDARA_AI_MODEL:-$CACHE_DIR/models/qwen2.5-0.5b-instruct-q4_k_m.gguf}"
HOST="${XYLDARA_AI_LLAMA_HOST:-127.0.0.1}"
PORT="${XYLDARA_AI_LLAMA_PORT:-18081}"

[[ -x "$RUNTIME" ]] || { echo "Runtime not found: $RUNTIME (run setup-local-ai.sh)" >&2; exit 1; }
[[ -f "$MODEL" ]] || { echo "Model not found: $MODEL (run setup-local-ai.sh)" >&2; exit 1; }

export LD_LIBRARY_PATH="$(dirname "$RUNTIME")${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
exec "$RUNTIME" -m "$MODEL" --host "$HOST" --port "$PORT" \
    -c "${XYLDARA_AI_CONTEXT_SIZE:-2048}" -t "${XYLDARA_AI_THREADS:-2}" \
    -np 1 --no-webui -a xyldara-local
