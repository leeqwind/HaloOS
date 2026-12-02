"""Keep bounded answer sets in the pinned lwIP DNS resolver."""


def keep_dns_answers(source):
    replacements = (
        ('#include "lwip/dns.h"', '#include "lwip/dns.h"\n#include "dns_answers.h"', 1),
        (
            "  ip_addr_t ipaddr;\n  u16_t txid;",
            "  ip_addr_t ipaddr;\n"
            "  ip_addr_t alternates[DNS_ANSWER_LIMIT - 1];\n"
            "  u8_t alternate_count;\n"
            "  u16_t txid;",
            1,
        ),
        (
            "/**\n * Receive input function for DNS response packets",
            '#include "lwip_dns_answers.inc"\n\n'
            "/**\n * Receive input function for DNS response packets",
            1,
        ),
        (
            "            /* skip answer resource record's host name */",
            "            u16_t owner = res_idx;\n"
            "            /* skip answer resource record's host name */",
            1,
        ),
        (
            "                  pbuf_free(p);\n"
            "                  /* handle correct response */\n"
            "                  dns_correct_response(i, lwip_ntohl(ans.ttl));",
            "                  u32_t ttl = dns_collect_answers(entry, p, &ans, owner, res_idx,\n"
            "                                                   (u16_t)(nanswers - 1));\n"
            "                  pbuf_free(p);\n"
            "                  /* handle correct response */\n"
            "                  dns_correct_response(i, ttl);",
            2,
        ),
    )
    for old, new, count in replacements:
        if source.count(old) != count:
            raise ValueError(f"unexpected lwIP DNS source near {old.splitlines()[0]!r}")
        source = source.replace(old, new)
    return source
