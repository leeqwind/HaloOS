// Usage: mem
// Help: 显示堆的剩余空间、固件交接时的可用内存和首帧耗时。此命令无需参数。
// Help: 示例：mem
#include "tool.h"
int program(unsigned n, const char **v) {
    if (n != 1)
        return H_INVALID;
    HaloSystem sys;
    int rc = (int)call1(H_SYSTEM_INFO, &sys);
    if (rc < 0)
        return rc;
    char line[128] = "Heap free ";
    format_uint(line, sizeof line, sys.heap / 1024);
    append(line, sizeof line, " KiB | firmware memory at handoff ");
    format_uint(line, sizeof line, sys.memory / 1024);
    append(line, sizeof line, " KiB | first frame ms ");
    format_uint(line, sizeof line, sys.boot_ms);
    print(line);
    return 0;
}
