// Usage: reboot
// Grant: GRANT_POWER
#include "tool.h"
int program(unsigned n, const char **v) {
    return n == 1 ? (int)call1(H_POWER, 2) : H_INVALID;
}
