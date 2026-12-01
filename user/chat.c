// Usage: chat [TEXT]
#include "tool.h"
int program(unsigned n, const char **v) {
    char args[HALO_ARG_BYTES];
    join_args(n - 1, v + 1, args, sizeof args);
    return (int)call2(H_SESSION, SESSION_CHAT, args);
}
