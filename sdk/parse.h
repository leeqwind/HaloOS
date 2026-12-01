#pragma once
#include "tool.h"
static const char *arg(const HaloArgs *a, unsigned i) {
    return i < a->count ? a->bytes + a->offset[i] : "";
}
static int split(const char *s, HaloArgs *a, bool *background) {
    memset(a, 0, sizeof *a);
    size_t out = 0;
    *background = false;
    while (*s) {
        while (*s == ' ')
            s++;
        if (!*s)
            break;
        if (a->count == HALO_ARGS)
            return H_LIMIT;
        a->offset[a->count++] = (unsigned)out;
        bool quoted = false, used_quotes = false;
        while (*s && (*s != ' ' || quoted)) {
            if (*s == '"') {
                quoted = !quoted;
                used_quotes = true;
                s++;
                continue;
            }
            if (out + 1 >= sizeof a->bytes)
                return H_LIMIT;
            a->bytes[out++] = *s++;
        }
        if (quoted || out >= sizeof a->bytes)
            return H_INVALID;
        a->bytes[out++] = 0;
        if (!used_quotes && !strcmp(arg(a, a->count - 1), "&")) {
            while (*s == ' ')
                s++;
            if (*s)
                return H_INVALID;
            a->count--;
            *background = true;
            break;
        }
    }
    return a->count ? 0 : H_INVALID;
}
