#pragma once
#include "halo.h"
void wire_reset(void);
enum { WIRE_INTERRUPTED = -2, WIRE_TOOL = 2, JSON_TOOL_ERROR = -3, JSON_TOOL = 3 };
// 0 more bytes, 1 terminal text, -1 protocol/model error, or a WIRE_* result.
int wire_feed(const u8 *data, size_t len);
const char *wire_detail(void);
typedef struct {
    bool tls;
    unsigned port;
    char host[192], path[320], authority[210];
} Url;
bool parse_endpoint(const char *, bool, Url *);
