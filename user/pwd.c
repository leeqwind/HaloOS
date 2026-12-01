// Usage: pwd
#include "tool.h"
int program(unsigned n, const char **v) {
    char path[HALO_PATH];
    int rc = n == 1 ? (int)call2(H_CWD, path, sizeof path) : H_INVALID;
    if (rc >= 0)
        print(path);
    return rc;
}
