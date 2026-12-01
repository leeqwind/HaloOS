// Usage: mv SRC DST
#include "tool.h"
#include "lib/copy.h"
int program(unsigned n, const char **v) {
    if (n != 3)
        return H_INVALID;
    int rc = (int)call2(H_RENAME, v[1], v[2]);
    if (rc != H_CROSS_DEVICE)
        return rc;
    HaloEntry entry;
    rc = (int)call2(H_STAT, v[1], &entry);
    if (!rc)
        rc = copy(v[1], v[2], 1);
    if (!rc)
        rc = (int)call0(H_SYNC);
    if (!rc && entry.directory)
        rc = tree(v[1], 0, 1, 0);
    return rc < 0 ? rc : (int)call1(H_UNLINK, v[1]);
}
