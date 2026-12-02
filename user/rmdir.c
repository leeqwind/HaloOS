// Usage: rmdir [-f | --force] PATH
// Help: 删除空目录。目录非空时会提示，并保留已有内容。
// Help: -f 或 --force 递归删除指定目录及其全部内容。只接受目录。
// Help: 磁盘根目录、只读系统目录和正在使用的目录仍受保护。
// Help: 示例：rmdir -f "/data/old backup"
#include "tool.h"
#include "lib/copy.h"
int program(unsigned n, const char **v) {
    HaloEntry e;
    bool force = n >= 2 && (!strcmp(v[1], "-f") || !strcmp(v[1], "--force"));
    if (n != (force ? 3u : 2u))
        return H_INVALID;
    const char *path = v[n - 1];
    int rc = (int)call2(H_STAT, path, &e);
    if (rc < 0)
        return rc;
    if (!e.directory)
        return H_NOTDIR;
    if (force)
        return remove_tree(path);
    rc = (int)call1(H_UNLINK, path);
    if (rc == H_NOTEMPTY)
        print("Use rmdir -f PATH to delete the directory and its contents.");
    return rc;
}
