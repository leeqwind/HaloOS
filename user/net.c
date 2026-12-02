// Usage: net
// Help: 查看网卡连接和地址配置状态。此命令无需参数。
// Help: 示例：net。需要修改接口设置时运行 help ifconfig。
#include "tool.h"
int program(unsigned n, const char **v) {
    if (n != 1)
        return H_INVALID;
    HaloSystem sys;
    int rc = (int)call1(H_SYSTEM_INFO, &sys);
    if (rc < 0)
        return rc;
    print(sys.network);
    return 0;
}
