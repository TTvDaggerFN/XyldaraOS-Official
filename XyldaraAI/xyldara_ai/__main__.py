# SPDX-License-Identifier: LicenseRef-XyldaraAI-Proprietary
"""Allow `python3 -m xyldara_ai`."""
from .cli import main

if __name__ == "__main__":
    raise SystemExit(main())
