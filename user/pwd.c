// Usage: pwd
// Help: 输出当前工作目录。相对路径从该目录解析。
// Help: 此命令无需参数。示例：pwd
#include "tool.h"
int program(unsigned n, const char **v) {
    char path[HALO_PATH];
    int rc = n == 1 ? (int)call2(H_CWD, path, sizeof path) : H_INVALID;
    if (rc >= 0)
        print(path);
    return rc;
}
