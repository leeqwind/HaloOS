// Usage: power
// Help: 查看当前固件支持的关机和重启方式，以及软关机按钮状态。
// Help: 此命令无需参数。示例：power
#include "tool.h"
int program(unsigned n, const char **v) {
    if (n != 1)
        return H_INVALID;
    HaloSystem sys;
    int rc = (int)call1(H_SYSTEM_INFO, &sys);
    if (rc < 0)
        return rc;
    print(sys.power);
    print(sys.button);
    return 0;
}
