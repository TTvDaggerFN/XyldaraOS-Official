# SPDX-License-Identifier: LicenseRef-XyldaraAI-Proprietary
"""Xyldara AI (XYAI) core package.

XYLDARA AI
Developed by YeeYeeDevelopment
Copyright © 2026 YeeYeeDevelopment.
YOUR SYSTEM. YOUR AI. YOUR RULES.
"""
from __future__ import annotations

from pathlib import Path

__version__ = "0.2.0"
PRODUCT_NAME = "Xyldara AI"
PRODUCT_ABBREVIATION = "XYAI"
DEVELOPER = "YeeYeeDevelopment"
COPYRIGHT = "Copyright © 2026 YeeYeeDevelopment."
TAGLINE = "YOUR SYSTEM. YOUR AI. YOUR RULES."
PACKAGE_ROOT = Path(__file__).resolve().parent.parent


def identity_line() -> str:
    return f"{PRODUCT_NAME} {__version__} — Developed by {DEVELOPER}"


def banner() -> str:
    return (
        "XYLDARA AI // XYAI\n"
        f"Xyldara AI {__version__} — local intelligence for XYLDARA OS\n"
        f"Developed by {DEVELOPER}. {COPYRIGHT}\n"
        f"{TAGLINE}\n"
    )
