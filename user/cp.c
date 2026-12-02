// Usage: cp [-r] SRC DST
// Help: 复制 SRC 到尚不存在的完整目标路径 DST。可跨数据卷复制。
// Help: 复制目录时加 -r。若任务失败或被取消，系统清理暂存副本。
// Help: 示例：cp -r /data/notes /data1/notes
#include "tool.h"
#include "lib/copy.h"
int program(unsigned n, const char **v) {
    if (n == 3)
        return copy(v[1], v[2], 0);
    return n == 4 && !strcmp(v[1], "-r") ? copy(v[2], v[3], 1) : H_INVALID;
}
