#pragma once
#include "halo.h"
#include <string.h>
#include <stddef.h>
#include <stdbool.h>
typedef uint8_t u8;
typedef uint64_t u64;
void append(char *, size_t, const char *);
void format_uint(char *, size_t, uint64_t);
unsigned utf8_next(const char **);
size_t utf8_put(char *, unsigned);
static inline int print(const char *s) {
    return (int)call2(H_PRINT, s, strlen(s));
}
static inline int number(const char *s, unsigned *out) {
    uint64_t value = 0;
    if (!*s)
        return H_INVALID;
    while (*s) {
        if (*s < '0' || *s > '9')
            return H_INVALID;
        value = value * 10 + *s++ - '0';
        if (value > 0x7fffffff)
            return H_LIMIT;
    }
    *out = (unsigned)value;
    return 0;
}
static inline void join_args(unsigned n, const char **v, char *out, size_t cap) {
    out[0] = 0;
    for (unsigned i = 0; i < n; i++) {
        if (i)
            append(out, cap, " ");
        append(out, cap, v[i]);
    }
}
const char *os_error(int code);
