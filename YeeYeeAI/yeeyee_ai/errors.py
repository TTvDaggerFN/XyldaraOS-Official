# SPDX-License-Identifier: LicenseRef-YeeYeeAI-Proprietary
"""Error types for YeeYee AI."""
from __future__ import annotations


class YeeYeeAIError(Exception):
    """Base class for all YeeYee AI errors."""


class ConfigError(YeeYeeAIError):
    """Configuration is missing or invalid."""


class ProviderError(YeeYeeAIError):
    """An inference provider failed."""


class ProviderUnavailable(ProviderError):
    """No configured provider can serve the request."""


class ProviderTimeout(ProviderError):
    """A provider did not answer in time."""


class ProviderProtocolError(ProviderError):
    """A provider returned data that YeeYee AI could not parse."""


class ToolError(YeeYeeAIError):
    """A tool could not complete its work."""


class ToolNotFound(ToolError):
    """The model requested a tool that is not registered."""


class ToolArgumentsError(ToolError):
    """A tool received invalid arguments."""


class PermissionDenied(YeeYeeAIError):
    """The user or policy denied a tool permission."""


class VerificationError(YeeYeeAIError):
    """A model response failed the response verifier."""


class StructuredOutputError(YeeYeeAIError):
    """Model text did not contain valid structured output."""


class TaskCancelled(YeeYeeAIError):
    """The current task was cancelled."""


class WebError(YeeYeeAIError):
    """The local web interface failed."""
