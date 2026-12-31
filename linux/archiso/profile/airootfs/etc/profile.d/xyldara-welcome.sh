# SPDX-License-Identifier: LicenseRef-XyldaraOS-Proprietary
# Show the XYLDARA OS banner once on an interactive login shell.
if [ -t 1 ] && [ -x /usr/local/bin/xyldara-welcome ]; then
    /usr/local/bin/xyldara-welcome
fi
