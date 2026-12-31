# SPDX-License-Identifier: LicenseRef-XyldaraAI-Proprietary
"""Configuration loading for Xyldara AI 0.1.0.

Precedence: built-in defaults, JSON config file, environment variables, CLI
overrides. Secrets are read from environment variables when a provider needs
them and are never included in logs or status output.
"""
from __future__ import annotations

import json
import os
from dataclasses import dataclass, field
from pathlib import Path
from typing import Any, Mapping
from urllib.parse import urlsplit

from .errors import ConfigError

PROJECT_ROOT = Path(__file__).resolve().parent.parent
DEFAULT_LLAMA_MODEL = "qwen2.5-0.5b-instruct-q4_k_m.gguf"
DEFAULT_OLLAMA_MODEL = "qwen2.5:0.5b"
DEFAULT_CLOUD_BASE_URL = "https://api.openai.com/v1"
VALID_PROVIDERS = ("auto", "llama.cpp", "ollama", "cloud")
VALID_MODES = ("local-only", "auto", "cloud-preferred")


@dataclass
class LlamaCppConfig:
    runtime: Path
    model: Path | None
    models_dir: Path
    managed: bool = True
    host: str = "127.0.0.1"
    port: int = 18081
    context_size: int = 2048
    threads: int = 2
    startup_timeout: float = 90.0
    request_timeout: float = 120.0
    api_key_env: str = "XYLDARA_AI_LOCAL_API_KEY"

    @property
    def base_url(self) -> str:
        return f"http://{self.host}:{self.port}"


@dataclass
class OllamaConfig:
    base_url: str = "http://127.0.0.1:11434"
    model: str = DEFAULT_OLLAMA_MODEL
    request_timeout: float = 120.0


@dataclass
class CloudConfig:
    """OpenAI-compatible cloud endpoint. Disabled by default.

    Authorizing cloud use requires both ``enabled = true`` and a key in the
    environment variable named by ``api_key_env``. The key is never stored in
    config files or returned by status APIs.
    """

    enabled: bool = False
    base_url: str = DEFAULT_CLOUD_BASE_URL
    model: str = ""
    api_key_env: str = "XYLDARA_AI_CLOUD_API_KEY"
    request_timeout: float = 120.0
    max_retries: int = 2


@dataclass
class GenerationConfig:
    temperature: float = 0.25
    max_tokens: int = 384
    max_tool_rounds: int = 4
    context_chars: int = 5200
    planner_enabled: bool = True
    tools_enabled: bool = True


@dataclass
class PersonalityConfig:
    style: str = "balanced"
    humor: bool = True


@dataclass
class WebConfig:
    host: str = "127.0.0.1"
    port: int = 3000


@dataclass
class AppConfig:
    cache_dir: Path
    llama_cpp: LlamaCppConfig
    ollama: OllamaConfig = field(default_factory=OllamaConfig)
    cloud: CloudConfig = field(default_factory=CloudConfig)
    provider: str = "auto"
    mode: str = "local-only"
    generation: GenerationConfig = field(default_factory=GenerationConfig)
    personality: PersonalityConfig = field(default_factory=PersonalityConfig)
    web: WebConfig = field(default_factory=WebConfig)
    config_path: Path | None = None

    @property
    def runtime_path(self) -> Path:
        return self.llama_cpp.runtime

    def model_path(self) -> Path | None:
        """Return the configured model, or the preferred discovered GGUF."""
        configured = self.llama_cpp.model
        if configured is not None:
            return configured
        models_dir = self.llama_cpp.models_dir
        preferred = models_dir / DEFAULT_LLAMA_MODEL
        if preferred.is_file():
            return preferred
        if models_dir.is_dir():
            candidates = sorted(models_dir.glob("*.gguf"))
            if candidates:
                return candidates[0]
        return None

    def public_dict(self) -> dict[str, Any]:
        model = self.model_path()
        return {
            "cache_dir": str(self.cache_dir),
            "provider": self.provider,
            "mode": self.mode,
            "llama_cpp": {
                "runtime": str(self.llama_cpp.runtime),
                "runtime_present": self.llama_cpp.runtime.is_file(),
                "model": str(model) if model else None,
                "model_present": bool(model and model.is_file()),
                "models_dir": str(self.llama_cpp.models_dir),
                "managed": self.llama_cpp.managed,
                "base_url": self.llama_cpp.base_url,
                "context_size": self.llama_cpp.context_size,
                "threads": self.llama_cpp.threads,
            },
            "ollama": {"base_url": self.ollama.base_url, "model": self.ollama.model},
            "cloud": {
                "enabled": self.cloud.enabled,
                "base_url": self.cloud.base_url,
                "model": self.cloud.model,
                "key_env": self.cloud.api_key_env,
                "key_configured": bool(self.cloud.api_key_env and os.environ.get(self.cloud.api_key_env)),
                "request_timeout": self.cloud.request_timeout,
                "max_retries": self.cloud.max_retries,
            },
            "generation": {
                "temperature": self.generation.temperature,
                "max_tokens": self.generation.max_tokens,
                "max_tool_rounds": self.generation.max_tool_rounds,
                "context_chars": self.generation.context_chars,
                "planner_enabled": self.generation.planner_enabled,
                "tools_enabled": self.generation.tools_enabled,
            },
            "personality": {
                "style": self.personality.style,
                "humor": self.personality.humor,
            },
            "web": {"host": self.web.host, "port": self.web.port},
            "config_path": str(self.config_path) if self.config_path else None,
        }


def _read_json(path: Path) -> dict[str, Any]:
    try:
        raw = json.loads(path.read_text(encoding="utf-8"))
    except FileNotFoundError as exc:
        raise ConfigError(f"Config file not found: {path}") from exc
    except (OSError, json.JSONDecodeError) as exc:
        raise ConfigError(f"Cannot read config file {path}: {exc}") from exc
    if not isinstance(raw, dict):
        raise ConfigError(f"Config file must contain a JSON object: {path}")
    return raw


def _parse_base_url(value: str, default_port: int) -> tuple[str, int]:
    parsed = urlsplit(value if "://" in value else f"http://{value}")
    if parsed.scheme not in ("http", "https") or not parsed.hostname:
        raise ConfigError(f"Invalid provider URL: {value!r}")
    port = parsed.port or default_port
    return parsed.hostname, port


def _resolve_path(value: str | Path, base: Path) -> Path:
    path = Path(value).expanduser()
    if not path.is_absolute():
        path = base / path
    return path.resolve()


def _env_bool(value: str | None) -> bool | None:
    if value is None or value == "":
        return None
    lowered = value.strip().lower()
    if lowered in ("1", "true", "yes", "on"):
        return True
    if lowered in ("0", "false", "no", "off"):
        return False
    raise ConfigError(f"Expected a boolean value, got {value!r}")


def _env_int(env: Mapping[str, str], name: str, default: int) -> int:
    raw = env.get(name)
    if raw is None or raw == "":
        return default
    try:
        return int(raw)
    except ValueError as exc:
        raise ConfigError(f"{name} must be an integer") from exc


def _env_float(env: Mapping[str, str], name: str, default: float) -> float:
    raw = env.get(name)
    if raw is None or raw == "":
        return default
    try:
        return float(raw)
    except ValueError as exc:
        raise ConfigError(f"{name} must be a number") from exc


def _section(raw: dict[str, Any], name: str) -> dict[str, Any]:
    value = raw.get(name, {})
    if not isinstance(value, dict):
        raise ConfigError(f"Config section {name!r} must be an object")
    return value


def load_config(
    config_path: str | Path | None = None,
    env: Mapping[str, str] | None = None,
    overrides: Mapping[str, Any] | None = None,
) -> AppConfig:
    env = os.environ if env is None else env
    overrides = dict(overrides or {})

    selected = config_path or env.get("XYLDARA_AI_CONFIG")
    path: Path | None = _resolve_path(selected, Path.cwd()) if selected else None
    raw = _read_json(path) if path else {}
    base_dir = path.parent if path else PROJECT_ROOT

    cache_value = env.get("XYLDARA_AI_CACHE_DIR") or raw.get("cache_dir")
    cache_dir = _resolve_path(cache_value, base_dir) if cache_value else (PROJECT_ROOT / ".cache").resolve()

    llama_raw = _section(raw, "llama_cpp")
    ollama_raw = _section(raw, "ollama")
    cloud_raw = _section(raw, "cloud")
    gen_raw = _section(raw, "generation")
    person_raw = _section(raw, "personality")
    web_raw = _section(raw, "web")

    runtime_value = env.get("XYLDARA_AI_RUNTIME") or llama_raw.get("runtime") or (cache_dir / "llama.cpp" / "llama-server")
    runtime = _resolve_path(runtime_value, base_dir)
    models_value = env.get("XYLDARA_AI_MODELS_DIR") or llama_raw.get("models_dir") or (cache_dir / "models")
    models_dir = _resolve_path(models_value, base_dir)

    model: Path | None = None
    model_value = env.get("XYLDARA_AI_MODEL") or llama_raw.get("model")
    if model_value:
        candidate = Path(model_value).expanduser()
        if not candidate.is_absolute():
            # A bare filename looks in models_dir; a path resolves from the config file.
            candidate = (models_dir / candidate) if len(candidate.parts) == 1 else (base_dir / candidate)
        model = candidate.resolve()
    model_override = overrides.get("model")
    if model_override:
        candidate = Path(model_override).expanduser()
        model = candidate.resolve() if candidate.is_absolute() else (Path.cwd() / candidate).resolve()

    host, port = llama_raw.get("host", "127.0.0.1"), int(llama_raw.get("port", 18081))
    url_value = env.get("XYLDARA_AI_LLAMA_URL") or llama_raw.get("base_url") or overrides.get("base_url")
    if url_value:
        host, port = _parse_base_url(str(url_value), port)

    managed = bool(llama_raw.get("managed", True))
    env_managed = _env_bool(env.get("XYLDARA_AI_LLAMA_MANAGED"))
    if env_managed is not None:
        managed = env_managed
    if overrides.get("managed") is not None:
        managed = bool(overrides["managed"])

    ollama_url = env.get("XYLDARA_AI_OLLAMA_URL") or ollama_raw.get("base_url", "http://127.0.0.1:11434")
    ollama_model = env.get("XYLDARA_AI_OLLAMA_MODEL") or ollama_raw.get("model", DEFAULT_OLLAMA_MODEL)

    cloud_enabled = bool(cloud_raw.get("enabled", False))
    env_cloud_enabled = _env_bool(env.get("XYLDARA_AI_CLOUD_ENABLED"))
    if env_cloud_enabled is not None:
        cloud_enabled = env_cloud_enabled
    cloud_url = str(env.get("XYLDARA_AI_CLOUD_URL") or cloud_raw.get("base_url") or DEFAULT_CLOUD_BASE_URL).strip()
    cloud_model = str(env.get("XYLDARA_AI_CLOUD_MODEL") or cloud_raw.get("model") or "").strip()
    cloud_key_env = str(
        env.get("XYLDARA_AI_CLOUD_API_KEY_ENV")
        or cloud_raw.get("api_key_env")
        or "XYLDARA_AI_CLOUD_API_KEY"
    ).strip()
    cloud_timeout = float(
        env.get("XYLDARA_AI_CLOUD_TIMEOUT")
        if env.get("XYLDARA_AI_CLOUD_TIMEOUT")
        else cloud_raw.get("request_timeout", 120.0)
    )
    cloud_max_retries = int(
        env.get("XYLDARA_AI_CLOUD_MAX_RETRIES")
        if env.get("XYLDARA_AI_CLOUD_MAX_RETRIES")
        else cloud_raw.get("max_retries", 2)
    )

    provider = overrides.get("provider") or env.get("XYLDARA_AI_PROVIDER") or raw.get("provider", "auto")
    mode = overrides.get("mode") or env.get("XYLDARA_AI_MODE") or raw.get("mode", "local-only")

    generation = GenerationConfig(
        temperature=_env_float(
            {"XYLDARA_AI_TEMPERATURE": str(overrides.get("temperature", ""))} if overrides.get("temperature") is not None else env,
            "XYLDARA_AI_TEMPERATURE",
            float(gen_raw.get("temperature", 0.25)),
        ),
        max_tokens=_env_int(
            {"XYLDARA_AI_MAX_TOKENS": str(overrides.get("max_tokens", ""))} if overrides.get("max_tokens") is not None else env,
            "XYLDARA_AI_MAX_TOKENS",
            int(gen_raw.get("max_tokens", 384)),
        ),
        max_tool_rounds=int(gen_raw.get("max_tool_rounds", 4)),
        context_chars=int(gen_raw.get("context_chars", 5200)),
        planner_enabled=bool(gen_raw.get("planner_enabled", True)),
        tools_enabled=bool(gen_raw.get("tools_enabled", True)),
    )
    personality = PersonalityConfig(
        style=str(env.get("XYLDARA_AI_STYLE") or person_raw.get("style", "balanced")),
        humor=bool(person_raw.get("humor", True)),
    )
    web = WebConfig(
        host=str(web_raw.get("host", "127.0.0.1")),
        port=_env_int(env, "XYLDARA_AI_WEB_PORT", int(web_raw.get("port", 3000))),
    )
    if env.get("XYLDARA_AI_WEB_HOST"):
        web.host = str(env["XYLDARA_AI_WEB_HOST"])

    cfg = AppConfig(
        cache_dir=cache_dir,
        llama_cpp=LlamaCppConfig(
            runtime=runtime,
            model=model,
            models_dir=models_dir,
            managed=managed,
            host=str(host),
            port=int(port),
            context_size=int(llama_raw.get("context_size", 2048)),
            threads=int(llama_raw.get("threads", 2)),
            startup_timeout=float(llama_raw.get("startup_timeout", 90.0)),
            request_timeout=float(llama_raw.get("request_timeout", 120.0)),
            api_key_env=str(llama_raw.get("api_key_env", "XYLDARA_AI_LOCAL_API_KEY")),
        ),
        ollama=OllamaConfig(
            base_url=str(ollama_url),
            model=str(ollama_model),
            request_timeout=float(ollama_raw.get("request_timeout", 120.0)),
        ),
        cloud=CloudConfig(
            enabled=cloud_enabled,
            base_url=cloud_url,
            model=cloud_model,
            api_key_env=cloud_key_env,
            request_timeout=cloud_timeout,
            max_retries=cloud_max_retries,
        ),
        provider=str(provider),
        mode=str(mode),
        generation=generation,
        personality=personality,
        web=web,
        config_path=path,
    )
    validate_config(cfg)
    return cfg


def validate_config(cfg: AppConfig) -> None:
    if cfg.provider not in VALID_PROVIDERS:
        raise ConfigError(f"provider must be one of {VALID_PROVIDERS}, got {cfg.provider!r}")
    if cfg.mode not in VALID_MODES:
        raise ConfigError(f"mode must be one of {VALID_MODES}, got {cfg.mode!r}")
    if not cfg.cloud.api_key_env or any(ch.isspace() for ch in cfg.cloud.api_key_env):
        raise ConfigError("cloud.api_key_env must be a valid environment variable name")
    parsed_cloud = urlsplit(cfg.cloud.base_url)
    if parsed_cloud.scheme not in ("http", "https") or not parsed_cloud.hostname:
        raise ConfigError("cloud.base_url must be an http(s) URL")
    if parsed_cloud.username or parsed_cloud.password:
        raise ConfigError("cloud.base_url must not contain credentials; use cloud.api_key_env")
    if cfg.cloud.request_timeout <= 0:
        raise ConfigError("cloud.request_timeout must be positive")
    if not (0 <= cfg.cloud.max_retries <= 5):
        raise ConfigError("cloud.max_retries must be between 0 and 5")
    if cfg.cloud.enabled and not cfg.cloud.model:
        raise ConfigError("cloud.enabled requires cloud.model")
    if cfg.mode == "cloud-preferred" and not cfg.cloud.enabled:
        raise ConfigError(
            "mode 'cloud-preferred' requires cloud.enabled=true, a cloud.model, and an API key in cloud.api_key_env"
        )
    if cfg.provider == "cloud" and not cfg.cloud.enabled:
        raise ConfigError("provider 'cloud' requires cloud.enabled=true")
    if cfg.provider == "cloud" and cfg.mode == "local-only":
        raise ConfigError("provider 'cloud' cannot be used with mode 'local-only'")
    if not (1 <= cfg.llama_cpp.port <= 65535):
        raise ConfigError("llama.cpp port must be between 1 and 65535")
    if not (1 <= cfg.web.port <= 65535):
        raise ConfigError("web port must be between 1 and 65535")
    if cfg.llama_cpp.context_size < 256:
        raise ConfigError("llama.cpp context_size must be at least 256")
    if cfg.llama_cpp.threads < 1:
        raise ConfigError("llama.cpp threads must be at least 1")
    if cfg.llama_cpp.startup_timeout <= 0 or cfg.llama_cpp.request_timeout <= 0:
        raise ConfigError("provider timeouts must be positive")
    if cfg.ollama.request_timeout <= 0:
        raise ConfigError("ollama.request_timeout must be positive")
    if not (0.0 <= cfg.generation.temperature <= 2.0):
        raise ConfigError("temperature must be between 0.0 and 2.0")
    if cfg.generation.max_tokens < 1:
        raise ConfigError("max_tokens must be positive")
    if cfg.generation.max_tool_rounds < 0:
        raise ConfigError("max_tool_rounds cannot be negative")
    if cfg.generation.context_chars < 500:
        raise ConfigError("context_chars must be at least 500")
    if cfg.personality.style not in ("balanced", "concise", "technical", "friendly"):
        raise ConfigError("personality.style must be balanced, concise, technical, or friendly")
