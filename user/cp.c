// Usage: cp [-r] SRC DST
#include "tool.h"
#include "lib/copy.h"
int program(unsigned n, const char **v) {
    if (n == 3)
        return copy(v[1], v[2], 0);
    return n == 4 && !strcmp(v[1], "-r") ? copy(v[2], v[3], 1) : H_INVALID;
}
