# SPDX-License-Identifier: LicenseRef-XyldaraAI-Proprietary
"""Error types for Xyldara AI."""
from __future__ import annotations


class XyldaraAIError(Exception):
    """Base class for all Xyldara AI errors."""


class ConfigError(XyldaraAIError):
    """Configuration is missing or invalid."""


class ProviderError(XyldaraAIError):
    """An inference provider failed."""


class ProviderUnavailable(ProviderError):
    """No configured provider can serve the request."""


class ProviderTimeout(ProviderError):
    """A provider did not answer in time."""


class ProviderProtocolError(ProviderError):
    """A provider returned data that Xyldara AI could not parse."""


class ToolError(XyldaraAIError):
    """A tool could not complete its work."""


class ToolNotFound(ToolError):
    """The model requested a tool that is not registered."""


class ToolArgumentsError(ToolError):
    """A tool received invalid arguments."""


class PermissionDenied(XyldaraAIError):
    """The user or policy denied a tool permission."""


class VerificationError(XyldaraAIError):
    """A model response failed the response verifier."""


class StructuredOutputError(XyldaraAIError):
    """Model text did not contain valid structured output."""


class TaskCancelled(XyldaraAIError):
    """The current task was cancelled."""


class WebError(XyldaraAIError):
    """The local web interface failed."""
