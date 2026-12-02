// Usage: rm [-r] PATH
// Help: 删除文件。带 -r 时还可递归删除目录及其全部内容。
// Help: 删除不会进入回收站。中断递归操作时，已删除的项不会恢复。
// Help: 示例：rm -r /data/old-backup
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
    if (e.directory)
        return remove_tree(p);
    r = (int)call1(H_CHECK_REMOVE, p);
    return r < 0 ? r : (int)call1(H_UNLINK, p);
}
