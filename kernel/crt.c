#include "halo.h"
#include <intrin.h>
#include <time.h>
#include "mbedtls/platform_time.h"
int atoi(const char *s) {
    int n = 0;
    while (*s >= '0' && *s <= '9') {
        if (n > 214748363)
            return 2147483647;
        n = n * 10 + *s++ - '0';
    }
    return n;
}
// These routines serve statically linked libraries; the PE has no host CRT imports.
#pragma function(memcpy, memset, memcmp, strlen, strcmp, strcpy, strcat)
void *memcpy(void *v, const void *s, size_t n) {
    __movsb(v, s, n);
    return v;
}
void *memset(void *v, int c, size_t n) {
    __stosb(v, (u8)c, n);
    return v;
}
void *memmove(void *v, const void *q, size_t n) {
    u8 *d = v;
    const u8 *s = q;
    if (d > s && (uintptr_t)d - (uintptr_t)s < n) {
        while (n) {
            --n;
            d[n] = s[n];
        }
    } else
        memcpy(d, s, n);
    return v;
}
int memcmp(const void *a, const void *b, size_t n) {
    const u8 *x = a, *y = b;
    while (n--) {
        if (*x != *y)
            return *x - *y;
        x++;
        y++;
    }
    return 0;
}
void *memchr(const void *a, int c, size_t n) {
    const u8 *p = a;
    while (n--) {
        if (*p == (u8)c)
            return (void *)p;
        p++;
    }
    return NULL;
}
size_t strlen(const char *s) {
    size_t n = 0;
    while (s[n])
        n++;
    return n;
}
int strcmp(const char *a, const char *b) {
    while (*a && *a == *b) {
        a++;
        b++;
    }
    return (u8)*a - (u8)*b;
}
int strncmp(const char *a, const char *b, size_t n) {
    while (n && *a && *a == *b) {
        a++;
        b++;
        n--;
    }
    return n ? (u8)*a - (u8)*b : 0;
}
char *strcpy(char *d, const char *s) {
    char *p = d;
    while ((*p++ = *s++) != 0) {
    }
    return d;
}
char *strcat(char *d, const char *s) {
    strcpy(d + strlen(d), s);
    return d;
}
char *strchr(const char *s, int c) {
    while (*s && (u8)*s != (u8)c)
        s++;
    return (u8)*s == (u8)c ? (char *)s : NULL;
}
char *strstr(const char *s, const char *q) {
    size_t n = strlen(q);
    for (; *s; s++)
        if (!strncmp(s, q, n))
            return (char *)s;
    return n ? NULL : (char *)s;
}
void *calloc(size_t n, size_t size) {
    return heap_calloc(n, size);
}
void free(void *p) {
    heap_free(p);
}
void mbedtls_platform_zeroize(void *p, size_t n) {
    volatile u8 *b = p;
    while (n--)
        *b++ = 0;
}
mbedtls_ms_time_t mbedtls_ms_time(void) {
    return ticks * 10;
}
static int raw(unsigned r) {
    __outbyte(0x70, (u8)r);
    return __inbyte(0x71);
}
static int dateval(unsigned reg, bool binary) {
    int n = raw(reg);
    return binary ? n : (n >> 4) * 10 + (n & 15);
}
static bool leap(int y) {
    return !(y % 4) && ((y % 100) != 0 || !(y % 400));
}
static int month_days(int y, int m) {
    static const int tab[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    return tab[m - 1] + (m == 2 && leap(y));
}
__time64_t _time64(__time64_t *out) {
    for (unsigned tries = 0; tries < 10000; tries++) {
        if (raw(10) & 128)
            continue;
        int mode = raw(11);
        bool bin = (mode & 4) != 0;
        int sec = dateval(0, bin), min = dateval(2, bin), hraw = raw(4), h = hraw & 127;
        if (!bin)
            h = (h >> 4) * 10 + (h & 15);
        if (!(mode & 2))
            h = h % 12 + (hraw & 128 ? 12 : 0);
        int day = dateval(7, bin), mon = dateval(8, bin), yr = dateval(9, bin) + 2000;
        if ((raw(10) & 128) || dateval(0, bin) != sec)
            continue;
        if (mon < 1 || mon > 12 || day < 1 || day > month_days(yr, mon) || sec > 59 || min > 59 ||
            h > 23)
            break;
        long long days = 0;
        for (int y = 1970; y < yr; y++)
            days += 365 + leap(y);
        for (int m = 1; m < mon; m++)
            days += month_days(yr, m);
        long long v = ((days + day - 1) * 24 + h) * 3600 + min * 60 + sec;
        if (out)
            *out = v;
        return v;
    }
    if (out)
        *out = -1;
    return -1;
}
struct tm *mbedtls_platform_gmtime_r(const mbedtls_time_t *ts, struct tm *t) {
    if (*ts < 0 || *ts > 253402300799LL)
        return NULL;
    long long days = *ts / 86400;
    int y = 1970, m = 1;
    while (days >= 365 + leap(y)) {
        days -= 365 + leap(y);
        y++;
    }
    while (days >= month_days(y, m)) {
        days -= month_days(y, m);
        m++;
    }
    memset(t, 0, sizeof *t);
    t->tm_year = y - 1900;
    t->tm_mon = m - 1;
    t->tm_mday = (int)days + 1;
    t->tm_hour = (int)(*ts / 3600 % 24);
    t->tm_min = (int)(*ts / 60 % 60);
    t->tm_sec = (int)(*ts % 60);
    return t;
}
unsigned long get_fattime(void) {
    mbedtls_time_t now = _time64(NULL);
    struct tm t;
    if (!mbedtls_platform_gmtime_r(&now, &t) || t.tm_year < 80 || t.tm_year > 207)
        return (1u << 21) | (1u << 16);  // 1980-01-01 if RTC is unavailable.
    return ((unsigned)(t.tm_year - 80) << 25) | ((t.tm_mon + 1) << 21) |
           (t.tm_mday << 16) | (t.tm_hour << 11) | (t.tm_min << 5) | (t.tm_sec / 2);
}
