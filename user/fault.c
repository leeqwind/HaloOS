// Usage: fault
// Help: 进程隔离测试。故意让该测试进程触发异常，Shell 报告退出原因。
// Help: 此命令无需参数。示例：fault，然后运行 ps 查看任务。
// Seed: 1
#include "../sdk/halo.h"
#include <intrin.h>
int program(unsigned n, const char **v) {
    (void)n;
    (void)v;
    __ud2();
    return 0;
}
