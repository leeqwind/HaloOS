#pragma once
#include <stdbool.h>
#include "../sdk/halo.h"
int network_configure(unsigned op, const HaloNetConfig *cfg, HaloInterface *state);
int echo_start(unsigned pid, const char *host, unsigned count, bool ipv6);
int echo_next(unsigned pid, HaloEcho *out);
int echo_stop(void);
void echo_release(unsigned pid);
void wake_input(unsigned pid);
void ping_poll(void);
