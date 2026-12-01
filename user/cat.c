// Usage: cat PATH
#include "tool.h"
int program(unsigned n, const char **v) {
    if (n != 2)
        return H_INVALID;
    static char buffer[HALO_IO];
    int fd = (int)call2(H_OPEN, v[1], H_RDONLY);
    if (fd < 0)
        return fd;
    int r;
    while ((r = (int)call3(H_READ, fd, buffer, sizeof buffer)) > 0)
        call2(H_PRINT, buffer, r);
    int c = (int)call1(H_CLOSE, fd);
    return r < 0 ? r : c;
}
