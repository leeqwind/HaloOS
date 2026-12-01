#include "netdiag.h"
#include "netaddr.h"
#include "console.h"
#include "lwip/dhcp.h"
#include "lwip/dns.h"
#include "lwip/etharp.h"
#include "lwip/inet_chksum.h"
#include "lwip/prot/icmp.h"
#include "lwip/prot/icmp6.h"
#include "lwip/raw.h"

static bool static_address;
static void show_config(struct netif *n) {
    char line[160] = "eth0  e1000  ";
    append(line, sizeof line, netif_is_up(n) ? "UP" : "DOWN");
    append(line, sizeof line, netif_is_link_up(n) ? "  link up  mtu " : "  link down  mtu ");
    format_uint(line, sizeof line, n->mtu);
    console_line(line);
    static const char hex[] = "0123456789abcdef";
    strcpy(line, "  ether ");
    for (unsigned i = 0; i < n->hwaddr_len; i++) {
        u8 b = n->hwaddr[i];
        char octet[4] = {hex[b >> 4], hex[b & 15], ':', 0};
        if (i + 1 == n->hwaddr_len)
            octet[2] = 0;
        append(line, sizeof line, octet);
    }
    console_line(line);
    strcpy(line, "  inet ");
    append(line, sizeof line, ip4addr_ntoa(netif_ip4_addr(n)));
    append(line, sizeof line, "  netmask ");
    append(line, sizeof line, ip4addr_ntoa(netif_ip4_netmask(n)));
    append(line, sizeof line, "  gateway ");
    append(line, sizeof line, ip4addr_ntoa(netif_ip4_gw(n)));
    console_line(line);
    strcpy(line, static_address             ? "  static IPv4"
                 : dhcp_supplied_address(n) ? "  DHCP bound"
                                            : "  DHCP waiting");
    append(line, sizeof line, "  DNS");
    for (unsigned i = 0; i < DNS_MAX_SERVERS; i++) {
        const ip_addr_t *dns = dns_getserver((u8)i);
        if (!ip_addr_isany(dns)) {
            append(line, sizeof line, " ");
            append(line, sizeof line, ipaddr_ntoa(dns));
        }
    }
    console_line(line);
    for (int i = 0; i < LWIP_IPV6_NUM_ADDRESSES; i++) {
        u8 state = netif_ip6_addr_state(n, i);
        if (ip6_addr_isinvalid(state))
            continue;
        strcpy(line, "  inet6 ");
        append(line, sizeof line, ip6addr_ntoa(netif_ip6_addr(n, i)));
        append(line, sizeof line,
               i == 0                          ? "  link-local"
               : netif_ip6_addr_isstatic(n, i) ? "  static"
                                               : "  SLAAC");
        if (ip6_addr_istentative(state))
            append(line, sizeof line, " (tentative)");
        else if (ip6_addr_isduplicated(state))
            append(line, sizeof line, " (duplicate)");
        else if (state == IP6_ADDR_DEPRECATED)
            append(line, sizeof line, " (deprecated)");
        console_line(line);
    }
}

typedef struct {
    struct icmp_echo_hdr header;
    u32 cookie;
    u8 data[28];
} Echo;
static struct {
    enum { IDLE, RESOLVING, PROBING } phase;
    struct raw_pcb *pcb;
    ip_addr_t target;
    unsigned count, sent, received, min_ms, max_ms, total_ms;
    u64 next_tick, sent_at;
    bool awaiting;
    Echo packet;
} ping;
static uintptr_t generation;

static void finish(const char *reason) {
    if (reason)
        console_line(reason);
    if (ping.phase == PROBING) {
        char line[140] = "";
        format_uint(line, sizeof line, ping.sent);
        append(line, sizeof line, " sent, ");
        format_uint(line, sizeof line, ping.received);
        append(line, sizeof line, " received");
        if (ping.sent) {
            append(line, sizeof line, ", ");
            format_uint(line, sizeof line, (ping.sent - ping.received) * 100 / ping.sent);
            append(line, sizeof line, "% loss");
        }
        console_line(line);
        if (ping.received) {
            strcpy(line, "RTT min/avg/max = ");
            format_uint(line, sizeof line, ping.min_ms);
            append(line, sizeof line, "/");
            format_uint(line, sizeof line, ping.total_ms / ping.received);
            append(line, sizeof line, "/");
            format_uint(line, sizeof line, ping.max_ms);
            append(line, sizeof line, " ms");
            console_line(line);
        }
    }
    if (ping.pcb)
        raw_remove(ping.pcb);
    memset(&ping, 0, sizeof ping);
}
static const char *spaces(const char *s) {
    while (*s == ' ')
        s++;
    return s;
}
static bool ipv4_arg(const char **args, ip4_addr_t *addr) {
    char word[16];
    unsigned n = 0;
    const char *s = *args;
    while (*s && *s != ' ') {
        if (n + 1 >= sizeof word)
            return false;
        word[n++] = *s++;
    }
    word[n] = 0;
    *args = spaces(s);
    return n && ip4addr_aton(word, addr) && !strcmp(word, ip4addr_ntoa(addr));
}
static bool host_address(u32 addr) {
    return addr >> 24 && addr >> 24 != 127 && addr >> 24 < 224;
}
static bool subnet_endpoint(u32 ip, u32 hosts) {
    return hosts < 2 || ((ip & hosts) != 0 && (ip & hosts) != hosts);
}
static void config_usage(void) {
    console_line("ifconfig [eth0] | ifconfig eth0 dhcp | ifconfig eth0 static IP MASK [GW [DNS]]");
    console_line("ifconfig eth0 inet6 add|del ADDRESS/64");
}
static void configure_v6(struct netif *n, const char *args) {
    bool add = !strncmp(args, "add ", 4);
    if (!add && strncmp(args, "del ", 4)) {
        config_usage();
        return;
    }
    args = spaces(args + 4);
    const char *suffix = strchr(args, '/');
    char literal[48] = "";
    if (!suffix || strcmp(suffix, "/64") || (size_t)(suffix - args) >= sizeof literal) {
        config_usage();
        return;
    }
    memcpy(literal, args, suffix - args);
    ip6_addr_t addr;
    if (!ipv6_literal(literal, &addr) || ip6_addr_isany(&addr) || ip6_addr_isloopback(&addr) ||
        ip6_addr_ismulticast(&addr) || ip6_addr_islinklocal(&addr) ||
        ip6_addr_isipv4mappedipv6(&addr)) {
        console_line("ifconfig: expected a unicast IPv6 /64 address");
        return;
    }
    s8_t slot = netif_get_ip6_addr_match(n, &addr);
    if (add && slot < 0) {
        if (netif_add_ip6_address(n, &addr, &slot) != ERR_OK) {
            console_line("ifconfig: no free IPv6 address slot");
            return;
        }
        netif_ip6_addr_set_valid_life(n, slot, IP6_ADDR_LIFE_STATIC);
        netif_ip6_addr_set_pref_life(n, slot, IP6_ADDR_LIFE_STATIC);
    } else if (!add) {
        if (slot <= 0 || !netif_ip6_addr_isstatic(n, slot)) {
            console_line("ifconfig: static IPv6 address not found");
            return;
        }
        netif_ip6_addr_set_state(n, slot, IP6_ADDR_INVALID);
    }
    show_config(n);
}
void ifconfig_command(const char *args) {
    struct netif *n = netif_default;
    if (!n) {
        console_line("eth0: no e1000 interface");
        return;
    }
    if (!*args || !strcmp(args, "eth0")) {
        show_config(n);
        return;
    }
    if (strncmp(args, "eth0 ", 5)) {
        config_usage();
        return;
    }
    args = spaces(args + 5);
    if (!strncmp(args, "inet6 ", 6)) {
        configure_v6(n, spaces(args + 6));
        return;
    }
    bool dhcp = !strcmp(args, "dhcp");
    ip4_addr_t addr = {0}, mask = {0}, gw = {0}, dns = {0};
    if (!dhcp) {
        if (strncmp(args, "static ", 7)) {
            config_usage();
            return;
        }
        args = spaces(args + 7);
        if (!ipv4_arg(&args, &addr) || !ipv4_arg(&args, &mask) ||
            (*args && !ipv4_arg(&args, &gw)) || (*args && !ipv4_arg(&args, &dns)) || *args) {
            config_usage();
            return;
        }
        u32 ip = lwip_ntohl(addr.addr), hosts = ~lwip_ntohl(mask.addr),
            router = lwip_ntohl(gw.addr);
        if (!mask.addr || (hosts & (hosts + 1)) || !host_address(ip) ||
            !subnet_endpoint(ip, hosts) ||
            (router && (!host_address(router) || !subnet_endpoint(router, hosts) || router == ip ||
                        ((router ^ ip) & ~hosts))) ||
            (dns.addr && !host_address(lwip_ntohl(dns.addr)))) {
            console_line("ifconfig: invalid host address, subnet mask, gateway or DNS");
            return;
        }
    }
    if (dhcp && !static_address && dhcp_supplied_address(n)) {
        show_config(n);
        return;
    }
    if (ping.phase != IDLE)
        finish("ping: interface configuration changed");
    ip4_addr_t old_ip = *netif_ip4_addr(n), old_mask = *netif_ip4_netmask(n),
               old_gw = *netif_ip4_gw(n);
    dhcp_release_and_stop(n);
    etharp_cleanup_netif(n);
    netif_set_addr(n, &addr, &mask, &gw);
    if (dhcp && dhcp_start(n) != ERR_OK) {
        if (static_address)
            netif_set_addr(n, &old_ip, &old_mask, &old_gw);
        console_line("ifconfig: could not start DHCP");
        return;
    }
    static_address = !dhcp;
    ip_addr_t servers[DNS_MAX_SERVERS] = {0};
    unsigned count = 0;
    if (dns.addr) {
        ip_addr_copy_from_ip4(servers[count], dns);
        count++;
    }
    for (unsigned i = 0; i < DNS_MAX_SERVERS && count < DNS_MAX_SERVERS; i++)
        if (IP_IS_V6(dns_getserver((u8)i)) && !ip_addr_isany(dns_getserver((u8)i)))
            servers[count++] = *dns_getserver((u8)i);
    for (unsigned i = 0; i < DNS_MAX_SERVERS; i++)
        dns_setserver((u8)i, &servers[i]);
    show_config(n);
}
static u8_t receive_echo(void *arg, struct raw_pcb *pcb, struct pbuf *p, const ip_addr_t *src) {
    (void)arg;
    (void)pcb;
    if (!ping.awaiting || ticks >= ping.next_tick || !ip_addr_eq(src, &ping.target))
        return 0;
    unsigned offset = ip_current_header_tot_len();
    Echo reply;
    bool v6 = IP_IS_V6(src);
    if (p->tot_len != offset + sizeof reply ||
        pbuf_copy_partial(p, &reply, sizeof reply, (u16)offset) != sizeof reply ||
        reply.header.type != (v6 ? ICMP6_TYPE_EREP : ICMP_ER) || reply.header.code ||
        reply.header.id != ping.packet.header.id ||
        reply.header.seqno != ping.packet.header.seqno || reply.cookie != ping.packet.cookie ||
        memcmp(reply.data, ping.packet.data, sizeof reply.data))
        return 0;
    struct pbuf body = {0};
    body.payload = &reply;
    body.len = body.tot_len = sizeof reply;
    if (v6 ? ip6_chksum_pseudo(&body, IP6_NEXTH_ICMP6, sizeof reply, ip_2_ip6(src),
                               ip6_current_dest_addr())
           : inet_chksum(&reply, sizeof reply))
        return 0;
    unsigned ms = (unsigned)(ticks - ping.sent_at) * 10;
    if (!ping.received || ms < ping.min_ms)
        ping.min_ms = ms;
    if (ms > ping.max_ms)
        ping.max_ms = ms;
    ping.total_ms += ms;
    ping.received++;
    ping.awaiting = false;
    char line[100] = "Reply from ";
    append(line, sizeof line, ipaddr_ntoa(src));
    append(line, sizeof line, "  seq=");
    format_uint(line, sizeof line, ping.sent);
    append(line, sizeof line, "  time=");
    format_uint(line, sizeof line, ms);
    append(line, sizeof line, " ms");
    console_line(line);
    pbuf_free(p);
    return 1;
}
static void resolved(const char *name, const ip_addr_t *addr, void *tag) {
    (void)name;
    if ((uintptr_t)tag != generation || ping.phase != RESOLVING)
        return;
    if (!addr || ip_addr_isany(addr) || ip_addr_ismulticast(addr) ||
        (netif_default && ip_addr_isbroadcast(addr, netif_default))) {
        finish("ping: expected a unicast IP address or resolvable host");
        return;
    }
    ping.target = *addr;
    bool v6 = IP_IS_V6(addr);
    if (v6 && netif_default)
        ip6_addr_assign_zone(ip_2_ip6(&ping.target), IP6_UNICAST, netif_default);
    ping.pcb = raw_new_ip_type(IP_GET_TYPE(addr), v6 ? IP6_NEXTH_ICMP6 : IP_PROTO_ICMP);
    if (!ping.pcb) {
        finish("ping: no ICMP control block available");
        return;
    }
    if (!ip_addr_isloopback(addr))
        raw_bind_netif(ping.pcb, netif_default);
    raw_recv(ping.pcb, receive_echo, NULL);
    if (v6) {
        ping.pcb->chksum_reqd = 1;
        ping.pcb->chksum_offset = offsetof(struct icmp_echo_hdr, chksum);
    }
    ping.packet.header.type = v6 ? ICMP6_TYPE_EREQ : ICMP_ECHO;
    ping.packet.header.id = lwip_htons((u16)generation);
    ping.packet.cookie = LWIP_RAND();
    ping.next_tick = ticks;
    ping.phase = PROBING;
    char line[100] = "PING ";
    append(line, sizeof line, ipaddr_ntoa(addr));
    append(line, sizeof line, "  32 data bytes");
    console_line(line);
}
void ping_command(const char *args) {
    if (!strcmp(args, "stop")) {
        if (ping.phase == IDLE)
            console_line("ping: idle");
        else
            finish("ping: stopped");
        return;
    }
    if (ping.phase != IDLE) {
        console_line("ping: already running. Use ping stop.");
        return;
    }
    unsigned count = 4;
    bool v6 = false;
    while (*args == '-') {
        if (!strncmp(args, "-6 ", 3)) {
            v6 = true;
            args = spaces(args + 3);
            continue;
        }
        if (strncmp(args, "-c ", 3))
            break;
        args += 3;
        while (*args == ' ')
            args++;
        count = 0;
        while (*args >= '0' && *args <= '9' && count <= 16)
            count = count * 10 + (*args++ - '0');
        if (*args != ' ')
            count = 0;
        while (*args == ' ')
            args++;
        if (!count || count > 16)
            break;
    }
    if (!count || count > 16 || !*args || *args == '-' || strchr(args, ' ') ||
        strlen(args) >= DNS_MAX_NAME_LENGTH) {
        console_line("Usage: ping [-6] [-c 1..16] HOST | ping stop");
        return;
    }
    ip_addr_t addr;
    if (!network_ready(netif_default) && !(ipaddr_aton(args, &addr) && ip_addr_isloopback(&addr))) {
        console_line("ping: no active IP interface. Check ifconfig.");
        return;
    }
    ping.phase = RESOLVING;
    ping.count = count;
    ping.next_tick = ticks + 1000;
    generation++;
    err_t err = network_lookup(args, v6, &addr, resolved, (void *)generation);
    if (err == ERR_OK)
        resolved(args, &addr, (void *)generation);
    else if (err != ERR_INPROGRESS)
        finish("ping: DNS lookup failed");
    else
        console_line("ping: resolving host...");
}
void ping_poll(void) {
    if (ping.phase == IDLE)
        return;
    bool local = ping.phase == PROBING && ip_addr_isloopback(&ping.target);
    if (!local &&
        (!network_ready(netif_default) || (ping.phase == PROBING && IP_IS_V4(&ping.target) &&
                                           ip4_addr_isany_val(*netif_ip4_addr(netif_default))))) {
        finish("ping: link or IP address lost");
        return;
    }
    if (ping.phase == PROBING && ping.sent == ping.count && !ping.awaiting) {
        finish(NULL);
        return;
    }
    if (ticks < ping.next_tick)
        return;
    if (ping.phase == RESOLVING) {
        finish("ping: DNS lookup timed out");
        return;
    }
    if (ping.awaiting) {
        char line[60] = "Request timed out  seq=";
        format_uint(line, sizeof line, ping.sent);
        console_line(line);
        ping.awaiting = false;
    }
    if (ping.sent == ping.count) {
        finish(NULL);
        return;
    }
    Echo *e = &ping.packet;
    e->header.seqno = lwip_htons((u16)(ping.sent + 1));
    e->header.chksum = 0;
    if (IP_IS_V4(&ping.target))
        e->header.chksum = inet_chksum(e, sizeof *e);
    struct pbuf *p = pbuf_alloc(PBUF_IP, sizeof *e, PBUF_RAM);
    err_t err = p ? pbuf_take(p, e, sizeof *e) : ERR_MEM;
    if (err == ERR_OK)
        err = raw_sendto(ping.pcb, p, &ping.target);
    if (p)
        pbuf_free(p);
    if (err != ERR_OK) {
        finish("ping: cannot send ICMP request");
        return;
    }
    ping.sent++;
    ping.awaiting = true;
    ping.sent_at = ticks;
    ping.next_tick = ping.sent_at + 100;
}
