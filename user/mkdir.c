// Usage: mkdir PATH
#include "tool.h"
int program(unsigned n, const char **v) {
    return n == 2 ? (int)call1(H_MKDIR, v[1]) : H_INVALID;
}
