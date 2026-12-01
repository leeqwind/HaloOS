#include "halo.h"
// Views reference one complete SSE data record. Object searches only consider direct members.
typedef struct {
    const char *p, *end;
} View;
static const char *ws(const char *p, const char *e) {
    while (p < e && (u8)*p <= 32)
        p++;
    return p;
}
static const char *string_end(const char *p, const char *e) {
    if (p >= e || *p++ != '"')
        return NULL;
    while (p < e) {
        char c = *p++;
        if (c == '"')
            return p;
        if ((u8)c < 32)
            return NULL;
        if (c == '\\') {
            if (p == e)
                return NULL;
            p++;
        }
    }
    return NULL;
}
static const char *value_end(const char *p, const char *e, unsigned depth) {
    p = ws(p, e);
    if (p >= e || depth > 64)
        return NULL;
    if (*p == '"')
        return string_end(p, e);
    if (*p == '{' || *p == '[') {
        bool obj = *p++ == '{';
        char end = obj ? '}' : ']';
        p = ws(p, e);
        if (p < e && *p == end)
            return p + 1;
        for (;;) {
            if (obj) {
                p = string_end(p, e);
                if (!p)
                    return NULL;
                p = ws(p, e);
                if (p == e || *p++ != ':')
                    return NULL;
            }
            p = value_end(p, e, depth + 1);
            if (!p)
                return NULL;
            p = ws(p, e);
            if (p == e)
                return NULL;
            if (*p == end)
                return p + 1;
            if (*p++ != ',')
                return NULL;
            p = ws(p, e);
        }
    }
    const char *start = p;
    while (p < e && (u8)*p > 32 && !strchr(",}]", *p))
        p++;
    return p == start ? NULL : p;
}
static View field(View v, const char *key) {
    if (!v.p || v.p == v.end || *v.p != '{')
        return (View){0};
    const char *p = v.p + 1;
    size_t len = strlen(key);
    p = ws(p, v.end);
    while (p < v.end && *p == '"') {
        const char *end = string_end(p, v.end);
        if (!end)
            break;
        bool match = (size_t)(end - p) == len + 2 && !memcmp(p + 1, key, len);
        p = ws(end, v.end);
        if (p == v.end || *p++ != ':')
            break;
        p = ws(p, v.end);
        end = value_end(p, v.end, 0);
        if (!end)
            break;
        if (match)
            return (View){p, end};
        p = ws(end, v.end);
        if (p == v.end || *p++ != ',')
            break;
        p = ws(p, v.end);
    }
    return (View){0};
}
static bool is(View v, const char *s) {
    return v.p && v.end - v.p == (ptrdiff_t)strlen(s) + 2 && *v.p == '"' &&
           !memcmp(v.p + 1, s, strlen(s));
}
static int hex4(const char *p) {
    int n = 0;
    for (int i = 0; i < 4; i++) {
        int c = p[i];
        if (c >= '0' && c <= '9')
            c -= '0';
        else if ((c | 32) >= 'a' && (c | 32) <= 'f')
            c = (c | 32) - 'a' + 10;
        else
            return -1;
        n = (n << 4) | c;
    }
    return n;
}
static bool decode(View v, char *out, size_t cap) {
    if (!v.p || *v.p != '"' || !cap)
        return false;
    const char *p = v.p + 1, *e = v.end - 1;
    size_t n = 0;
    while (p < e) {
        unsigned c = (u8)*p++;
        char buf[4];
        size_t count = 1;
        buf[0] = (char)c;
        if (c == '\\') {
            if (p == e)
                return false;
            c = *p++;
            if (c == 'u') {
                if (e - p < 4)
                    return false;
                int u = hex4(p);
                if (u < 0)
                    return false;
                p += 4;
                if (u >= 0xd800 && u <= 0xdbff) {
                    if (e - p < 6 || p[0] != '\\' || p[1] != 'u')
                        return false;
                    int l = hex4(p + 2);
                    if (l < 0xdc00 || l > 0xdfff)
                        return false;
                    u = 0x10000 + ((u - 0xd800) << 10) + l - 0xdc00;
                    p += 6;
                }
                if (u >= 0xdc00 && u <= 0xdfff)
                    return false;
                count = utf8_put(buf, u ? u : 0xfffd);
            } else {
                const char *from = "\"\\/bfnrt", *to = "\"\\/\b\f\n\r\t";
                const char *m = strchr(from, c);
                if (!m)
                    return false;
                buf[0] = to[m - from];
            }
        }
        if (n + count >= cap)
            return false;
        memcpy(out + n, buf, count);
        n += count;
    }
    out[n] = 0;
    return true;
}
// 0 metadata, 1 text, 2 complete, -1 provider error, -2 invalid data.
int json_event(const char *data, bool response_mode, char *out, size_t cap) {
    if (!response_mode && !strcmp(data, "[DONE]"))
        return 2;
    const char *end = data + strlen(data);
    const char *p = ws(data, end), *stop = value_end(p, end, 0);
    if (!stop || ws(stop, end) != end || *p != '{')
        return -2;
    View root = {p, stop}, type = field(root, "type"), error = field(root, "error");
    if (is(type, "error") || is(type, "response.failed") || is(type, "response.incomplete") ||
        (error.p && *error.p == '{')) {
        if (!error.p)
            error = field(field(root, "response"), "error");
        if (!decode(field(error, "message"), out, cap) && !decode(field(root, "message"), out, cap))
            strcpy(out, "Model request failed or incomplete");
        return -1;
    }
    if (response_mode) {
        if (is(type, "response.completed"))
            return 2;
        if (is(type, "response.output_text.delta") || is(type, "response.refusal.delta"))
            return decode(field(root, "delta"), out, cap) ? 1 : -2;
    } else {
        View choices = field(root, "choices");
        if (choices.p && *choices.p == '[') {
            const char *first = ws(choices.p + 1, choices.end);
            if (first < choices.end && *first == '{') {
                View item = {first, value_end(first, choices.end, 0)};
                View content = field(field(item, "delta"), "content");
                if (content.p && *content.p == '"')
                    return decode(content, out, cap) ? 1 : -2;
            }
        }
    }
    return 0;
}
