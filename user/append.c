// Usage: append PATH TEXT
// Help: 将 TEXT 追加到 PATH 末尾。文件不存在时创建。不会自动添加换行。
// Help: 路径或正文含空格时用双引号。示例：append notes.txt " more text"
#include "tool.h"
int program(unsigned n, const char **v) {
    if (n != 3)
        return H_INVALID;
    int fd = (int)call2(H_OPEN, v[1], H_APPEND);
    if (fd < 0)
        return fd;
    int rc = (int)call3(H_WRITE, fd, v[2], strlen(v[2]));
    int closed = (int)call1(H_CLOSE, fd);
    return rc < 0 ? rc : closed;
}
