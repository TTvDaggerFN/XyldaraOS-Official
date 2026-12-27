# SPDX-License-Identifier: LicenseRef-YeeYeeAI-Proprietary
"""YeeYee AI (YYAI) core package.

YEEYEE AI
Developed by YeeYeeDevelopment
Copyright © 2026 YeeYeeDevelopment.
YOUR SYSTEM. YOUR AI. YOUR RULES.
"""
from __future__ import annotations

from pathlib import Path

__version__ = "0.1.0"
PRODUCT_NAME = "YeeYee AI"
PRODUCT_ABBREVIATION = "YYAI"
DEVELOPER = "YeeYeeDevelopment"
COPYRIGHT = "Copyright © 2026 YeeYeeDevelopment."
TAGLINE = "YOUR SYSTEM. YOUR AI. YOUR RULES."
PACKAGE_ROOT = Path(__file__).resolve().parent.parent


def identity_line() -> str:
    return f"{PRODUCT_NAME} {__version__} — Developed by {DEVELOPER}"


def banner() -> str:
    return (
        "YEEYEE AI // YYAI\n"
        f"YeeYee AI {__version__} — local intelligence for YeeYeeOS\n"
        f"Developed by {DEVELOPER}. {COPYRIGHT}\n"
        f"{TAGLINE}\n"
    )
