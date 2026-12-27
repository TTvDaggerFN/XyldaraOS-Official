/* SPDX-License-Identifier: LicenseRef-YeeYeeOS-Proprietary */
/*
 * Static ELF64 child program loaded by exec(1) from the kernel image.
 * It inherits the pipe write descriptor (fd 4) and console fds from the
 * parent, writes one pipe message and one queue message, prints an exec
 * marker, and exits with status 7.
 */
#include <stdint.h>
#include "yee_syscall.h"
#include "yee_user.h"

static char *append_text(char *p, const char *s) {
    while (*s != '\0') *p++ = *s++;
    return p;
}

static char *append_dec(char *p, long v) {
    char tmp[24];
    int n = 0;
    if (v == 0) {
        *p++ = '0';
        return p;
    }
    if (v < 0) {
        *p++ = '-';
        v = -v;
    }
    while (v > 0) {
        tmp[n++] = (char)('0' + (v % 10));
        v /= 10;
    }
    while (n > 0) *p++ = tmp[--n];
    return p;
}

__attribute__((section(".text.entry")))
void _start(void) {
    char buf[64];
    char *p = buf;
    long pid = yee_getpid();

    p = append_text(p, "YEEYEEOS_USER pid=");
    p = append_dec(p, pid);
    p = append_text(p, " exec=ok\n");
    yee_write(1, buf, (unsigned long)(p - buf));

    yee_close(3); /* close the inherited read end; fd 4 is the write end */
    yee_write(4, "hello-pipe", 10);
    yee_msg_send(1, "hello-msg", 9);
    yee_exit(7);
}
