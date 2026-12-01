// Usage: shutdown
// Grant: GRANT_POWER
#include "tool.h"
int program(unsigned n, const char **v) {
    return n == 1 ? (int)call1(H_POWER, 1) : H_INVALID;
}
