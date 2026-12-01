// Usage: ls [PATH]
#include "tool.h"
static int list(const char *path) {
    int fd = (int)call1(H_OPENDIR, path);
    if (fd < 0)
        return fd;
    HaloEntry e;
    int r;
    while ((r = (int)call2(H_NEXT, fd, &e)) == 1)
        print(e.name);
    int c = (int)call1(H_CLOSE, fd);
    return r < 0 ? r : c;
}
int program(unsigned n, const char **v) {
    return n <= 2 ? list(n == 2 ? v[1] : ".") : H_INVALID;
}
