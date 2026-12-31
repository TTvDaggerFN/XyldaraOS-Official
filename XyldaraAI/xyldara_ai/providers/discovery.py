# SPDX-License-Identifier: LicenseRef-XyldaraAI-Proprietary
"""Local GGUF model discovery."""
from __future__ import annotations

import re
from pathlib import Path

from ..types import ModelInfo

_QUANT_RE = re.compile(r"(IQ\d+_[A-Z0-9_]+|Q\d+_[A-Z0-9_]+|Q\d+_\d+|F16|F32|BF16)", re.IGNORECASE)


def discover_gguf_models(models_dir: str | Path) -> list[ModelInfo]:
    directory = Path(models_dir)
    if not directory.is_dir():
        return []
    models: list[ModelInfo] = []
    for path in sorted(directory.glob("*.gguf")):
        try:
            if not path.is_file():
                continue
            size = path.stat().st_size
        except OSError:
            continue
        match = _QUANT_RE.search(path.stem)
        models.append(
            ModelInfo(
                id=path.stem,
                name=path.stem,
                source="local-gguf",
                path=str(path),
                size_bytes=size,
                quantization=match.group(1).upper() if match else None,
            )
        )
    return models


def find_local_models(config: object, provider: object | None = None) -> list[ModelInfo]:
    """Combine filesystem GGUF discovery with a provider's model list."""
    models: list[ModelInfo] = []
    seen: set[str] = set()
    llama = getattr(config, "llama_cpp", None)
    active_path = None
    try:
        active_path = str(config.model_path()) if config.model_path() else None  # type: ignore[attr-defined]
    except Exception:
        active_path = None
    if llama is not None:
        for item in discover_gguf_models(llama.models_dir):
            key = item.path or item.id
            seen.add(key)
            item.active = bool(active_path and item.path == active_path)
            models.append(item)
    if provider is not None:
        try:
            remote = provider.list_models()  # type: ignore[attr-defined]
        except Exception:
            remote = []
        for item in remote:
            if active_path and item.path and str(Path(item.path).resolve()) == active_path:
                item.active = True
            key = item.path or item.id
            if key in seen:
                continue
            seen.add(key)
            models.append(item)
    return models
