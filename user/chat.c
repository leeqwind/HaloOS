// Usage: chat [TEXT]
// Help: 有 TEXT 时向已配置的模型发送消息。省略 TEXT 时进入图形聊天界面。
// Help: GUI 与命令行共享同一会话。F1 切换界面。示例：chat "请介绍本系统"
#include "tool.h"
int program(unsigned n, const char **v) {
    char args[HALO_ARG_BYTES];
    join_args(n - 1, v + 1, args, sizeof args);
    return (int)call2(H_SESSION, SESSION_CHAT, args);
}
