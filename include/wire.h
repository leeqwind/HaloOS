#pragma once
#include "halo.h"
void wire_reset(void);
// 0 more bytes, 1 verified terminal event, -1 malformed/error; detail is safe to show.
int wire_feed(const u8 *data, size_t len);
const char *wire_detail(void);
typedef struct {
    bool tls;
    unsigned port;
    char host[192], path[320], authority[210];
} Url;
bool parse_endpoint(const char *, bool, Url *);
