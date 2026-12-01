// Usage: hexdump PATH
#include "tool.h"
// Built separately with tools/build_hpx.py. No registration with the kernel or shell.
int program(unsigned n, const char **v) {
    if (n != 2)
        return H_INVALID;
    int fd = (int)call2(H_OPEN, v[1], H_RDONLY);
    if (fd < 0)
        return fd;
    static const char hex[] = "0123456789abcdef";
    unsigned char bytes[16];
    unsigned offset = 0;
    int count;
    while ((count = (int)call3(H_READ, fd, bytes, sizeof bytes)) > 0) {
        char line[80];
        unsigned at = 0;
        for (int shift = 28; shift >= 0; shift -= 4)
            line[at++] = hex[(offset >> shift) & 15];
        for (int i = 0; i < count; i++) {
            line[at++] = ' ';
            line[at++] = hex[bytes[i] >> 4];
            line[at++] = hex[bytes[i] & 15];
        }
        line[at] = 0;
        print(line);
        offset += count;
    }
    int closed = (int)call1(H_CLOSE, fd);
    return count < 0 ? count : closed;
}
