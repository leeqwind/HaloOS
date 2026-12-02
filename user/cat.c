// Usage: cat PATH
// Help: 按文件原样输出 PATH 的内容。适合在命令行中预览文本文件。
// Help: PATH 可以是相对路径或绝对路径。示例：cat "/data/meeting notes.txt"
#include "tool.h"
int program(unsigned n, const char **v) {
    if (n != 2)
        return H_INVALID;
    static char buffer[HALO_IO];
    int fd = (int)call2(H_OPEN, v[1], H_RDONLY);
    if (fd < 0)
        return fd;
    int r;
    while ((r = (int)call3(H_READ, fd, buffer, sizeof buffer)) > 0)
        call2(H_PRINT, buffer, r);
    int c = (int)call1(H_CLOSE, fd);
    return r < 0 ? r : c;
}
