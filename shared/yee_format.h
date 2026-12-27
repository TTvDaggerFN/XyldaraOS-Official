/* SPDX-License-Identifier: LicenseRef-YeeYeeOS-Proprietary */
/* Small freestanding formatter shared by the bootloader and kernel. */
#ifndef YEE_FORMAT_H
#define YEE_FORMAT_H

#include <stdarg.h>
#include <stdint.h>

static inline unsigned long yee_strlen(const char *s) {
    unsigned long n = 0;
    while (s[n] != '\0') n++;
    return n;
}

static inline int yee_strcmp(const char *a, const char *b) {
    while (*a != '\0' && *a == *b) {
        a++;
        b++;
    }
    return (int)(unsigned char)*a - (int)(unsigned char)*b;
}

static inline int yee_strncmp(const char *a, const char *b, unsigned long n) {
    unsigned long i;
    for (i = 0; i < n; i++) {
        if (a[i] != b[i] || a[i] == '\0') {
            return (int)(unsigned char)a[i] - (int)(unsigned char)b[i];
        }
    }
    return 0;
}

static inline void yee_memcpy(void *dst, const void *src, unsigned long n) {
    unsigned char *d = (unsigned char *)dst;
    const unsigned char *s = (const unsigned char *)src;
    while (n-- > 0u) *d++ = *s++;
}

static inline void yee_memset(void *dst, int value, unsigned long n) {
    unsigned char *d = (unsigned char *)dst;
    while (n-- > 0u) *d++ = (unsigned char)value;
}

static inline int yee_vformat(char *out, unsigned long cap, const char *fmt, va_list ap) {
    unsigned long pos = 0;
    char scratch[24];

    if (cap == 0u) return 0;
#define YEE_EMIT(c) do { if (pos + 1u < cap) out[pos] = (char)(c); pos++; } while (0)

    while (*fmt != '\0') {
        int zero_pad = 0;
        int width = 0;
        int lng = 0;
        char spec;

        if (*fmt != '%') {
            YEE_EMIT(*fmt++);
            continue;
        }
        fmt++;
        if (*fmt == '0') {
            zero_pad = 1;
            fmt++;
        }
        while (*fmt >= '0' && *fmt <= '9') {
            width = width * 10 + (*fmt - '0');
            fmt++;
        }
        while (*fmt == 'l') {
            lng++;
            fmt++;
        }
        spec = *fmt++;
        if (spec == '\0') break;

        if (spec == '%') {
            YEE_EMIT('%');
        } else if (spec == 'c') {
            YEE_EMIT((char)va_arg(ap, int));
        } else if (spec == 's') {
            const char *s = va_arg(ap, const char *);
            if (s == (const char *)0) s = "(null)";
            while (*s != '\0') YEE_EMIT(*s++);
        } else if (spec == 'u' || spec == 'd' || spec == 'x' || spec == 'X' || spec == 'p') {
            unsigned long long value;
            unsigned int base = (spec == 'x' || spec == 'X' || spec == 'p') ? 16u : 10u;
            int negative = 0;
            int digits = 0;
            int i;
            const char *hex = (spec == 'X') ? "0123456789ABCDEF" : "0123456789abcdef";

            if (spec == 'd') {
                long long sv = (lng >= 1) ? va_arg(ap, long long) : (long long)va_arg(ap, int);
                if (sv < 0) {
                    negative = 1;
                    value = (unsigned long long)(-(sv + 1)) + 1ULL;
                } else {
                    value = (unsigned long long)sv;
                }
            } else if (spec == 'p') {
                value = (unsigned long long)(uintptr_t)va_arg(ap, void *);
            } else if (lng >= 2) {
                value = va_arg(ap, unsigned long long);
            } else if (lng == 1) {
                value = (unsigned long long)va_arg(ap, unsigned long);
            } else {
                value = (unsigned long long)va_arg(ap, unsigned int);
            }

            if (negative) {
                YEE_EMIT('-');
            }
            if (spec == 'p') {
                YEE_EMIT('0');
                YEE_EMIT('x');
            }
            do {
                scratch[digits++] = hex[value % base];
                value /= base;
            } while (value != 0u && digits < (int)sizeof(scratch));
            for (i = digits; i < width; i++) {
                YEE_EMIT(zero_pad ? '0' : ' ');
            }
            while (digits > 0) {
                YEE_EMIT(scratch[--digits]);
            }
        } else {
            YEE_EMIT('%');
            YEE_EMIT(spec);
        }
    }
#undef YEE_EMIT
    if (pos < cap) out[pos] = '\0';
    else out[cap - 1u] = '\0';
    return (int)(pos < cap ? pos : cap - 1u);
}

static inline int yee_format(char *out, unsigned long cap, const char *fmt, ...) {
    va_list ap;
    int result;
    va_start(ap, fmt);
    result = yee_vformat(out, cap, fmt, ap);
    va_end(ap);
    return result;
}
#endif /* YEE_FORMAT_H */
