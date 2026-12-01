// Usage: touch PATH
#include "tool.h"
int program(unsigned n, const char **v) {
    if (n != 2)
        return H_INVALID;
    int fd = (int)call2(H_OPEN, v[1], H_APPEND);
    if (fd < 0)
        return fd;
    return (int)call1(H_CLOSE, fd);
}
