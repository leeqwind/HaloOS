// Usage: kill PID
// Grant: GRANT_JOBS
#include "tool.h"
int program(unsigned n, const char **v) {
    unsigned pid;
    return n == 2 && !number(v[1], &pid) ? (int)call1(H_KILL, pid) : H_INVALID;
}
