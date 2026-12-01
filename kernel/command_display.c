#include "session.h"
#include "../sdk/halo.h"
static const char *word(const char *p, char out[HALO_PATH]) {
    while (*p == ' ')
        p++;
    bool quoted = false;
    size_t n = 0;
    while (*p && (quoted || *p != ' ')) {
        if (*p == '"')
            quoted = !quoted;
        else if (n + 1 < HALO_PATH)
            out[n++] = *p;
        p++;
    }
    out[n] = 0;
    return p;
}
const char *command_display(const char *line) {
    char token[HALO_PATH];
    const char *p = word(line, token);
    if (!strcmp(token, "run"))
        p = word(p, token);
    const char *name = token;
    for (const char *q = token; *q; q++)
        if (*q == '/')
            name = q + 1;
    if (strcmp(name, "config") && strcmp(name, "config.hpx"))
        return line;
    p = word(p, token);
    if (*p && !strcmp(token, "key"))
        return "config key ********";
    if (*p && !strcmp(token, "key-save"))
        return "config key-save ********";
    return line;
}
