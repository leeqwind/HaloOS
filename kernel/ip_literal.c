#include "netaddr.h"

// A dotted tail occupies the final two 16-bit groups.
static bool dotted_tail(const char *s, u8 *out) {
    for (unsigned i = 0; i < 4; i++) {
        if (*s < '0' || *s > '9' || (*s == '0' && s[1] >= '0' && s[1] <= '9'))
            return false;
        unsigned n = 0;
        do {
            n = n * 10 + (*s++ - '0');
            if (n > 255)
                return false;
        } while (*s >= '0' && *s <= '9');
        out[i] = (u8)n;
        if (i < 3 && *s++ != '.')
            return false;
    }
    return !*s;
}
bool ipv6_literal(const char *s, ip6_addr_t *address) {
    u8 bytes[16];
    unsigned used = 0;
    int gap = -1;
    if (*s == ':') {
        if (s[1] != ':')
            return false;
        gap = 0;
        s += 2;
    }
    while (*s) {
        const char *start = s;
        unsigned group = 0;
        if (used == sizeof bytes)
            return false;
        while (*s && *s != ':' && *s != '.') {
            if (s - start == 4)
                return false;
            unsigned digit;
            if (*s >= '0' && *s <= '9')
                digit = *s - '0';
            else if ((*s | 32) >= 'a' && (*s | 32) <= 'f')
                digit = (*s | 32) - 'a' + 10;
            else
                return false;
            group = (group << 4) | digit;
            s++;
        }
        if (s == start)
            return false;
        if (*s == '.') {
            if (used > 12 || !dotted_tail(start, bytes + used))
                return false;
            used += 4;
            break;
        }
        bytes[used++] = (u8)(group >> 8);
        bytes[used++] = (u8)group;
        if (!*s)
            break;
        s++;
        if (*s == ':') {
            if (gap >= 0)
                return false;
            gap = (int)used;
            s++;
        } else if (!*s)
            return false;
    }
    if (gap >= 0 && used < sizeof bytes) {
        unsigned zeros = sizeof bytes - used;
        memmove(bytes + gap + zeros, bytes + gap, used - gap);
        memset(bytes + gap, 0, zeros);
    } else if (gap >= 0 || used != sizeof bytes)
        return false;
    ip6_addr_clear_zone(address);
    memcpy(address->addr, bytes, sizeof bytes);
    return true;
}
