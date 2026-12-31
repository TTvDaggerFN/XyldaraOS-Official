# SPDX-License-Identifier: LicenseRef-XyldaraAI-Proprietary
"""Command-line interface for Xyldara AI (xyai)."""
from __future__ import annotations

import argparse
import json
import os
import stat
import sys
import time
from collections.abc import Iterable
from pathlib import Path
from typing import Any

from . import COPYRIGHT, PRODUCT_NAME, __version__, banner, identity_line
from .config import AppConfig, load_config
from .conversation import Conversation
from .engine import Engine, create_engine
from .errors import ConfigError, XyldaraAIError
from .providers.discovery import find_local_models
from .providers.router import build_default_router
from .reasoning.verifier import verify_response
from .types import ChatMessage, EngineEvent


class Style:
    def __init__(self, enabled: bool):
        self.enabled = enabled

    def _wrap(self, code: str, text: str) -> str:
        return f"\033[{code}m{text}\033[0m" if self.enabled else text

    def dim(self, text: str) -> str:
        return self._wrap("2", text)

    def bold(self, text: str) -> str:
        return self._wrap("1", text)

    def red(self, text: str) -> str:
        return self._wrap("31", text)

    def green(self, text: str) -> str:
        return self._wrap("32", text)

    def gold(self, text: str) -> str:
        return self._wrap("33", text)


def _use_color(stream: Any = None) -> bool:
    stream = stream or sys.stdout
    return bool(getattr(stream, "isatty", lambda: False)()) and not os.environ.get("NO_COLOR")


def make_cli_approval(style: Style | None = None):
    style = style or Style(_use_color())

    def approve(request: dict[str, Any]) -> bool:
        if not sys.stdin.isatty():
            return False
        print()
        print(style.gold("Xyldara AI requests permission"))
        print(f"  Tool: {request.get('tool')} ({request.get('permission')})")
        print(f"  Purpose: {request.get('description')}")
        print(f"  Arguments: {json.dumps(request.get('arguments', {}), ensure_ascii=False)}")
        if request.get("destructive"):
            print(style.red("  WARNING: this action can destroy data."))
        try:
            answer = input("  Allow this tool call? [y/N] ").strip().lower()
        except (EOFError, KeyboardInterrupt):
            return False
        return answer in ("y", "yes")

    return approve


def print_plan(plan: dict[str, Any], style: Style) -> None:
    source = plan.get("source", "heuristic")
    print(style.dim(f"Plan ({source}): {plan.get('goal', '')}"))
    for index, step in enumerate(plan.get("steps", []), start=1):
        tool = step.get("tool")
        marker = f" [tool: {tool}]" if tool else " (advisory)"
        print(style.dim(f"  {index}. {step.get('title', '')}{marker}"))


def render_events(events: Iterable[EngineEvent], style: Style, *, footer: bool = True) -> tuple[str, str | None, dict[str, Any] | None]:
    """Print a live engine event stream. Returns (text, error, done_data)."""
    wrote_any = False
    ended_with_newline = True
    done_data: dict[str, Any] | None = None
    error: str | None = None
    for event in events:
        if event.type == "plan":
            plan = event.data.get("plan") or {}
            print()
            print_plan(plan, style)
        elif event.type == "tool_call":
            args = json.dumps(event.data.get("arguments", {}), ensure_ascii=False)
            print(style.dim(f"  -> {event.data.get('tool')}({args[:160]})"))
        elif event.type == "tool_result":
            mark = "ok" if event.data.get("ok") else "failed"
            detail = event.data.get("error") or ""
            if not detail and event.data.get("ok"):
                detail = str(event.data.get("content", ""))[:100].replace("\n", " ")
            print(style.dim(f"  <- {event.data.get('tool')}: {mark} {detail}").rstrip())
        elif event.type == "delta":
            chunk = str(event.data.get("text") or "")
            if chunk:
                sys.stdout.write(chunk)
                sys.stdout.flush()
                wrote_any = True
                ended_with_newline = chunk.endswith("\n")
        elif event.type == "done":
            done_data = event.data
            if wrote_any and not ended_with_newline:
                print()
                ended_with_newline = True
            if footer:
                usage = event.data.get("usage") or {}
                tokens = usage.get("total_tokens")
                token_text = f"{tokens} tokens · " if tokens else ""
                print(
                    style.dim(
                        f"[Xyldara AI {__version__} · {event.data.get('provider')} · "
                        f"{event.data.get('model')} · {token_text}{event.data.get('duration_ms', 0)} ms · "
                        f"{event.data.get('task_id')}]"
                    )
                )
        elif event.type == "error":
            if wrote_any and not ended_with_newline:
                print()
                ended_with_newline = True
            error = str(event.data.get("message") or "error")
            if event.data.get("code") == "cancelled":
                print(style.gold("Stopped."))
            else:
                print(style.red(f"Xyldara AI error: {error}"))
    if wrote_any and not ended_with_newline:
        print()
    return (done_data or {}).get("text", ""), error, done_data


# ---------------------------------------------------------------------- commands
def cmd_version() -> int:
    print(identity_line())
    print(f"{COPYRIGHT}")
    print("YOUR SYSTEM. YOUR AI. YOUR RULES.")
    return 0


def cmd_ask(args: argparse.Namespace, config: AppConfig) -> int:
    prompt = " ".join(args.text).strip()
    if not prompt:
        if not sys.stdin.isatty():
            prompt = sys.stdin.read().strip()
        if not prompt:
            print("xyai: no prompt given. Example: xyai ask \"What time is it in UTC?\"", file=sys.stderr)
            return 2
    style = Style(_use_color() and not args.json)
    try:
        engine = create_engine(config, approval_callback=make_cli_approval(style))
    except XyldaraAIError as exc:
        print(f"xyai: {exc}", file=sys.stderr)
        return 1
    if args.json:
        events = list(engine.stream_turn(prompt))
        done = next((e.data for e in events if e.type == "done"), None)
        error = next((e.data.get("message") for e in events if e.type == "error"), None)
        out = {
            "ok": error is None,
            "text": (done or {}).get("text", ""),
            "error": error,
            "task_id": (done or {}).get("task_id"),
            "meta": done,
            "events": [e.to_dict() for e in events],
        }
        print(json.dumps(out, indent=2, ensure_ascii=False))
        return 0 if error is None else 1
    _, error, _ = render_events(engine.stream_turn(prompt), style)
    return 0 if error is None else 1


def cmd_chat(config: AppConfig) -> int:
    style = Style(_use_color())
    try:
        engine = create_engine(config, approval_callback=make_cli_approval(style))
    except XyldaraAIError as exc:
        print(f"xyai: {exc}", file=sys.stderr)
        return 1
    print(banner())
    status = engine.status()
    print(style.dim(f"Provider: {status['provider']} · Model: {status['model']} · Mode: {config.mode}"))
    print(style.dim("Type /help for commands. /quit exits.\n"))
    while True:
        try:
            line = input(style.bold("you> "))
        except EOFError:
            print()
            return 0
        except KeyboardInterrupt:
            print("\nUse /quit to exit.")
            continue
        text = line.strip()
        if not text:
            continue
        if text.startswith("/"):
            if _chat_command(engine, text, style):
                return 0
            continue
        print(style.gold("XYAI> "), end="", flush=True)
        events = engine.stream_turn(text)
        try:
            render_events(events, style)
        except KeyboardInterrupt:
            engine.cancel_current()
            try:
                events.close()
            except Exception:
                pass
            print("\n" + style.gold("Stopped."))
        print()


def _chat_command(engine: Engine, text: str, style: Style) -> bool:
    parts = text.split(maxsplit=1)
    command = parts[0].lower()
    argument = parts[1].strip() if len(parts) > 1 else ""
    if command in ("/quit", "/exit"):
        return True
    if command == "/help":
        print(
            "/help           show commands\n"
            "/new            start a new session\n"
            "/status         show engine status\n"
            "/tools          list bundled tools and permissions\n"
            "/tasks          show recent task records\n"
            "/save <file>    export this session to JSON\n"
            "/load <file>    load a session JSON file\n"
            "/quit           exit"
        )
    elif command == "/new":
        engine.conversation.clear()
        print("Started a new session.")
    elif command == "/status":
        st = engine.status()
        print(f"session: {st['session_id']} · messages: {st['message_count']} · provider: {st['provider']} · model: {st['model']}")
        for task in st["recent_tasks"]:
            print(f"  {task['id']} [{task['state']}] {task['goal'][:80]}")
    elif command == "/tools":
        for name in engine.registry.names():
            tool = engine.registry.get(name)
            assert tool is not None
            approval = "needs approval" if (tool.requires_approval or tool.destructive) else f"auto ({tool.permission})"
            print(f"  {name:20s} {approval:24s} {tool.description}")
    elif command == "/tasks":
        for task in engine.task_tracker.recent(5):
            print(f"{task.id} [{task.state}] {task.goal}")
            for step in task.steps:
                print(f"    {step.id}. {step.title} [{step.state}] {step.tool or 'advisory'}")
    elif command == "/save":
        if not argument:
            print("Usage: /save <file>")
        else:
            path = engine.conversation.save_json(argument)
            print(f"Session saved to {path}")
    elif command == "/load":
        if not argument:
            print("Usage: /load <file>")
        else:
            try:
                engine.conversation = Conversation.load_json(
                    argument, max_context_chars=engine.config.generation.context_chars
                )
                print(f"Loaded session {engine.conversation.session_id} ({len(engine.conversation.visible_turns())} turns).")
            except (OSError, ValueError, json.JSONDecodeError) as exc:
                print(f"Could not load session: {exc}")
    else:
        print(f"Unknown command: {command}. Type /help.")
    return False


def cmd_doctor(config: AppConfig) -> int:
    style = Style(_use_color())
    passed = 0
    failed = 0

    def check(name: str, ok: bool, detail: str = "") -> bool:
        nonlocal passed, failed
        mark = style.green("PASS") if ok else style.red("FAIL")
        print(f"[{mark}] {name}" + (f" — {detail}" if detail else ""))
        if ok:
            passed += 1
        else:
            failed += 1
        return ok

    print(f"Xyldara AI {__version__} doctor")
    check("Python 3.10 or newer", sys.version_info >= (3, 10), f"Python {sys.version.split()[0]}")
    print(f"[{style.green('PASS')}] Branding and version — {identity_line()}")
    passed += 1
    print(f"[{style.green('PASS')}] Configuration — provider={config.provider}, mode={config.mode}, cache={config.cache_dir}")
    passed += 1
    if config.cloud.enabled:
        cloud_key_ok = bool(config.cloud.api_key_env and os.environ.get(config.cloud.api_key_env))
        check(
            "Cloud authorization",
            cloud_key_ok,
            f"enabled — endpoint={config.cloud.base_url}, model={config.cloud.model}, "
            f"key env {config.cloud.api_key_env} {'is set' if cloud_key_ok else 'is NOT set'}",
        )
    else:
        check("Cloud authorization", True, "cloud disabled (local-only privacy default)")

    router = build_default_router(config)
    llama_provider = router.providers.get("llama.cpp")
    manager = getattr(llama_provider, "manager", None)

    if config.provider in ("auto", "llama.cpp") and config.mode != "cloud-preferred":
        runtime_ok = config.runtime_path.is_file() and os.access(config.runtime_path, os.X_OK)
        version_text = manager.runtime_version() if (runtime_ok and manager is not None) else None
        check(
            "llama.cpp runtime",
            runtime_ok,
            version_text or str(config.runtime_path),
        )
        model = config.model_path()
        model_ok = bool(model and model.is_file() and model.stat().st_size > 0)
        if model_ok and model is not None:
            size_mb = model.stat().st_size // (1024 * 1024)
            check("Local GGUF model", True, f"{model.name} ({size_mb} MiB)")
        else:
            check("Local GGUF model", False, f"missing in {config.llama_cpp.models_dir}")

    decision = None
    try:
        decision = router.select(preferred=config.provider, mode=config.mode)
        check("Provider selection", True, f"{decision.name} — {decision.reason}")
    except XyldaraAIError as exc:
        check("Provider selection", False, str(exc))

    if decision is not None:
        try:
            models = decision.provider.list_models()
            check("Model listing", bool(models), f"{len(models)} model(s) reported")
        except XyldaraAIError as exc:
            check("Model listing", False, str(exc))
        try:
            started = time.perf_counter()
            reply = decision.provider.chat(
                [ChatMessage(role="user", content="Reply with the single word OK.")],
                tools=None,
                temperature=0.0,
                max_tokens=8,
                timeout=60.0,
            )
            elapsed = (time.perf_counter() - started) * 1000.0
            verified = verify_response(reply.text)
            live_label = "Live cloud inference" if decision.name == "cloud" else "Live local inference"
            check(
                live_label,
                verified.ok,
                f"{decision.name} — {elapsed:.0f} ms, model={reply.model}, reply={verified.text[:60]!r}",
            )
        except XyldaraAIError as exc:
            check("Live inference", False, str(exc))

    static_dir = Path(__file__).resolve().parent / "web" / "static"
    check("Local web interface assets", (static_dir / "index.html").is_file(), str(static_dir))
    print(f"\n{passed} passed, {failed} failed")
    return 1 if failed else 0


def cmd_models(config: AppConfig) -> int:
    style = Style(_use_color())
    router = build_default_router(config)
    decision = None
    try:
        decision = router.select(preferred=config.provider, mode=config.mode)
    except XyldaraAIError as exc:
        print(style.dim(f"Provider note: {exc}"))
    provider = decision.provider if decision is not None else None
    models = find_local_models(config, provider)
    active_model = config.model_path()
    active_path = str(active_model) if active_model else None
    active_cloud_model = decision.provider.model if (decision is not None and decision.name == "cloud") else None
    print(f"Active provider: {decision.name if decision else '(none ready)'}")
    print(f"Active model: {(active_cloud_model + ' (cloud)') if active_cloud_model else (active_path or '(not set)')}")
    print(f"Models directory: {config.llama_cpp.models_dir}")
    if not models:
        print("No local models found. Run XyldaraAI/scripts/setup-local-ai.sh.")
        return 1
    print()
    print(f"{'':2} {'NAME':44} {'SIZE':>8}  {'QUANT':10} {'SOURCE':12} PATH")
    for item in models:
        is_active = bool(item.path and active_path and str(Path(item.path)) == active_path)
        if not is_active and active_cloud_model:
            is_active = item.source == "cloud" and item.id == active_cloud_model
        elif not is_active and decision is not None and item.source == decision.name:
            is_active = True
        size = f"{item.size_bytes / (1024 * 1024):.0f} MiB" if item.size_bytes else "-"
        print(
            f"{'*' if is_active else ' '} {item.name[:44]:44} {size:>8}  "
            f"{(item.quantization or '-')[:10]:10} {item.source[:12]:12} {item.path or item.id}"
        )
    return 0


def cmd_web(args: argparse.Namespace, config: AppConfig) -> int:
    if getattr(args, "host", None):
        config.web.host = args.host
    if getattr(args, "port", None) is not None:
        config.web.port = args.port
    from .web.server import run_web

    return run_web(config)


def cmd_os(args: argparse.Namespace, config: AppConfig) -> int:
    """XYLDARA OS integration preview: read-only OS facts and offline answers."""
    from .os_integration import format_status_text, integration_status, os_ask

    sub = getattr(args, "os_command", None)
    if sub == "status":
        status = integration_status(config)
        if args.json:
            print(json.dumps(status, indent=2, ensure_ascii=False))
        else:
            print(format_status_text(status))
        return 0
    if sub == "ask":
        prompt = " ".join(args.text).strip()
        if not prompt:
            if not sys.stdin.isatty():
                prompt = sys.stdin.read().strip()
            if not prompt:
                print('xyai: no prompt given. Example: xyai os ask "System info"', file=sys.stderr)
                return 2
        try:
            result = os_ask(prompt, config=config)
        except ValueError as exc:
            print(f"xyai: {exc}", file=sys.stderr)
            return 2
        if args.json:
            print(json.dumps(result, indent=2, ensure_ascii=False))
        else:
            print(f"XYLDARA_AI_ANSWER route={result['route']} kind={result['kind']} tool={result['tool'] or 'none'}")
            print(result["text"])
        return 0 if result.get("ok") else 3
    print("xyai: usage: xyai os {status,ask} ...", file=sys.stderr)
    return 2


# ---------------------------------------------------------------------- parser
def build_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(
        prog="xyai",
        description="Xyldara AI 0.2.0 — local and opt-in cloud AI core for XYLDARA OS. Developed by YeeYeeDevelopment.",
    )
    parser.add_argument("--config", help="Path to a Xyldara AI JSON config file")
    parser.add_argument("--provider", choices=("auto", "llama.cpp", "ollama", "cloud"), help="Inference provider")
    parser.add_argument(
        "--mode",
        choices=("local-only", "auto", "cloud-preferred"),
        help="Routing mode (cloud-preferred needs cloud.enabled=true)",
    )
    parser.add_argument("--model", help="Path to a local GGUF model")
    parser.add_argument("--base-url", help="Override the llama.cpp server URL")
    parser.add_argument("--no-managed-server", action="store_true", help="Never start llama-server automatically")
    parser.add_argument("--max-tokens", type=int, help="Maximum tokens per model reply")
    parser.add_argument("--temperature", type=float, help="Sampling temperature (0.0 to 2.0)")

    sub = parser.add_subparsers(dest="command")
    sub.add_parser("chat", help="Interactive local chat")
    ask = sub.add_parser("ask", help="Ask one question and exit")
    ask.add_argument("text", nargs="*", help="Prompt text; reads stdin when omitted")
    ask.add_argument("--json", action="store_true", help="Print events and result as JSON")
    sub.add_parser("doctor", help="Check runtime, model, provider, and live local inference")
    sub.add_parser("models", help="List local GGUF models and provider models")
    web = sub.add_parser("web", help="Run the local Xyldara AI web interface")
    web.add_argument("--host", help="Bind address (default 127.0.0.1)")
    web.add_argument("--port", type=int, help="Port (default 3000)")
    os_parser = sub.add_parser("os", help="XYLDARA OS integration: read-only OS facts and offline answers")
    os_sub = os_parser.add_subparsers(dest="os_command")
    os_status = os_sub.add_parser("status", help="Show read-only OS facts and assistant status")
    os_status.add_argument("--json", action="store_true", help="Print JSON")
    os_ask = os_sub.add_parser("ask", help="Ask a question (offline answers first; local model when installed)")
    os_ask.add_argument("--json", action="store_true", help="Print JSON")
    os_ask.add_argument("text", nargs="*", help="Prompt text; reads stdin when omitted")
    sub.add_parser("version", help="Show version and developer identity")
    return parser


def main(argv: list[str] | None = None) -> int:
    parser = build_parser()
    args = parser.parse_args(argv)
    if args.command is None:
        parser.print_help()
        return 0
    if args.command == "version":
        return cmd_version()

    overrides: dict[str, Any] = {}
    if args.provider:
        overrides["provider"] = args.provider
    if args.mode:
        overrides["mode"] = args.mode
    if args.model:
        overrides["model"] = args.model
    if args.base_url:
        overrides["base_url"] = args.base_url
    if args.no_managed_server:
        overrides["managed"] = False
    if args.max_tokens is not None:
        overrides["max_tokens"] = args.max_tokens
    if args.temperature is not None:
        overrides["temperature"] = args.temperature

    try:
        config = load_config(args.config, overrides=overrides)
    except ConfigError as exc:
        print(f"xyai: configuration error: {exc}", file=sys.stderr)
        return 2

    if args.command == "ask":
        return cmd_ask(args, config)
    if args.command == "chat":
        return cmd_chat(config)
    if args.command == "doctor":
        return cmd_doctor(config)
    if args.command == "models":
        return cmd_models(config)
    if args.command == "web":
        return cmd_web(args, config)
    if args.command == "os":
        return cmd_os(args, config)
    parser.print_help()
    return 2


if __name__ == "__main__":
    raise SystemExit(main())
