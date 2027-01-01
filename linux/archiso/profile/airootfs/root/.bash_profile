# SPDX-License-Identifier: LicenseRef-XyldaraOS-Proprietary
# Start the XYLDARA OS login manager on tty1, or the text recovery console
# when the kernel command line has xyldara.recovery=1 (the "XYLDARA OS
# Recovery" systemd-boot entry). The serial console (ttyS0) stays a plain
# root shell for development and tests.
if [ -z "${XYLDARA_SESSION_TRIED:-}" ] && [ "$(tty 2>/dev/null)" = "/dev/tty1" ]; then
    if grep -qw 'xyldara.recovery=1' /proc/cmdline 2>/dev/null && [ -x /usr/local/bin/xyldara-recovery ]; then
        export XYLDARA_SESSION_TRIED=1
        /usr/local/bin/xyldara-recovery console
        echo "XYLDARA OS recovery console ended; falling back to a console shell."
    elif [ -x /usr/local/bin/xyldara-login ]; then
        export XYLDARA_SESSION_TRIED=1
        /usr/local/bin/xyldara-login
        echo "XYLDARA OS session ended; falling back to a console shell."
    fi
fi
