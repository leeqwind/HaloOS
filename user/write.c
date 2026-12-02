// Usage: write PATH TEXT
// Help: 将 TEXT 写入 PATH，创建新文件或覆盖已有正文。不会自动添加换行。
// Help: 路径或正文含空格时用双引号。示例：write notes.txt "First line"
#include "tool.h"
int program(unsigned n, const char **v) {
    if (n != 3)
        return H_INVALID;
    int fd = (int)call2(H_OPEN, v[1], H_TRUNCATE);
    if (fd < 0)
        return fd;
    int rc = (int)call3(H_WRITE, fd, v[2], strlen(v[2]));
    int closed = (int)call1(H_CLOSE, fd);
    return rc < 0 ? rc : closed;
}
