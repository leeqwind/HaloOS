// Usage: config [endpoint URL | protocol responses/chat | key VALUE | save | key-save | key-clear] (run config alone for setup steps and current settings)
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
