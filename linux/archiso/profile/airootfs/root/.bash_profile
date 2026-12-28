# SPDX-License-Identifier: LicenseRef-YeeYeeOS-Proprietary
# Start the YeeYeeOS graphical desktop on tty1. The serial console (ttyS0)
# stays a plain root shell for development and testing.
if [ -z "${YEE_SESSION_TRIED:-}" ] && [ "$(tty 2>/dev/null)" = "/dev/tty1" ] && [ -x /usr/local/bin/yee-session ]; then
    export YEE_SESSION_TRIED=1
    /usr/local/bin/yee-session
    echo "YeeYeeOS session ended; falling back to a console shell."
fi
