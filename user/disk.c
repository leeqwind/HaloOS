// Usage: disk list | disk init ID [CONFIRM] | disk seed
// Help: list 显示磁盘编号、容量、接口和挂载状态。
// Help: init ID 预检目标并给出确认指令。带 CONFIRM 才初始化空盘或继续中断的初始化。
// Help: seed 在主数据卷补装缺失的进程示例。示例：disk list
// Grant: GRANT_DISK
#include "tool.h"
int program(unsigned n, const char **v) {
    if (n == 2 && !strcmp(v[1], "seed"))
        return (int)call0(H_DISK_SEED);
    unsigned id = 0;
    if (n >= 3 && !strcmp(v[1], "init") && !number(v[2], &id)) {
        if (n == 4 && !strcmp(v[3], "CONFIRM"))
            return (int)call1(H_DISK_INIT, id);
        if (n != 3)
            return H_INVALID;
        int rc = (int)call1(H_DISK_ARM, id);
        if (rc < 0)
            return rc;
    } else if (n != 2 || strcmp(v[1], "list"))
        return H_INVALID;
    for (unsigned i = 0;; i++) {
        HaloDisk d;
        int rc = (int)call2(H_DISK_INFO, i, &d);
        if (rc < 0)
            return rc;
        if (!rc) {
            if (!i)
                print("No data disk. Add a VMware SATA or IDE hard disk.");
            break;
        }
        char line[160] = "disk ";
        format_uint(line, sizeof line, i);
        append(line, sizeof line, d.ide ? "  IDE unit " : "  SATA port ");
        format_uint(line, sizeof line, d.port);
        append(line, sizeof line, "  ");
        format_uint(line, sizeof line, d.sectors / 2048);
        append(line, sizeof line, " MiB  ");
        append(line, sizeof line, d.state);
        print(line);
    }
    if (n == 3) {
        char line[100] = "To initialize this blank disk type: disk init ";
        format_uint(line, sizeof line, id);
        append(line, sizeof line, " CONFIRM");
        print(line);
    }
    return 0;
}
