// Usage: mem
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
