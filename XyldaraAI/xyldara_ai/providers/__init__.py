# SPDX-License-Identifier: LicenseRef-XyldaraAI-Proprietary
"""Replaceable inference providers for Xyldara AI."""
from .base import Provider, ToolCallAccumulator
from .discovery import discover_gguf_models, find_local_models
from .llama_cpp import LlamaCppProvider, LlamaServerManager
from .ollama import OllamaProvider
from .router import ModelRouter, RoutingDecision, build_default_router

__all__ = [
    "LlamaCppProvider",
    "LlamaServerManager",
    "ModelRouter",
    "OllamaProvider",
    "Provider",
    "RoutingDecision",
    "ToolCallAccumulator",
    "build_default_router",
    "discover_gguf_models",
    "find_local_models",
]
