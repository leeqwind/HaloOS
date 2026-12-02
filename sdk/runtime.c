#include "tool.h"
extern int program(unsigned argc, const char **argv);
void hpx_start(const HaloArgs *args) {
    const char *argv[HALO_ARGS];
    unsigned n = args->count;
    if (n > HALO_ARGS)
        call1(H_EXIT, H_INVALID);
    for (unsigned i = 0; i < n; i++)
        argv[i] = args->bytes + args->offset[i];
#ifdef HALO_USAGE
    if (n == 2 && !strcmp(argv[1], "--help")) {
        print(HALO_USAGE);
#ifdef HALO_HELP
        if (*HALO_HELP)
            print(HALO_HELP);
#endif
        call1(H_EXIT, 0);
    }
#endif
    int rc = program(n, argv);
#ifdef HALO_USAGE
    if (rc == H_INVALID)
        print("Usage: " HALO_USAGE);
#endif
    call1(H_EXIT, rc);
    for (;;) {
    }
}
