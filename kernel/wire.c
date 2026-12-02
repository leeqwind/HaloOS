#include "wire.h"
#include "context.h"
#include "extensions.h"
#include "netaddr.h"
static char line[256 * 1024], event[256 * 1024], delta[32768], detail[256];
static size_t line_len, event_len, header_bytes;
static unsigned http_status;
static bool headers, chunked, have_status, got_type;
static enum { CHUNK_SIZE, CHUNK_DATA, CHUNK_CR, CHUNK_LF, TRAILER } chunk_state;
static u64 chunk_left;
static char chunk_line[128];
static unsigned chunk_pos;
const char *wire_detail(void) {
    return detail;
}
void wire_reset(void) {
    line_len = event_len = header_bytes = 0;
    http_status = 0;
    headers = true;
    chunked = have_status = got_type = false;
    chunk_state = CHUNK_SIZE;
    chunk_left = chunk_pos = 0;
    detail[0] = 0;
    json_tool_reset();
}
static int fail(const char *s) {
    detail[0] = 0;
    append(detail, sizeof detail, s);
    return -1;
}
static bool starts_icase(const char *s, const char *prefix) {
    while (*prefix) {
        int c = (u8)*s++;
        if (c >= 'A' && c <= 'Z')
            c += 32;
        if (c != *prefix++)
            return false;
    }
    return true;
}
bool parse_endpoint(const char *base, bool response_mode, Url *u) {
    memset(u, 0, sizeof *u);
    if (!strncmp(base, "https://", 8)) {
        u->tls = true;
        base += 8;
    } else if (!strncmp(base, "http://", 7))
        base += 7;
    else
        return false;
    for (const char *p = base; *p; p++)
        if ((u8)*p <= 32 || (u8)*p >= 127 || strchr("@?#\\", *p))
            return false;
    const char *slash = strchr(base, '/');
    size_t n = slash ? (size_t)(slash - base) : strlen(base);
    if (!n || n >= sizeof u->authority)
        return false;
    memcpy(u->authority, base, n);
    bool bracketed = u->authority[0] == '[';
    const char *host = bracketed ? u->authority + 1 : u->authority;
    const char *end = strchr(host, bracketed ? ']' : ':');
    if (bracketed && !end)
        return false;
    size_t hostlen = end ? (size_t)(end - host) : n;
    if (!hostlen || hostlen >= sizeof u->host)
        return false;
    memcpy(u->host, host, hostlen);
    const char *port = end;
    if (bracketed) {
        ip6_addr_t address;
        if (!ipv6_literal(u->host, &address) || (end[1] && end[1] != ':'))
            return false;
        port = end[1] ? end + 1 : NULL;
    } else {
        for (const char *p = u->host; *p; p++)
            if (!((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') ||
                  (*p >= '0' && *p <= '9') || *p == '.' || *p == '-'))
                return false;
    }
    u->port = u->tls ? 443 : 80;
    if (port) {
        u->port = 0;
        while (*++port) {
            if (*port < '0' || *port > '9')
                return false;
            u->port = u->port * 10 + *port - '0';
            if (u->port > 65535)
                return false;
        }
        if (!u->port)
            return false;
    }
    if (slash && strlen(slash) >= sizeof u->path - 22)
        return false;
    strcpy(u->path, slash ? slash : "");
    size_t size = strlen(u->path);
    while (size && u->path[size - 1] == '/')
        u->path[--size] = 0;
    if (!size)
        strcpy(u->path, "/v1");
    const char *routes[] = {"/responses", "/chat/completions"};
    for (unsigned i = 0; i < 2; i++) {
        size_t n = strlen(routes[i]);
        if (size >= n && !strcmp(u->path + size - n, routes[i])) {
            u->path[size - n] = 0;
            break;
        }
    }
    strcat(u->path, routes[response_mode ? 0 : 1]);
    return true;
}
static int sse_byte(u8 ch) {
    if (ch == 0)
        return fail("NUL in SSE");
    if (ch != '\n') {
        if (line_len + 1 >= sizeof line)
            return fail("SSE line too long");
        line[line_len++] = ch;
        return 0;
    }
    if (line_len && line[line_len - 1] == '\r')
        line_len--;
    line[line_len] = 0;
    if (!line_len && event_len) {
        event[event_len - 1] = 0;
        event_len = 0;
        bool tools = extensions_tool() && !extensions_exchange() && !context_is_compacting();
        int r = json_event(event, responses, tools, delta, sizeof delta);
        if (r == 1) {
            reply_delta(delta);
            return 0;
        }
        if (r == -1)
            return fail(delta);
        if (r == -2)
            return fail("Malformed JSON stream");
        if (r == JSON_TOOL_ERROR)
            return fail("Invalid or unexpected local tool call");
        if (r == JSON_TOOL)
            return WIRE_TOOL;
        return r == 2;
    }
    if (!strncmp(line, "data:", 5)) {
        char *p = line + 5;
        if (*p == ' ')
            p++;
        size_t n = strlen(p);
        if (event_len + n + 2 > sizeof event)
            return fail("SSE event too large");
        memcpy(event + event_len, p, n);
        event_len += n;
        event[event_len++] = '\n';
    }
    line_len = 0;
    return 0;
}
static int body_byte(u8 ch) {
    if (!chunked)
        return sse_byte(ch);
    switch (chunk_state) {
    case CHUNK_SIZE:
        if (ch != '\n') {
            if (chunk_pos + 1 >= sizeof chunk_line)
                return fail("Chunk header too long");
            chunk_line[chunk_pos++] = ch;
            return 0;
        }
        chunk_line[chunk_pos] = 0;
        chunk_left = 0;
        unsigned i = 0;
        for (; i < chunk_pos && chunk_line[i] != ';' && chunk_line[i] != '\r'; i++) {
            int c = chunk_line[i];
            if (c >= '0' && c <= '9')
                c -= '0';
            else if ((c | 32) >= 'a' && (c | 32) <= 'f')
                c = (c | 32) - 'a' + 10;
            else
                return fail("Invalid HTTP chunk");
            if (chunk_left > 0xfffffffu)
                return fail("HTTP chunk too large");
            chunk_left = chunk_left * 16 + c;
        }
        if (!i)
            return fail("Missing chunk size");
        chunk_pos = 0;
        chunk_state = chunk_left ? CHUNK_DATA : TRAILER;
        return 0;
    case CHUNK_DATA:
        if (--chunk_left == 0)
            chunk_state = CHUNK_CR;
        return sse_byte(ch);
    case CHUNK_CR:
        if (ch != '\r')
            return fail("Invalid HTTP chunk delimiter");
        chunk_state = CHUNK_LF;
        return 0;
    case CHUNK_LF:
        if (ch != '\n')
            return fail("Invalid HTTP chunk delimiter");
        chunk_state = CHUNK_SIZE;
        return 0;
    default:
        strcpy(detail, "Stream ended before model completed");
        return WIRE_INTERRUPTED;
    }
}
int wire_feed(const u8 *buf, size_t len) {
    for (size_t i = 0; i < len; i++) {
        u8 ch = buf[i];
        if (!headers) {
            int r = body_byte(ch);
            if (r)
                return r;
            continue;
        }
        if (++header_bytes > 32768 || ch == 0)
            return fail("Invalid HTTP headers");
        if (ch != '\n') {
            line[line_len++] = ch;
            continue;
        }
        if (line_len && line[line_len - 1] == '\r')
            line_len--;
        line[line_len] = 0;
        if (!have_status) {
            if (line_len < 12 || strncmp(line, "HTTP/1.", 7) || line[8] != ' ' ||
                line[9] < '0' || line[9] > '9' || line[10] < '0' || line[10] > '9' ||
                line[11] < '0' || line[11] > '9')
                return fail("Invalid HTTP status");
            http_status = (line[9] - '0') * 100 + (line[10] - '0') * 10 + line[11] - '0';
            have_status = true;
            if (http_status != 200) {
                strcpy(detail, "HTTP ");
                format_uint(detail, sizeof detail, http_status);
                if (http_status == 408 || http_status == 502 || http_status == 503 ||
                    http_status == 504)
                    return WIRE_INTERRUPTED;
                return -1;
            }
        } else if (!line_len) {
            if (!got_type)
                return fail("Expected text/event-stream");
            headers = false;
        } else if (starts_icase(line, "transfer-encoding:")) {
            char *p = line + 18;
            while (*p == ' ' || *p == '\t')
                p++;
            if (!starts_icase(p, "chunked"))
                return fail("Unsupported transfer encoding");
            chunked = true;
        } else if (starts_icase(line, "content-type:")) {
            char *p = line + 13;
            while (*p == ' ' || *p == '\t')
                p++;
            got_type = starts_icase(p, "text/event-stream");
        }
        line_len = 0;
    }
    return 0;
}
