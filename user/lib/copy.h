#pragma once
#include "tool.h"
static unsigned char buffer[HALO_IO];
static int join(char out[HALO_PATH], const char *a, const char *b) {
    unsigned n = strlen(a), m = strlen(b);
    if (n + m + 2 > HALO_PATH)
        return H_LIMIT;
    for (unsigned i = 0; i < n; i++)
        out[i] = a[i];
    out[n++] = '/';
    for (unsigned i = 0; i <= m; i++)
        out[n + i] = b[i];
    return 0;
}
static int copy_file(const char *src, const char *dst, int stage) {
    int in = (int)call2(H_OPEN, src, H_RDONLY);
    if (in < 0)
        return in;
    int out = (int)call2(H_OPEN, dst, stage ? H_TRUNCATE : H_CREATE_NEW);
    int rc = out < 0 ? out : 0;
    while (!rc) {
        int n = (int)call3(H_READ, in, buffer, sizeof buffer);
        if (n <= 0) {
            rc = n;
            break;
        }
        int w = (int)call3(H_WRITE, out, buffer, n);
        if (w != n)
            rc = w < 0 ? w : H_NOSPACE;
    }
    if (out >= 0) {
        int r = (int)call1(H_CLOSE, out);
        if (!rc)
            rc = r;
    }
    int r = (int)call1(H_CLOSE, in);
    return rc ? rc : r;
}
static int tree(const char *src, const char *dst, int remove, unsigned depth) {
    if (depth > 24)
        return H_LIMIT;
    int fd = (int)call1(H_OPENDIR, src);
    if (fd < 0)
        return fd;
    HaloEntry e;
    int rc;
    while ((rc = (int)call2(H_NEXT, fd, &e)) == 1) {
        char a[HALO_PATH], b[HALO_PATH];
        rc = join(a, src, e.name);
        if (rc < 0)
            break;
        if (remove) {
            if (e.directory) {
                rc = (int)call1(H_CHECK_REMOVE, a);
                if (!rc)
                    rc = tree(a, 0, 1, depth + 1);
            }
            if (!rc)
                rc = (int)call1(H_UNLINK, a);
        } else {
            rc = join(b, dst, e.name);
            if (rc < 0)
                break;
            if (e.directory) {
                rc = (int)call1(H_MKDIR, b);
                if (!rc)
                    rc = tree(a, b, 0, depth + 1);
            } else
                rc = copy_file(a, b, 0);
        }
        if (rc < 0)
            break;
    }
    int close = (int)call1(H_CLOSE, fd);
    return rc < 0 ? rc : close;
}
static int remove_tree(const char *path) {
    int rc = (int)call1(H_CHECK_REMOVE, path);
    if (!rc)
        rc = tree(path, 0, 1, 0);
    return rc < 0 ? rc : (int)call1(H_UNLINK, path);
}
static int copy(const char *src, const char *dst, int recursive) {
    HaloEntry e;
    int rc = (int)call2(H_STAT, src, &e);
    if (rc < 0)
        return rc;
    if (e.directory && !recursive)
        return H_DENIED;
    char staging[HALO_PATH];
    rc = (int)call3(H_STAGE, src, dst, staging);
    if (rc < 0)
        return rc;
    rc = e.directory ? tree(src, staging, 0, 0) : copy_file(src, staging, 1);
    return rc < 0 ? rc : (int)call0(H_COMMIT);
}
