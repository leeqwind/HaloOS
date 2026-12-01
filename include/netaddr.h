#pragma once
#include "halo.h"
#include "lwip/dns.h"
#include "lwip/netif.h"

bool ipv6_literal(const char *text, ip6_addr_t *address);
bool network_ready(const struct netif *n);
err_t network_lookup(const char *host, bool ipv6_only, ip_addr_t *address, dns_found_callback found,
                     void *arg);
