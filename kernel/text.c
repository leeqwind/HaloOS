#include "halo.h"
void append(char *dst, size_t cap, const char *s) {
    size_t n = strlen(dst);
    if (n >= cap)
        return;
    while (*s && n + 1 < cap)
        dst[n++] = *s++;
    dst[n] = 0;
}
void format_uint(char *dst, size_t cap, u64 n) {
    char digits[24];
    unsigned p = sizeof digits - 1;
    digits[p] = 0;
    do {
        digits[--p] = '0' + (char)(n % 10);
        n /= 10;
    } while (n);
    append(dst, cap, digits + p);
}
size_t utf8_put(char *out, unsigned c) {
    if (c < 128) {
        out[0] = (char)c;
        return 1;
    }
    if (c < 2048) {
        out[0] = (char)(192 | (c >> 6));
        out[1] = (char)(128 | (c & 63));
        return 2;
    }
    if (c < 65536) {
        out[0] = (char)(224 | (c >> 12));
        out[1] = (char)(128 | ((c >> 6) & 63));
        out[2] = (char)(128 | (c & 63));
        return 3;
    }
    out[0] = (char)(240 | (c >> 18));
    out[1] = (char)(128 | ((c >> 12) & 63));
    out[2] = (char)(128 | ((c >> 6) & 63));
    out[3] = (char)(128 | (c & 63));
    return 4;
}
unsigned utf8_next(const char **p) {
    const u8 *s = (const u8 *)*p;
    unsigned c = *s;
    if (!c)
        return 0;
    s++;
    unsigned n = c < 128                ? 0
                 : c >= 194 && c <= 223 ? 1
                 : c >= 224 && c <= 239 ? 2
                 : c >= 240 && c <= 244 ? 3
                                        : 4;
    if (n == 4) {
        *p = (const char *)s;
        return 0xfffd;
    }
    unsigned v = n ? (c & ((1u << (6 - n)) - 1)) : c;
    for (unsigned i = 0; i < n; i++) {
        if ((*s & 192) != 128) {
            *p = (const char *)s;
            return 0xfffd;
        }
        v = (v << 6) | (*s++ & 63);
    }
    *p = (const char *)s;
    if ((n == 2 && v < 2048) || (n == 3 && v < 65536) || v > 0x10ffff ||
        (v >= 0xd800 && v <= 0xdfff))
        return 0xfffd;
    return v;
}
