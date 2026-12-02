// Usage: kill PID
// Help: 停止指定的任务。PID 是 ps 显示的十进制进程号。
// Help: 系统 Shell 不能用此命令停止。示例：kill 4
// Grant: GRANT_JOBS
#include "tool.h"
int program(unsigned n, const char **v) {
    unsigned pid;
    return n == 2 && !number(v[1], &pid) ? (int)call1(H_KILL, pid) : H_INVALID;
}
