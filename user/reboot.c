// Usage: reboot
// Help: 请求正常重启。系统会先处理待写数据并刷新磁盘。
// Help: 此命令无需参数。示例：reboot
// Grant: GRANT_POWER
#include "tool.h"
int program(unsigned n, const char **v) {
    return n == 1 ? (int)call1(H_POWER, 2) : H_INVALID;
}
