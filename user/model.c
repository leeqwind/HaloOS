// Usage: model [NAME]
// Help: 省略 NAME 时显示当前模型，提供 NAME 时设置模型标识。
// Help: NAME 采用模型服务要求的标识。示例：model my-model
// Grant: GRANT_MODEL
#include "tool.h"
int program(unsigned n, const char **v) {
    char args[HALO_ARG_BYTES];
    join_args(n - 1, v + 1, args, sizeof args);
    return (int)call2(H_SESSION, SESSION_MODEL, args);
}
