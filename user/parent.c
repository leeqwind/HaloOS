// Usage: parent CHILD_PATH
// Help: 按 CHILD_PATH 启动子 HPX，等待其退出并返回子进程的退出状态。
// Help: 子进程继承当前目录，但拥有独立任务和文件句柄。示例：parent /sys/bin/counter.hpx
// Seed: 1
#include "../sdk/halo.h"

// The child receives its own PID, address space and handles, and inherits this directory.
int program(unsigned argc, const char **argv) {
    if (argc != 2)
        return H_INVALID;
    HaloArgs args = {0};
    args.count = 1;
    unsigned n = 0;
    while (argv[1][n] && n + 1 < sizeof args.bytes) {
        args.bytes[n] = argv[1][n];
        n++;
    }
    if (argv[1][n])
        return H_LIMIT;
    args.bytes[n] = 0;
    int pid = (int)call2(H_SPAWN, argv[1], &args);
    if (pid < 0)
        return pid;
    return (int)call1(H_WAIT, pid);
}
