#pragma once

#include "lwip/ip_addr.h"

enum { DNS_ANSWER_LIMIT = 6 };

// Includes the primary address. Numeric endpoints have no cached alternatives.
unsigned dns_cached_answers(const char *host, const ip_addr_t *primary,
                            ip_addr_t answers[DNS_ANSWER_LIMIT]);
void dns_forget_answer(const char *host, const ip_addr_t *primary);
