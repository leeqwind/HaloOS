// Usage: mv SRC DST
// Help: 把 SRC 移动到尚不存在的完整目标路径 DST。支持文件和目录。
// Help: 同卷移动使用重命名。跨卷先复制并刷盘，再删除源。删除中断时源可能部分保留。
// Help: 示例：mv /data/draft.txt /data1/final.txt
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
