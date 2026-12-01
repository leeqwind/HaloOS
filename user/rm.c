// Usage: rm [-r] PATH
#include "tool.h"
#include "lib/copy.h"
int program(unsigned n, const char **v) {
    int recursive = n == 3 && !strcmp(v[1], "-r");
    if (!recursive && n != 2)
        return H_INVALID;
    const char *p = v[n - 1];
    HaloEntry e;
    int r = (int)call2(H_STAT, p, &e);
    if (r < 0)
        return r;
    if (e.directory && !recursive)
        return H_DENIED;
    r = (int)call1(H_CHECK_REMOVE, p);
    if (r < 0)
        return r;
    if (recursive && e.directory) {
        r = tree(p, 0, 1, 0);
        if (r < 0)
            return r;
    }
    return (int)call1(H_UNLINK, p);
}
