#include "../sdk/halo.h"
static unsigned char buffer[HALO_IO];
static unsigned length(const char *s) {
    unsigned n = 0;
    while (s[n])
        n++;
    return n;
}
static int same(const char *a, const char *b) {
    while (*a && *a == *b) {
        a++;
        b++;
    }
    return *a == *b;
}
static int print(const char *s) {
    return (int)call2(H_PRINT, s, length(s));
}
static int join(char out[HALO_PATH], const char *a, const char *b) {
    unsigned n = length(a), m = length(b);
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
    if (!n)
        return H_INVALID;
    const char *cmd = v[0];
    if (!same(cmd, "cp") && !same(cmd, "ls") && n > 1) {
        const char *s = cmd;
        while (*s)
            s++;
        if (s - cmd >= 4 && same(s - 4, ".hpx")) {
            v++;
            n--;
            cmd = *v;
        }
    }
    if (same(cmd, "ls") && n <= 2)
        return list(n == 2 ? v[1] : ".");
    if (same(cmd, "mkdir") && n == 2)
        return (int)call1(H_MKDIR, v[1]);
    if (same(cmd, "mv") && n == 3) {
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
    if (same(cmd, "cp") && n == 3)
        return copy(v[1], v[2], 0);
    if (same(cmd, "cp") && n == 4 && same(v[1], "-r"))
        return copy(v[2], v[3], 1);
    if (same(cmd, "rm") || same(cmd, "rmdir")) {
        int recursive = n == 3 && same(cmd, "rm") && same(v[1], "-r");
        if (!recursive && n != 2)
            return H_INVALID;
        const char *p = v[n - 1];
        HaloEntry e;
        int r = (int)call2(H_STAT, p, &e);
        if (r < 0)
            return r;
        if (e.directory && !recursive && !same(cmd, "rmdir"))
            return H_DENIED;
        if (!e.directory && same(cmd, "rmdir"))
            return H_NOTDIR;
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
    if (n == 2 && same(cmd, "cat")) {
        int fd = (int)call2(H_OPEN, v[1], H_RDONLY);
        if (fd < 0)
            return fd;
        int r;
        while ((r = (int)call3(H_READ, fd, buffer, sizeof buffer)) > 0)
            call2(H_PRINT, buffer, r);
        int c = (int)call1(H_CLOSE, fd);
        return r < 0 ? r : c;
    }
    if ((n == 2 && same(cmd, "touch")) || (n == 3 && (same(cmd, "write") || same(cmd, "append")))) {
        int fd = (int)call2(H_OPEN, v[1], same(cmd, "write") ? H_TRUNCATE : H_APPEND);
        if (fd < 0)
            return fd;
        int r = n == 3 ? (int)call3(H_WRITE, fd, v[2], length(v[2])) : 0;
        int c = (int)call1(H_CLOSE, fd);
        return r < 0 ? r : c;
    }
    return H_INVALID;
}
