// Usage: fault
// Seed: 1
#include "../sdk/halo.h"
#include <intrin.h>
int program(unsigned n, const char **v) {
    (void)n;
    (void)v;
    __ud2();
    return 0;
}
