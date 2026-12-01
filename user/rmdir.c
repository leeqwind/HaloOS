// Usage: rmdir PATH
#include "tool.h"
int program(unsigned n, const char **v) {
    HaloEntry e;
    if (n != 2)
        return H_INVALID;
    int rc = (int)call2(H_STAT, v[1], &e);
    if (rc < 0)
        return rc;
    return e.directory ? (int)call1(H_UNLINK, v[1]) : H_NOTDIR;
}
