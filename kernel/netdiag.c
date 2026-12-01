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
static void snapshot(struct netif *n, HaloInterface *v) {
    v->up = netif_is_up(n);
    v->link = netif_is_link_up(n);
    v->mtu = n->mtu;
    memcpy(v->mac, n->hwaddr, 6);
    strcpy(v->address, ip4addr_ntoa(netif_ip4_addr(n)));
    strcpy(v->mask, ip4addr_ntoa(netif_ip4_netmask(n)));
    strcpy(v->gateway, ip4addr_ntoa(netif_ip4_gw(n)));
    v->mode = static_address ? 2 : dhcp_supplied_address(n) ? 1 : 0;
    for (unsigned i = 0; i < DNS_MAX_SERVERS; i++) {
        const ip_addr_t *a = dns_getserver((u8)i);
        if (!ip_addr_isany(a)) {
            append(v->dns, sizeof v->dns, " ");
            append(v->dns, sizeof v->dns, ipaddr_ntoa(a));
        }
    }
    for (unsigned i = 0; i < LWIP_IPV6_NUM_ADDRESSES && v->count < 8; i++) {
        u8 state = netif_ip6_addr_state(n, i);
        if (ip6_addr_isinvalid(state))
            continue;
        unsigned j = v->count++;
        strcpy(v->v6[j].address, ip6addr_ntoa(netif_ip6_addr(n, i)));
        v->v6[j].kind = !i ? 0 : netif_ip6_addr_isstatic(n, i) ? 1 : 2;
        v->v6[j].state = ip6_addr_istentative(state)    ? 1
                         : ip6_addr_isduplicated(state) ? 2
                         : state == IP6_ADDR_DEPRECATED ? 3
                                                        : 0;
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
    unsigned count, sent;
    u64 next_tick, sent_at;
    bool awaiting;
    Echo packet;
} ping;
static uintptr_t generation;

static unsigned owner, head, queued;
static HaloEcho events[40]; // A maximum of 16 sends and 16 replies per accepted operation.
static void event(unsigned kind, unsigned seq, unsigned ms, const char *detail) {
    if (queued >= 40)
        return;
    HaloEcho *e = events + (head + queued++) % 40;
    *e = (HaloEcho){kind, seq, ms};
    if (detail)
        append(e->detail, sizeof e->detail, detail);
    wake_input(owner);
}
static void finish(const char *reason) {
    if (reason)
        event(ECHO_ERROR, ping.sent, 0, reason);
    event(ECHO_DONE, ping.sent, 0, NULL);
    if (ping.pcb)
        raw_remove(ping.pcb);
    memset(&ping, 0, sizeof ping);
}
void echo_release(unsigned pid) {
    if (pid != owner)
        return;
    if (ping.phase != IDLE)
        finish(NULL);
    owner = head = queued = 0;
}
int echo_next(unsigned pid, HaloEcho *out) {
    if (pid != owner)
        return H_DENIED;
    if (!queued)
        return 0;
    *out = events[head];
    head = (head + 1) % 40;
    queued--;
    if (out->kind == ECHO_DONE)
        owner = 0;
    return 1;
}
int echo_stop(void) {
    if (!owner)
        return H_NOENT;
    if (ping.phase != IDLE)
        finish("ping: stopped");
    return 0;
}
static bool host_address(u32 addr) {
    return addr >> 24 && addr >> 24 != 127 && addr >> 24 < 224;
}
static bool subnet_endpoint(u32 ip, u32 hosts) {
    return hosts < 2 || ((ip & hosts) != 0 && (ip & hosts) != hosts);
}
static int configure_v6(struct netif *n, bool add, const char *literal) {
    ip6_addr_t addr;
    if (!ipv6_literal(literal, &addr) || ip6_addr_isany(&addr) || ip6_addr_isloopback(&addr) ||
        ip6_addr_ismulticast(&addr) || ip6_addr_islinklocal(&addr) ||
        ip6_addr_isipv4mappedipv6(&addr)) {
        return H_INVALID;
    }
    s8_t slot = netif_get_ip6_addr_match(n, &addr);
    if (add && slot < 0) {
        if (netif_add_ip6_address(n, &addr, &slot) != ERR_OK) {
            return H_LIMIT;
        }
        netif_ip6_addr_set_valid_life(n, slot, IP6_ADDR_LIFE_STATIC);
        netif_ip6_addr_set_pref_life(n, slot, IP6_ADDR_LIFE_STATIC);
    } else if (!add) {
        if (slot <= 0 || !netif_ip6_addr_isstatic(n, slot)) {
            return H_NOENT;
        }
        netif_ip6_addr_set_state(n, slot, IP6_ADDR_INVALID);
    }
    return 0;
}
static bool ipv4(const char *s, ip4_addr_t *addr) {
    return ip4addr_aton(s, addr) && !strcmp(s, ip4addr_ntoa(addr));
}
int network_configure(unsigned op, const HaloNetConfig *cfg, HaloInterface *state) {
    struct netif *n = netif_default;
    if (!n)
        return H_NOENT;
    if (op == NET_SHOW) {
        snapshot(n, state);
        return 0;
    }
    if (op == NET_V6_ADD || op == NET_V6_DEL) {
        int rc = configure_v6(n, op == NET_V6_ADD, cfg->address);
        if (!rc)
            snapshot(n, state);
        return rc;
    }
    bool dhcp = op == NET_DHCP;
    ip4_addr_t addr = {0}, mask = {0}, gw = {0}, dns = {0};
    if (!dhcp) {
        if (op != NET_STATIC || !ipv4(cfg->address, &addr) || !ipv4(cfg->mask, &mask) ||
            (*cfg->gateway && !ipv4(cfg->gateway, &gw)) || (*cfg->dns && !ipv4(cfg->dns, &dns)))
            return H_INVALID;
        u32 ip = lwip_ntohl(addr.addr), hosts = ~lwip_ntohl(mask.addr),
            router = lwip_ntohl(gw.addr);
        if (!mask.addr || (hosts & (hosts + 1)) || !host_address(ip) ||
            !subnet_endpoint(ip, hosts) ||
            (router && (!host_address(router) || !subnet_endpoint(router, hosts) || router == ip ||
                        ((router ^ ip) & ~hosts))) ||
            (dns.addr && !host_address(lwip_ntohl(dns.addr)))) {
            return H_INVALID;
        }
    }
    if (dhcp && !static_address && dhcp_supplied_address(n)) {
        snapshot(n, state);
        return 0;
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
        return H_IOERR;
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
    snapshot(n, state);
    return 0;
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
    ping.awaiting = false;
    event(ECHO_REPLY, ping.sent, ms, ipaddr_ntoa(src));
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
    event(ECHO_TARGET, 0, 0, ipaddr_ntoa(addr));
}
int echo_start(unsigned pid, const char *args, unsigned count, bool v6) {
    if (owner)
        return H_BUSY;
    if (!pid || !count || count > 16 || !*args || strchr(args, ' ') ||
        strlen(args) >= DNS_MAX_NAME_LENGTH)
        return H_INVALID;
    ip_addr_t addr;
    if (!network_ready(netif_default) && !(ipaddr_aton(args, &addr) && ip_addr_isloopback(&addr))) {
        return H_NOENT;
    }
    owner = pid;
    head = queued = 0;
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
        event(ECHO_RESOLVING, 0, 0, NULL);
    return 0;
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
        event(ECHO_TIMEOUT, ping.sent, 0, NULL);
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
