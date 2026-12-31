# SPDX-License-Identifier: LicenseRef-XyldaraOS-Proprietary
# Start the XYLDARA OS login manager on tty1. xyldara-login shows the login screen,
# checks the password with PAM, and starts the desktop session (xyldara-session).
# The serial console (ttyS0) stays a plain root shell for development and tests.
if [ -z "${XYLDARA_SESSION_TRIED:-}" ] && [ "$(tty 2>/dev/null)" = "/dev/tty1" ] && [ -x /usr/local/bin/xyldara-login ]; then
    export XYLDARA_SESSION_TRIED=1
    /usr/local/bin/xyldara-login
    echo "XYLDARA OS session ended; falling back to a console shell."
fi
