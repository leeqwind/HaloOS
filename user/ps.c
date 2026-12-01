// Usage: ps
// Grant: GRANT_JOBS
#include "tool.h"
int program(unsigned n, const char **v) {
    if (n != 1)
        return H_INVALID;
    static const char *states[] = {"unused", "ready", "sleep", "I/O", "wait", "exiting", "input"};
    print("PID  STATE  SLICES  PROGRAM");
    for (unsigned i = 0;; i++) {
        HaloTask t;
        int rc = (int)call2(H_TASK_INFO, i, &t);
        if (rc <= 0)
            return rc;
        if (!t.pid)
            continue;
        char line[160] = "";
        format_uint(line, sizeof line, t.pid);
        append(line, sizeof line, "  ");
        append(line, sizeof line, states[t.state]);
        append(line, sizeof line, "  ");
        format_uint(line, sizeof line, t.slices);
        append(line, sizeof line, "  ");
        append(line, sizeof line, t.name);
        print(line);
    }
}
