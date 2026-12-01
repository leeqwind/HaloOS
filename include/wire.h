#pragma once
#include "halo.h"
void wire_reset(void);
enum { WIRE_INTERRUPTED = -2 };
// 0 more bytes, 1 terminal event, -1 protocol/model error, WIRE_INTERRUPTED for retry.
int wire_feed(const u8 *data, size_t len);
const char *wire_detail(void);
typedef struct {
    bool tls;
    unsigned port;
    char host[192], path[320], authority[210];
} Url;
bool parse_endpoint(const char *, bool, Url *);
