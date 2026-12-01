// Usage: counter [forever]
// Seed: 1
#include "../sdk/halo.h"
static volatile uint64_t count;
int program(unsigned n, const char **v) {
    if (n > 1 && v[1][0] == 'f') {
        for (;;)
            count++;
    } // "forever" demonstrates preemption without syscalls.
    for (unsigned batch = 0; batch < 5; batch++) {
        for (unsigned k = 0; k < 8000000; k++)
            count++;
        const char msg[] = "counter progressed";
        call2(H_PRINT, msg, sizeof msg - 1);
    }
    return count == 40000000 ? 0 : H_FAULT;
}
