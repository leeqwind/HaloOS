// Usage: counter [forever]
// Help: 进程与调度示例。默认分五批计数，每完成一批输出一次进度。
// Help: forever 持续计数。命令末尾加 & 可在后台运行，用 ps 查看 PID 后用 kill 停止。
// Help: 示例：counter forever &
// Seed: 1
#include "../sdk/halo.h"
static volatile uint64_t count;
int program(unsigned n, const char **v) {
    if (n > 1 && v[1][0] == 'f') {
        for (;;)
            count++;
    } // "forever" demonstrates preemption without syscalls.
    for (unsigned batch = 0; batch < 5; batch++) {
        for (unsigned k = 0; k < 8000000; k++)
            count++;
        const char msg[] = "counter progressed";
        call2(H_PRINT, msg, sizeof msg - 1);
    }
    return count == 40000000 ? 0 : H_FAULT;
}
