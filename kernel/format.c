#include "halo.h"
#include <stdarg.h>
int halo_snprintf(char *out, size_t cap, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    size_t used = 0;
    while (*fmt) {
        char buf[64], *end = buf + sizeof buf - 1;
        *end = 0;
        const char *s = buf;
        int width = 0;
        char pad = ' ';
        if (*fmt != '%') {
            buf[0] = *fmt++;
            buf[1] = 0;
        } else {
            fmt++;
            if (*fmt == '0') {
                pad = '0';
                fmt++;
            }
            while (*fmt >= '0' && *fmt <= '9') {
                width = width * 10 + *fmt++ - '0';
                if (width > 60) {
                    va_end(ap);
                    return -1;
                }
            }
            char c = *fmt++;
            if (c == 's')
                s = va_arg(ap, const char *);
            else if (c == 'c' || c == '%') {
                buf[0] = c == '%' ? '%' : (char)va_arg(ap, int);
                buf[1] = 0;
            } else if (c == 'u' || c == 'X' || c == 'x' || c == 'd' || c == 'i') {
                bool neg = false;
                unsigned n;
                if (c == 'd' || c == 'i') {
                    int v = va_arg(ap, int);
                    neg = v < 0;
                    n = neg ? 0u - (unsigned)v : (unsigned)v;
                } else
                    n = va_arg(ap, unsigned);
                unsigned base = (c == 'X' || c == 'x') ? 16 : 10;
                const char *digits = c == 'X' ? "0123456789ABCDEF" : "0123456789abcdef";
                do {
                    *--end = digits[n % base];
                    n /= base;
                } while (n);
                if (neg)
                    *--end = '-';
                s = end;
            } else {
                if (cap)
                    out[0] = 0;
                va_end(ap);
                return -1;
            }
        }
        size_t n = strlen(s);
        while (width > (int)n) {
            if (used + 1 < cap)
                out[used] = pad;
            used++;
            width--;
        }
        while (*s) {
            if (used + 1 < cap)
                out[used] = *s;
            used++;
            s++;
        }
    }
    va_end(ap);
    if (cap)
        out[used < cap ? used : cap - 1] = 0;
    return (int)used;
}
