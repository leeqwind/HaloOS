// Usage: version
// Help: 显示 HaloOS 版本号及当前启动固件。此命令无需参数。
// Help: 示例：version
#include "tool.h"
int program(unsigned n, const char **v) {
    if (n != 1)
        return H_INVALID;
    HaloSystem sys;
    int rc = (int)call1(H_SYSTEM_INFO, &sys);
    if (rc < 0)
        return rc;
    print(sys.version);
    return 0;
}
