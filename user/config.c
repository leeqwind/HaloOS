// Usage: config [endpoint URL | protocol responses/chat | key VALUE | save | key-save | key-clear] (run config alone for setup steps and current settings)
// Help: 不带参数时显示当前设置及配置步骤，API Key 的值会被遮盖。
// Help: endpoint URL 设置 API 地址。protocol responses 或 protocol chat 选择接口。
// Help: key VALUE 设置凭据并自动保存。key-clear 清除凭据。save 和 key-save 可重新保存。
// Help: 示例：config endpoint https://llm.example.com/v1
// Grant: GRANT_MODEL
#include "tool.h"
int program(unsigned n, const char **v) {
    if (n == 1)
        return (int)call2(H_SESSION, SESSION_CONFIG, "");
    if (n == 3) {
        if (!strcmp(v[1], "endpoint"))
            return (int)call2(H_SESSION, SESSION_ENDPOINT, v[2]);
        if (!strcmp(v[1], "key"))
            return (int)call2(H_SESSION, SESSION_KEY, v[2]);
        if (!strcmp(v[1], "protocol") && (!strcmp(v[2], "chat") || !strcmp(v[2], "responses")))
            return (int)call2(H_SESSION, SESSION_PROTOCOL, v[2]);
    }
    if (!strcmp(v[1], "key-save") && n != 2) {
        print("Use config key <key>. The profile saves automatically on a mounted /data disk.");
        return 0;
    }
    if (n != 2)
        return H_INVALID;
    if (!strcmp(v[1], "save"))
        return (int)call2(H_SESSION, SESSION_SAVE, "");
    if (!strcmp(v[1], "key-save"))
        return (int)call2(H_SESSION, SESSION_KEY_SAVE, "");
    if (!strcmp(v[1], "key-clear"))
        return (int)call2(H_SESSION, SESSION_KEY_CLEAR, "");
    return H_INVALID;
}
