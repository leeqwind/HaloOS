#include "halo.h"
#include <intrin.h>
#include <string.h>
#pragma function(memset, memcpy)
void *memset(void *dst, int value, size_t n) {
    __stosb(dst, (unsigned char)value, n);
    return dst;
}
void *memcpy(void *dst, const void *src, size_t n) {
    __movsb(dst, src, n);
    return dst;
}
extern int program(unsigned argc, const char **argv);
void hpx_start(const HaloArgs *args) {
    const char *argv[HALO_ARGS];
    unsigned n = args->count;
    if (n > HALO_ARGS)
        call1(H_EXIT, H_INVALID);
    for (unsigned i = 0; i < n; i++)
        argv[i] = args->bytes + args->offset[i];
    call1(H_EXIT, program(n, argv));
    for (;;) {
    }
}
