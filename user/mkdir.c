// Usage: mkdir PATH
// Help: 在 PATH 创建一个目录。上级目录必须已存在。
// Help: 示例：mkdir /data/notes
#include "tool.h"
int program(unsigned n, const char **v) {
    return n == 2 ? (int)call1(H_MKDIR, v[1]) : H_INVALID;
}
