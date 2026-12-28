# SPDX-License-Identifier: LicenseRef-YeeYeeOS-Proprietary
# Start the YeeYeeOS login manager on tty1. yee-login shows the login screen,
# checks the password with PAM, and starts the desktop session (yee-session).
# The serial console (ttyS0) stays a plain root shell for development and tests.
if [ -z "${YEE_SESSION_TRIED:-}" ] && [ "$(tty 2>/dev/null)" = "/dev/tty1" ] && [ -x /usr/local/bin/yee-login ]; then
    export YEE_SESSION_TRIED=1
    /usr/local/bin/yee-login
    echo "YeeYeeOS session ended; falling back to a console shell."
fi
