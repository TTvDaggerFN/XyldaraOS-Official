# SPDX-License-Identifier: LicenseRef-XyldaraAI-Proprietary
"""Xyldara AI core engine: context, planning, tool calls, verification, tasks."""
from __future__ import annotations

import json
import os
import threading
import time
from collections.abc import Callable, Iterator
from dataclasses import dataclass, field
from datetime import datetime
from typing import Any

from . import PRODUCT_ABBREVIATION, PRODUCT_NAME, __version__
from .config import AppConfig
from .conversation import Conversation
from .errors import (
    ProviderError,
    ProviderUnavailable,
    TaskCancelled,
    VerificationError,
    XyldaraAIError,
)
from .orchestration.planner import Planner, TaskPlan
from .orchestration.task import TaskTracker
from .prompts import build_system_prompt
from .providers.base import Provider, ToolCallAccumulator
from .providers.router import ModelRouter, build_default_router
from .reasoning.nlu import capability_limit_reply, classify_intent
from .reasoning.verifier import verify_response
from .tools.builtin import make_default_registry
from .tools.registry import PermissionManager, ToolRegistry
from .types import ChatMessage, EngineEvent, ToolCall, ToolExecution, Usage


@dataclass
class TurnResult:
    text: str = ""
    events: list[EngineEvent] = field(default_factory=list)
    task_id: str | None = None
    ok: bool = False
    error: str | None = None


def _truncate(text: str, limit: int) -> str:
    text = str(text)
    if len(text) <= limit:
        return text
    return text[: max(0, limit - 12)] + "…[truncated]"


class Engine:
    def __init__(
        self,
        provider: Provider,
        config: AppConfig,
        *,
        provider_name: str | None = None,
        conversation: Conversation | None = None,
        registry: ToolRegistry | None = None,
        permissions: PermissionManager | None = None,
        tracker: TaskTracker | None = None,
        approval_callback: Callable[[dict[str, Any]], bool] | None = None,
        router: ModelRouter | None = None,
        clock: Callable[[], str] | None = None,
    ) -> None:
        self.provider = provider
        self.config = config
        self.provider_name = provider_name or getattr(provider, "name", "provider")
        self.conversation = conversation or Conversation(max_context_chars=config.generation.context_chars)
        self.registry = registry or make_default_registry()
        self.permissions = permissions or PermissionManager()
        self.task_tracker = tracker or TaskTracker()
        self.approval_callback = approval_callback
        self.router = router
        self.planner = Planner(provider)
        self.clock = clock
        self._turn_lock = threading.Lock()
        self.last_model_used: str | None = None
        self.last_context_info: dict[str, Any] = {}

    # ------------------------------------------------------------------ helpers
    def _now(self) -> str:
        if self.clock is not None:
            return str(self.clock())
        return datetime.now().astimezone().strftime("%Y-%m-%d %H:%M %Z")

    def _secrets(self) -> list[str]:
        names = [
            self.config.llama_cpp.api_key_env,
            self.config.cloud.api_key_env,
            "XYLDARA_AI_API_KEY",
        ]
        values: list[str] = []
        for name in names:
            if name and os.environ.get(name):
                values.append(os.environ[name])
        provider_key = getattr(self.provider, "api_key", None)
        if provider_key:
            values.append(str(provider_key))
        return values

    def _redact(self, text: str) -> str:
        for secret in self._secrets():
            if secret and len(secret) >= 6:
                text = text.replace(secret, "[REDACTED]")
        return text

    def _model_label(self) -> str:
        if self.last_model_used:
            return self.last_model_used
        if self.provider_name == "cloud":
            provider_model = getattr(self.provider, "model", None)
            if provider_model:
                return str(provider_model)
        model_path = self.config.model_path()
        if model_path is not None:
            return model_path.name
        return getattr(self.provider, "model", None) or self.provider_name

    def cancel_current(self) -> str | None:
        return self.task_tracker.cancel_active()

    def status(self) -> dict[str, Any]:
        return {
            "product": PRODUCT_NAME,
            "abbreviation": PRODUCT_ABBREVIATION,
            "version": __version__,
            "provider": self.provider_name,
            "model": self._model_label(),
            "session_id": self.conversation.session_id,
            "message_count": len(self.conversation.messages),
            "active_task_id": self.task_tracker.active_id,
            "tools": self.registry.names(),
            "recent_tasks": [task.to_dict() for task in self.task_tracker.recent(5)],
            "last_context": self.last_context_info,
        }

    # ------------------------------------------------------------------ planning
    def _run_plan_steps(
        self, task_id: str, plan: TaskPlan
    ) -> tuple[list[EngineEvent], str]:
        events: list[EngineEvent] = []
        results: list[str] = []
        for index, step in enumerate(plan.steps):
            if self.task_tracker.is_cancelled(task_id):
                raise TaskCancelled("task cancelled during planning")
            if not step.tool:
                self.task_tracker.set_step_state(task_id, index, "skipped", "advisory step only")
                continue
            self.task_tracker.set_step_state(task_id, index, "running")
            events.append(
                EngineEvent(
                    "tool_call",
                    {
                        "task_id": task_id,
                        "phase": "plan",
                        "step": index + 1,
                        "tool": step.tool,
                        "arguments": step.arguments,
                    },
                )
            )
            execution = self.registry.execute(
                step.tool,
                step.arguments,
                self.permissions,
                self.approval_callback,
            )
            state = "done" if execution.ok else "failed"
            summary = execution.content if execution.ok else (execution.error or "tool failed")
            self.task_tracker.set_step_state(task_id, index, state, _truncate(summary, 300))
            events.append(
                EngineEvent(
                    "tool_result",
                    {
                        "task_id": task_id,
                        "phase": "plan",
                        "step": index + 1,
                        "tool": step.tool,
                        "ok": execution.ok,
                        "permission": execution.permission,
                        "content": _truncate(execution.content, 600),
                        "error": execution.error,
                        "duration_ms": round(execution.duration_ms, 2),
                    },
                )
            )
            if execution.ok:
                results.append(f"- {step.title} [{step.tool}]: {_truncate(execution.content, 1200)}")
            else:
                results.append(
                    f"- {step.title} [{step.tool}] did not run: {execution.error or 'tool error'}"
                )
        context = ""
        if results:
            context = "Plan tool results:\n" + "\n".join(results)
        return events, context

    # ------------------------------------------------------------------ streaming
    def stream_turn(self, user_text: str) -> Iterator[EngineEvent]:
        with self._turn_lock:
            yield from self._stream_turn_locked(user_text)

    def _stream_turn_locked(self, user_text: str) -> Iterator[EngineEvent]:
        started = time.perf_counter()
        text = (user_text or "").strip()
        task = None
        try:
            if not text:
                raise ValueError("Message is empty.")
            if len(text) > 8000:
                raise ValueError("Message is too long (maximum 8000 characters).")
            intent = classify_intent(text)
            task = self.task_tracker.create(goal=text[:140], meta={"intent": intent.intent})
            self.task_tracker.start(task.id)
            yield EngineEvent(
                "turn_start",
                {
                    "task_id": task.id,
                    "session_id": self.conversation.session_id,
                    "intent": intent.to_dict(),
                    "provider": self.provider_name,
                    "model": self._model_label(),
                },
            )
            self.conversation.add_user(text)

            # Honest capability guard: never let a small model promise computer
            # control or driver installation that the product does not have.
            guarded = capability_limit_reply(text)
            if guarded is not None:
                yield EngineEvent("delta", {"text": guarded})
                guard_check = verify_response(guarded, forbidden_secrets=self._secrets())
                if not guard_check.ok:
                    raise VerificationError(
                        "response failed verification: " + "; ".join(guard_check.issues)
                    )
                final_text = guard_check.text
                self.conversation.add_assistant(final_text)
                self.task_tracker.complete(task.id, _truncate(final_text, 800))
                yield EngineEvent("verification", {"ok": True, "issues": []})
                yield EngineEvent(
                    "done",
                    {
                        "task_id": task.id,
                        "session_id": self.conversation.session_id,
                        "text": final_text,
                        "model": self._model_label(),
                        "provider": self.provider_name,
                        "usage": Usage().to_dict(),
                        "intent": intent.to_dict(),
                        "plan": None,
                        "tools_used": [],
                        "context": {},
                        "duration_ms": round((time.perf_counter() - started) * 1000.0, 1),
                    },
                )
                return

            plan: TaskPlan | None = None
            plan_context = ""
            if intent.requires_plan and self.config.generation.planner_enabled:
                plan = self.planner.plan(
                    text,
                    available_tools=self.registry.names(),
                    use_model=True,
                )
                self.task_tracker.set_plan(task.id, [step.to_dict() for step in plan.steps])
                yield EngineEvent(
                    "plan",
                    {"task_id": task.id, "plan": plan.to_dict()},
                )
                plan_events, plan_context = self._run_plan_steps(task.id, plan)
                for event in plan_events:
                    yield event
                if self.task_tracker.is_cancelled(task.id):
                    raise TaskCancelled("task cancelled after planning")

            system_prompt = build_system_prompt(
                self.config.personality,
                current_time=self._now(),
                plan_context=plan_context,
            )
            in_flight: list[ChatMessage] = []
            tools = self.registry.specs() if self.config.generation.tools_enabled else None
            max_rounds = max(0, self.config.generation.max_tool_rounds)
            final_text = ""
            usage: Usage = Usage()
            model_used = self._model_label()
            tools_used: list[str] = []
            context_info: dict[str, Any] = {}
            secrets = self._secrets()

            # The last attempt always runs without tools so the model must answer.
            for round_index in range(max_rounds + 1):
                if self.task_tracker.is_cancelled(task.id):
                    raise TaskCancelled("task cancelled")
                allow_tools = tools if (round_index < max_rounds and tools) else None
                context_messages, context_info = self.conversation.build_context(
                    system_prompt,
                    in_flight=in_flight,
                    max_chars=self.config.generation.context_chars,
                )
                self.last_context_info = context_info
                text_parts: list[str] = []
                accumulator = ToolCallAccumulator()
                for chunk in self.provider.stream_chat(
                    context_messages,
                    tools=allow_tools,
                    temperature=self.config.generation.temperature,
                    max_tokens=self.config.generation.max_tokens,
                ):
                    if self.task_tracker.is_cancelled(task.id):
                        raise TaskCancelled("task cancelled")
                    if chunk.content:
                        if any(secret and len(secret) >= 6 and secret in chunk.content for secret in secrets):
                            raise VerificationError("provider attempted to emit a configured secret")
                        text_parts.append(chunk.content)
                        yield EngineEvent("delta", {"text": chunk.content})
                    if chunk.tool_calls:
                        accumulator.add(chunk.tool_calls)
                    if chunk.usage:
                        usage = Usage.from_dict(chunk.usage)
                    if chunk.model:
                        model_used = chunk.model
                        self.last_model_used = chunk.model

                round_text = "".join(text_parts)
                if accumulator and allow_tools and round_index < max_rounds:
                    calls = accumulator.finalize()
                    assistant_calls: list[dict[str, Any]] = []
                    for call in calls:
                        raw_args = call.raw_arguments if call.raw_arguments else json.dumps(call.arguments)
                        assistant_calls.append(
                            {
                                "id": call.id,
                                "type": "function",
                                "function": {"name": call.name, "arguments": raw_args},
                            }
                        )
                    in_flight.append(
                        ChatMessage(role="assistant", content=round_text, tool_calls=assistant_calls)
                    )
                    for call in calls:
                        if self.task_tracker.is_cancelled(task.id):
                            raise TaskCancelled("task cancelled during tool execution")
                        yield EngineEvent(
                            "tool_call",
                            {
                                "task_id": task.id,
                                "tool": call.name,
                                "arguments": call.arguments if call.arguments_valid else {},
                                "invalid_arguments": not call.arguments_valid,
                                "round": round_index + 1,
                            },
                        )
                        execution = self._execute_tool_call(call)
                        if call.arguments_valid:
                            tools_used.append(call.name)
                        summary = execution.content if execution.ok else (execution.error or "tool failed")
                        self.task_tracker.add_step(
                            task.id,
                            f"Tool: {call.name}",
                            description="Model-requested function call",
                            tool=call.name,
                            arguments=call.arguments if call.arguments_valid else {},
                            state="done" if execution.ok else "failed",
                            result=_truncate(summary, 300),
                        )
                        yield EngineEvent(
                            "tool_result",
                            {
                                "task_id": task.id,
                                "tool": call.name,
                                "ok": execution.ok,
                                "permission": execution.permission,
                                "content": _truncate(execution.content, 600),
                                "error": execution.error,
                                "duration_ms": round(execution.duration_ms, 2),
                            },
                        )
                        in_flight.append(
                            ChatMessage(
                                role="tool",
                                content=execution.content,
                                name=call.name,
                                tool_call_id=call.id,
                            )
                        )
                    continue
                final_text = round_text
                break

            verification = verify_response(final_text, forbidden_secrets=secrets)
            if not verification.ok and verification.issues == ["response is empty or too short"]:
                # One corrective retry without tools.
                retry_prompt = (
                    system_prompt
                    + "\n- Your previous answer was empty. Respond to the user directly in plain text now.\n"
                )
                retry_messages, retry_info = self.conversation.build_context(
                    retry_prompt,
                    in_flight=in_flight,
                    max_chars=self.config.generation.context_chars,
                )
                self.last_context_info = retry_info
                retry_parts: list[str] = []
                for chunk in self.provider.stream_chat(
                    retry_messages,
                    tools=None,
                    temperature=self.config.generation.temperature,
                    max_tokens=self.config.generation.max_tokens,
                ):
                    if self.task_tracker.is_cancelled(task.id):
                        raise TaskCancelled("task cancelled during retry")
                    if chunk.content:
                        retry_parts.append(chunk.content)
                        yield EngineEvent("delta", {"text": chunk.content})
                    if chunk.usage:
                        usage = Usage.from_dict(chunk.usage)
                    if chunk.model:
                        model_used = chunk.model
                        self.last_model_used = chunk.model
                verification = verify_response("".join(retry_parts), forbidden_secrets=secrets)

            if not verification.ok:
                raise VerificationError("response failed verification: " + "; ".join(verification.issues))

            final_text = verification.text
            self.conversation.add_assistant(final_text)
            self.task_tracker.complete(task.id, _truncate(final_text, 800))
            yield EngineEvent("verification", {"ok": True, "issues": []})
            yield EngineEvent(
                "done",
                {
                    "task_id": task.id,
                    "session_id": self.conversation.session_id,
                    "text": final_text,
                    "model": model_used,
                    "provider": self.provider_name,
                    "usage": usage.to_dict(),
                    "intent": intent.to_dict(),
                    "plan": plan.to_dict() if plan else None,
                    "tools_used": tools_used,
                    "context": context_info,
                    "duration_ms": round((time.perf_counter() - started) * 1000.0, 1),
                },
            )
        except TaskCancelled as exc:
            if task is not None:
                self.task_tracker.cancel(task.id)
            yield EngineEvent("error", {"code": "cancelled", "message": str(exc) or "Task cancelled."})
        except (XyldaraAIError, ValueError) as exc:
            message = _truncate(self._redact(str(exc) or type(exc).__name__), 700)
            if task is not None:
                self.task_tracker.fail(task.id, message)
            yield EngineEvent("error", {"code": type(exc).__name__, "message": message})
        except Exception as exc:  # keep UI/CLI alive; report without secrets
            message = _truncate(self._redact(f"{type(exc).__name__}: {exc}"), 700)
            if task is not None:
                self.task_tracker.fail(task.id, message)
            yield EngineEvent("error", {"code": "internal_error", "message": message})

    def _execute_tool_call(self, call: ToolCall) -> ToolExecution:
        if not call.arguments_valid:
            error = "tool arguments were not a valid JSON object"
            return ToolExecution(
                tool=call.name,
                arguments={},
                ok=False,
                content=json.dumps({"error": error}),
                error=error,
                permission="none",
            )
        return self.registry.execute(
            call.name,
            call.arguments,
            self.permissions,
            self.approval_callback,
        )

    def complete_turn(self, user_text: str) -> TurnResult:
        events = list(self.stream_turn(user_text))
        result = TurnResult(events=events)
        for event in events:
            if event.type == "turn_start":
                result.task_id = event.data.get("task_id")
            elif event.type == "done":
                result.text = str(event.data.get("text") or "")
                result.ok = True
            elif event.type == "error":
                result.error = str(event.data.get("message") or "error")
        return result


def create_engine(
    config: AppConfig,
    *,
    approval_callback: Callable[[dict[str, Any]], bool] | None = None,
    router: ModelRouter | None = None,
) -> Engine:
    """Select a healthy provider for the configured mode and build the engine."""
    router = router or build_default_router(config)
    decision = router.select(preferred=config.provider, mode=config.mode)
    return Engine(
        decision.provider,
        config,
        provider_name=decision.name,
        approval_callback=approval_callback,
        router=router,
    )


__all__ = ["Engine", "TurnResult", "create_engine", "ProviderUnavailable"]
