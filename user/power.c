// Usage: power
#include "tool.h"
int program(unsigned n, const char **v) {
    if (n != 1)
        return H_INVALID;
    HaloSystem sys;
    int rc = (int)call1(H_SYSTEM_INFO, &sys);
    if (rc < 0)
        return rc;
    print(sys.power);
    print(sys.button);
    return 0;
}
