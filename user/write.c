// Usage: write PATH TEXT
#include "tool.h"
int program(unsigned n, const char **v) {
    if (n != 3)
        return H_INVALID;
    int fd = (int)call2(H_OPEN, v[1], H_TRUNCATE);
    if (fd < 0)
        return fd;
    int rc = (int)call3(H_WRITE, fd, v[2], strlen(v[2]));
    int closed = (int)call1(H_CLOSE, fd);
    return rc < 0 ? rc : closed;
}
