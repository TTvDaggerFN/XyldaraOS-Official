# SPDX-License-Identifier: LicenseRef-XyldaraAI-Proprietary
"""Mode-aware model routing for local and authorized cloud providers.

Modes:
- ``local-only``: try local providers only. Cloud is never contacted.
- ``auto``: prefer local providers; use an enabled, configured cloud provider
  only when no local provider is ready.
- ``cloud-preferred``: try an enabled cloud provider first, then fall back to
  local providers.

This milestone routes on availability and explicit user configuration. It does
not score task complexity, cost, or per-document privacy classification yet.
"""
from __future__ import annotations

from dataclasses import dataclass, field
from typing import Any

from ..config import AppConfig, VALID_MODES
from ..errors import ConfigError, ProviderError, ProviderUnavailable
from ..types import ProviderHealth
from .base import Provider
from .cloud import cloud_provider_from_config
from .llama_cpp import LlamaCppProvider, llama_provider_from_config
from .ollama import OllamaProvider

LOCAL_PROVIDERS = ("llama.cpp", "ollama")
CLOUD_PROVIDERS = ("cloud",)
PROVIDER_ORDER = ("llama.cpp", "ollama", "cloud")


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
        order: tuple[str, ...] = PROVIDER_ORDER,
        mode: str = "local-only",
    ) -> None:
        self.providers = dict(providers)
        self.order = tuple(order)
        self.mode = mode
        self.last_decision: RoutingDecision | None = None

    @staticmethod
    def _is_cloud(name: str) -> bool:
        return name in CLOUD_PROVIDERS

    def _candidates(self, preferred: str, mode: str) -> list[str]:
        if preferred != "auto":
            if self._is_cloud(preferred) and mode == "local-only":
                raise ProviderUnavailable(
                    "The cloud provider is disabled in local-only mode. Use mode 'auto' or "
                    "'cloud-preferred' with cloud.enabled=true after authorizing cloud use."
                )
            return [preferred]
        local = [name for name in self.order if name in self.providers and not self._is_cloud(name)]
        cloud = [name for name in self.order if name in self.providers and self._is_cloud(name)]
        if mode == "local-only":
            return local
        if mode == "auto":
            return local + cloud
        if mode == "cloud-preferred":
            return cloud + local
        raise ConfigError(f"Unknown routing mode: {mode!r}")

    def _reason(self, mode: str, preferred: str, name: str) -> str:
        is_cloud = self._is_cloud(name)
        if mode == "local-only":
            return f"local-only: selected {name} after health check"
        if mode == "auto":
            if is_cloud:
                return "auto: local providers unavailable; selected cloud after authorization and health check"
            if preferred != "auto":
                return f"auto: selected explicit provider {name} after health check"
            return f"auto: selected local {name} after health check"
        # cloud-preferred
        if is_cloud:
            return "cloud-preferred: selected cloud after authorization and health check"
        return f"cloud-preferred: cloud unavailable; fell back to local {name} after health check"

    def select(self, preferred: str = "auto", mode: str | None = None) -> RoutingDecision:
        effective_mode = mode or self.mode
        if effective_mode not in VALID_MODES:
            raise ConfigError(f"Unknown routing mode: {effective_mode!r}")
        names = self._candidates(preferred, effective_mode)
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
                    reason = self._reason(effective_mode, preferred, name)
                    decision = RoutingDecision(provider, name, effective_mode, reason, tried)
                    self.last_decision = decision
                    return decision
                tried.append({"provider": name, "ok": False, "detail": health.detail})
            except ProviderError as exc:
                tried.append({"provider": name, "ok": False, "detail": str(exc)})
            except Exception as exc:  # defensive: a bad provider must not crash routing
                tried.append({"provider": name, "ok": False, "detail": f"{type(exc).__name__}: {exc}"})

        details = "; ".join(f"{item['provider']}: {item['detail']}" for item in tried) or "none tried"
        tried_cloud = any(self._is_cloud(name) for name in names)
        if effective_mode == "local-only" or not tried_cloud:
            raise ProviderUnavailable(
                f"No local AI provider is ready ({details}). "
                "Run XyldaraAI/scripts/setup-local-ai.sh, then run './xyai doctor'."
            )
        raise ProviderUnavailable(
            f"No AI provider is ready ({details}). "
            "Run XyldaraAI/scripts/setup-local-ai.sh or check cloud configuration, then run './xyai doctor'."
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
    if config.cloud.enabled:
        providers["cloud"] = cloud_provider_from_config(config)
    return ModelRouter(providers, order=PROVIDER_ORDER, mode=config.mode)
