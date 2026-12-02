#include "extensions.h"
#include "wire.h"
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
static bool is_null(View value) {
    return value.p && value.end - value.p == 4 && !memcmp(value.p, "null", 4);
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

static ToolCall tool_call;
static bool tool_seen, tool_ready, reasoning_overflow;

void json_tool_reset(void) {
    memset(&tool_call, 0, sizeof tool_call);
    tool_seen = tool_ready = reasoning_overflow = false;
}

const ToolCall *json_tool_call(void) {
    return &tool_call;
}

bool json_tool_input(const char *arguments, bool takes_input, char out[EXT_INPUT]) {
    const char *end = arguments + strlen(arguments);
    const char *p = ws(arguments, end);
    out[0] = 0;
    if (p == end || *p++ != '{')
        return false;
    p = ws(p, end);
    if (!takes_input)
        return p < end && *p == '}' && ws(p + 1, end) == end;
    const char *key = string_end(p, end);
    if (!key || !is((View){p, key}, "input"))
        return false;
    p = ws(key, end);
    if (p == end || *p++ != ':')
        return false;
    p = ws(p, end);
    const char *value = string_end(p, end);
    if (!value || !decode((View){p, value}, out, EXT_INPUT))
        return false;
    p = ws(value, end);
    return p < end && *p == '}' && ws(p + 1, end) == end;
}

static bool decode_append(View value, char *text, size_t cap) {
    if (!value.p)
        return true;
    size_t n = strlen(text);
    if (decode(value, text + n, cap - n))
        return true;
    text[n] = 0;
    return false;
}

static bool collect_response_item(View item, bool tools) {
    View type = field(item, "type");
    if (is(type, "reasoning") && tools) {
        size_t used = strlen(tool_call.reasoning);
        size_t length = (size_t)(item.end - item.p);
        if (used + (used != 0) + length >= sizeof tool_call.reasoning) {
            reasoning_overflow = true;
        } else {
            if (used)
                tool_call.reasoning[used++] = ',';
            memcpy(tool_call.reasoning + used, item.p, length);
            tool_call.reasoning[used + length] = 0;
        }
    }
    if (!is(type, "function_call"))
        return true;
    tool_seen = true;
    if (!tools || tool_ready ||
        !decode(field(item, "call_id"), tool_call.id, sizeof tool_call.id) ||
        !decode(field(item, "name"), tool_call.name, sizeof tool_call.name) ||
        !decode(field(item, "arguments"), tool_call.arguments, sizeof tool_call.arguments))
        return false;
    tool_ready = true;
    return true;
}

static bool collect_response_output(View output, bool tools) {
    if (*output.p != '[')
        return false;
    bool hinted_call = tool_seen;
    json_tool_reset();
    const char *p = ws(output.p + 1, output.end);
    while (p < output.end && *p != ']') {
        const char *end = value_end(p, output.end, 0);
        if (!end || *p != '{' || !collect_response_item((View){p, end}, tools))
            return false;
        p = ws(end, output.end);
        if (p < output.end && *p == ',')
            p = ws(p + 1, output.end);
        else
            break;
    }
    return (!hinted_call || tool_seen) && p == output.end - 1 && *p == ']';
}

static bool collect_chat_delta(View calls, bool tools) {
    if (!calls.p || is_null(calls))
        return true;
    if (*calls.p != '[')
        return false;
    const char *p = ws(calls.p + 1, calls.end);
    if (p == calls.end - 1 && *p == ']')
        return true;
    const char *end = value_end(p, calls.end, 0);
    if (!tools || !end || ws(end, calls.end) != calls.end - 1 || calls.end[-1] != ']')
        return false;
    View item = {p, end}, index = field(item, "index"), type = field(item, "type");
    View id = field(item, "id"), function = field(item, "function");
    if (!index.p || index.end - index.p != 1 || *index.p != '0' ||
        (type.p && !is(type, "function")) || tool_ready)
        return false;
    if (id.p) {
        char value[sizeof tool_call.id];
        if (!decode(id, value, sizeof value) || (*tool_call.id && strcmp(tool_call.id, value)))
            return false;
        strcpy(tool_call.id, value);
    }
    tool_seen = true;
    return decode_append(field(function, "name"), tool_call.name, sizeof tool_call.name) &&
           decode_append(field(function, "arguments"), tool_call.arguments, sizeof tool_call.arguments);
}

static int terminal_event(void) {
    if (!tool_seen)
        return 2;
    return tool_ready && !reasoning_overflow && *tool_call.id && *tool_call.name
               ? JSON_TOOL
               : JSON_TOOL_ERROR;
}

// 0 metadata, 1 text, 2 complete, -1 provider error, -2 invalid data, or JSON_TOOL_*.
int json_event(const char *data, bool response_mode, bool tools, char *out, size_t cap) {
    if (!response_mode && !strcmp(data, "[DONE]"))
        return terminal_event();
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
        if (is(type, "response.output_item.added") &&
            is(field(field(root, "item"), "type"), "function_call")) {
            tool_seen = true;
            return tools ? 0 : JSON_TOOL_ERROR;
        }
        if (is(type, "response.output_item.done"))
            return collect_response_item(field(root, "item"), tools) ? 0 : JSON_TOOL_ERROR;
        if (is(type, "response.completed")) {
            View output = field(field(root, "response"), "output");
            if ((tools || tool_seen) && output.p && !collect_response_output(output, tools))
                return JSON_TOOL_ERROR;
            return terminal_event();
        }
        if (is(type, "response.output_text.delta") || is(type, "response.refusal.delta"))
            return decode(field(root, "delta"), out, cap) ? 1 : -2;
    } else {
        View choices = field(root, "choices");
        if (choices.p && *choices.p == '[') {
            const char *first = ws(choices.p + 1, choices.end);
            if (first < choices.end && *first == '{') {
                View item = {first, value_end(first, choices.end, 0)};
                View delta = field(item, "delta"), calls = field(delta, "tool_calls");
                View reasoning = field(delta, "reasoning_content");
                if (tools && !is_null(reasoning) &&
                    !decode_append(reasoning, tool_call.reasoning, sizeof tool_call.reasoning))
                    reasoning_overflow = true;
                if (!collect_chat_delta(calls, tools))
                    return JSON_TOOL_ERROR;
                if (is(field(item, "finish_reason"), "tool_calls")) {
                    if (!tools || !tool_seen)
                        return JSON_TOOL_ERROR;
                    tool_ready = true;
                }
                View content = field(delta, "content");
                if (content.p && *content.p == '"')
                    return decode(content, out, cap) ? 1 : -2;
            }
        }
    }
    return 0;
}
