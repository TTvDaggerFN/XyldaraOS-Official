# SPDX-License-Identifier: LicenseRef-YeeYeeOS-Proprietary
# Show the YeeYeeOS banner once on an interactive login shell.
if [ -t 1 ] && [ -x /usr/local/bin/yee-welcome ]; then
    /usr/local/bin/yee-welcome
fi
