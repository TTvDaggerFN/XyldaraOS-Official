# SPDX-License-Identifier: LicenseRef-YeeYeeAI-Proprietary
"""Health-aware local model routing.

0.1.0 routes between local providers only. The router checks provider health and
returns a decision with the reason. Cloud providers and cost/privacy/complexity
scoring belong to milestone 0.2.0.
"""
from __future__ import annotations

from dataclasses import dataclass, field
from typing import Any

from ..config import AppConfig, VALID_MODES
from ..errors import ConfigError, ProviderError, ProviderUnavailable
from ..types import ProviderHealth
from .base import Provider
from .llama_cpp import LlamaCppProvider, llama_provider_from_config
from .ollama import OllamaProvider


@dataclass
class RoutingDecision:
    provider: Provider
    name: str
    mode: str
    reason: str
    tried: list[dict[str, Any]] = field(default_factory=list)

    def to_dict(self) -> dict[str, Any]:
        return {
            "provider": self.name,
            "mode": self.mode,
            "reason": self.reason,
            "tried": self.tried,
        }


class ModelRouter:
    def __init__(
        self,
        providers: dict[str, Provider],
        *,
        order: tuple[str, ...] = ("llama.cpp", "ollama"),
        mode: str = "local-only",
    ) -> None:
        self.providers = dict(providers)
        self.order = tuple(order)
        self.mode = mode
        self.last_decision: RoutingDecision | None = None

    def select(self, preferred: str = "auto", mode: str | None = None) -> RoutingDecision:
        effective_mode = mode or self.mode
        if effective_mode == "cloud-preferred":
            raise ProviderUnavailable(
                "YeeYee AI 0.1.0 has no cloud provider. Cloud routing arrives in 0.2.0; "
                "use mode 'local-only' or 'auto'."
            )
        if effective_mode not in VALID_MODES:
            raise ConfigError(f"Unknown routing mode: {effective_mode!r}")

        if preferred == "auto":
            names = [name for name in self.order if name in self.providers]
        else:
            names = [preferred]
        if not names:
            raise ConfigError("No provider names were configured for routing")

        tried: list[dict[str, Any]] = []
        for name in names:
            provider = self.providers.get(name)
            if provider is None:
                tried.append({"provider": name, "ok": False, "detail": "not configured"})
                continue
            try:
                provider.ensure_available()
                health = provider.health()
                if health.ok:
                    if effective_mode == "auto":
                        reason = f"auto: no cloud providers exist in 0.1.0; selected local {name} after health check"
                    else:
                        reason = f"local-only: selected {name} after health check"
                    decision = RoutingDecision(provider, name, effective_mode, reason, tried)
                    self.last_decision = decision
                    return decision
                tried.append({"provider": name, "ok": False, "detail": health.detail})
            except ProviderError as exc:
                tried.append({"provider": name, "ok": False, "detail": str(exc)})
            except Exception as exc:  # defensive: a bad provider must not crash routing
                tried.append({"provider": name, "ok": False, "detail": f"{type(exc).__name__}: {exc}"})

        details = "; ".join(f"{item['provider']}: {item['detail']}" for item in tried) or "none tried"
        raise ProviderUnavailable(
            f"No local AI provider is ready ({details}). "
            "Run YeeYeeAI/scripts/setup-local-ai.sh, then run './yyai doctor'."
        )

    def health_all(self) -> list[ProviderHealth]:
        results: list[ProviderHealth] = []
        for name in self.order:
            provider = self.providers.get(name)
            if provider is None:
                continue
            try:
                results.append(provider.health())
            except Exception as exc:  # defensive status reporting
                results.append(ProviderHealth(ok=False, detail=str(exc), provider=name))
        return results


def build_default_router(config: AppConfig) -> ModelRouter:
    llama_provider, _ = llama_provider_from_config(config)
    providers: dict[str, Provider] = {
        "llama.cpp": llama_provider,
        "ollama": OllamaProvider(
            base_url=config.ollama.base_url,
            model=config.ollama.model,
            timeout=config.ollama.request_timeout,
        ),
    }
    return ModelRouter(providers, order=("llama.cpp", "ollama"), mode=config.mode)
