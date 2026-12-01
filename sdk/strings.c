#include <stdint.h>
#include <string.h>
#include <intrin.h>
typedef uint8_t u8;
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
