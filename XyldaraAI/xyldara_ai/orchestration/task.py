# SPDX-License-Identifier: LicenseRef-XyldaraAI-Proprietary
"""Task records and execution state transitions."""
from __future__ import annotations

import threading
import time
from dataclasses import dataclass, field
from enum import Enum
from typing import Any


class TaskState(str, Enum):
    PENDING = "pending"
    RUNNING = "running"
    PAUSED = "paused"
    COMPLETED = "completed"
    FAILED = "failed"
    CANCELLED = "cancelled"


class StepState(str, Enum):
    PENDING = "pending"
    RUNNING = "running"
    DONE = "done"
    SKIPPED = "skipped"
    FAILED = "failed"


@dataclass
class TaskStep:
    id: int
    title: str
    description: str = ""
    tool: str | None = None
    arguments: dict[str, Any] = field(default_factory=dict)
    state: str = StepState.PENDING.value
    result: str = ""

    def to_dict(self) -> dict[str, Any]:
        return {
            "id": self.id,
            "title": self.title,
            "description": self.description,
            "tool": self.tool,
            "arguments": self.arguments,
            "state": self.state,
            "result": self.result,
        }


@dataclass
class TaskEvent:
    time: float
    kind: str
    detail: str

    def to_dict(self) -> dict[str, Any]:
        return {"time": self.time, "kind": self.kind, "detail": self.detail}


@dataclass
class Task:
    id: str
    goal: str
    state: str = TaskState.PENDING.value
    created_at: float = field(default_factory=time.time)
    updated_at: float = field(default_factory=time.time)
    steps: list[TaskStep] = field(default_factory=list)
    events: list[TaskEvent] = field(default_factory=list)
    result: str = ""
    error: str = ""
    meta: dict[str, Any] = field(default_factory=dict)

    def to_dict(self) -> dict[str, Any]:
        return {
            "id": self.id,
            "goal": self.goal,
            "state": self.state,
            "created_at": self.created_at,
            "updated_at": self.updated_at,
            "steps": [step.to_dict() for step in self.steps],
            "events": [event.to_dict() for event in self.events],
            "result": self.result,
            "error": self.error,
            "meta": self.meta,
        }


class TaskTracker:
    def __init__(self) -> None:
        self._lock = threading.RLock()
        self._tasks: dict[str, Task] = {}
        self._order: list[str] = []
        self._next = 1
        self._active_id: str | None = None

    @property
    def active_id(self) -> str | None:
        with self._lock:
            return self._active_id

    def create(self, goal: str, *, meta: dict[str, Any] | None = None) -> Task:
        with self._lock:
            task_id = f"T-{self._next:06d}"
            self._next += 1
            task = Task(id=task_id, goal=" ".join(goal.split())[:200], meta=dict(meta or {}))
            task.events.append(TaskEvent(time.time(), "created", "task created"))
            self._tasks[task_id] = task
            self._order.append(task_id)
            return task

    def get(self, task_id: str) -> Task | None:
        with self._lock:
            return self._tasks.get(task_id)

    def _require(self, task_id: str) -> Task:
        task = self._tasks.get(task_id)
        if task is None:
            raise KeyError(f"Unknown task: {task_id}")
        return task

    def start(self, task_id: str) -> Task:
        with self._lock:
            task = self._require(task_id)
            if task.state not in (TaskState.PENDING.value, TaskState.PAUSED.value):
                raise ValueError(f"Cannot start task in state {task.state}")
            task.state = TaskState.RUNNING.value
            task.updated_at = time.time()
            task.events.append(TaskEvent(task.updated_at, "started", "task started"))
            self._active_id = task_id
            return task

    def pause(self, task_id: str) -> None:
        with self._lock:
            task = self._require(task_id)
            if task.state != TaskState.RUNNING.value:
                raise ValueError(f"Cannot pause task in state {task.state}")
            task.state = TaskState.PAUSED.value
            task.updated_at = time.time()
            task.events.append(TaskEvent(task.updated_at, "paused", "task paused"))

    def resume(self, task_id: str) -> None:
        with self._lock:
            task = self._require(task_id)
            if task.state != TaskState.PAUSED.value:
                raise ValueError(f"Cannot resume task in state {task.state}")
            task.state = TaskState.RUNNING.value
            task.updated_at = time.time()
            task.events.append(TaskEvent(task.updated_at, "resumed", "task resumed"))
            self._active_id = task_id

    def cancel(self, task_id: str) -> None:
        with self._lock:
            task = self._require(task_id)
            if task.state in (
                TaskState.COMPLETED.value,
                TaskState.FAILED.value,
                TaskState.CANCELLED.value,
            ):
                return
            task.state = TaskState.CANCELLED.value
            task.updated_at = time.time()
            task.events.append(TaskEvent(task.updated_at, "cancelled", "task cancelled"))
            if self._active_id == task_id:
                self._active_id = None

    def cancel_active(self) -> str | None:
        with self._lock:
            task_id = self._active_id
            if task_id is None:
                # Fall back to the newest non-terminal task.
                for candidate in reversed(self._order):
                    if self._tasks[candidate].state in (
                        TaskState.PENDING.value,
                        TaskState.RUNNING.value,
                        TaskState.PAUSED.value,
                    ):
                        task_id = candidate
                        break
            if task_id is not None:
                self.cancel(task_id)
            return task_id

    def is_cancelled(self, task_id: str) -> bool:
        with self._lock:
            task = self._tasks.get(task_id)
            return task is not None and task.state == TaskState.CANCELLED.value

    def set_plan(self, task_id: str, steps: list[dict[str, Any]]) -> None:
        with self._lock:
            task = self._require(task_id)
            task.steps = []
            for index, step in enumerate(steps):
                task.steps.append(
                    TaskStep(
                        id=index + 1,
                        title=str(step.get("title") or f"Step {index + 1}")[:160],
                        description=str(step.get("description") or "")[:400],
                        tool=step.get("tool"),
                        arguments=step.get("arguments") if isinstance(step.get("arguments"), dict) else {},
                    )
                )
            task.updated_at = time.time()
            task.events.append(
                TaskEvent(task.updated_at, "plan", f"plan set with {len(task.steps)} step(s)")
            )

    def set_step_state(self, task_id: str, index: int, state: str, result: str = "") -> None:
        with self._lock:
            task = self._require(task_id)
            if not (0 <= index < len(task.steps)):
                raise IndexError("task step index out of range")
            task.steps[index].state = state
            task.steps[index].result = result[:500]
            task.updated_at = time.time()

    def add_step(
        self,
        task_id: str,
        title: str,
        *,
        description: str = "",
        tool: str | None = None,
        arguments: dict[str, Any] | None = None,
        state: str = StepState.DONE.value,
        result: str = "",
    ) -> int:
        with self._lock:
            task = self._require(task_id)
            step = TaskStep(
                id=len(task.steps) + 1,
                title=title[:160],
                description=description[:400],
                tool=tool,
                arguments=dict(arguments or {}),
                state=state,
                result=result[:500],
            )
            task.steps.append(step)
            task.updated_at = time.time()
            return step.id

    def add_event(self, task_id: str, kind: str, detail: str) -> None:
        with self._lock:
            task = self._require(task_id)
            task.events.append(TaskEvent(time.time(), kind, detail[:400]))
            task.updated_at = time.time()

    def complete(self, task_id: str, result: str = "") -> None:
        with self._lock:
            task = self._require(task_id)
            if task.state == TaskState.CANCELLED.value:
                return
            task.state = TaskState.COMPLETED.value
            task.result = result[:1000]
            task.updated_at = time.time()
            task.events.append(TaskEvent(task.updated_at, "completed", "task completed"))
            if self._active_id == task_id:
                self._active_id = None

    def fail(self, task_id: str, error: str) -> None:
        with self._lock:
            task = self._require(task_id)
            if task.state in (TaskState.CANCELLED.value, TaskState.COMPLETED.value):
                return
            task.state = TaskState.FAILED.value
            task.error = error[:600]
            task.updated_at = time.time()
            task.events.append(TaskEvent(task.updated_at, "failed", error[:400]))
            if self._active_id == task_id:
                self._active_id = None

    def list_tasks(self) -> list[Task]:
        with self._lock:
            return [self._tasks[task_id] for task_id in self._order]

    def recent(self, count: int = 5) -> list[Task]:
        with self._lock:
            return [self._tasks[task_id] for task_id in self._order[-count:]]
