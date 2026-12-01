#include "netaddr.h"
bool network_ready(const struct netif *n) {
    if (!n || !netif_is_up(n) || !netif_is_link_up(n))
        return false;
    if (!ip4_addr_isany_val(*netif_ip4_addr(n)))
        return true;
    for (int i = 0; i < LWIP_IPV6_NUM_ADDRESSES; i++)
        if (ip6_addr_isvalid(netif_ip6_addr_state(n, i)))
            return true;
    return false;
}
err_t network_lookup(const char *host, bool ipv6_only, ip_addr_t *address, dns_found_callback found,
                     void *arg) {
    if (strchr(host, ':')) {
        char literal[48];
        const char *zone = strchr(host, '%');
        if (zone) {
            size_t len = (size_t)(zone - host);
            if (strcmp(zone, "%eth0") || len >= sizeof literal)
                return ERR_ARG;
            memcpy(literal, host, len);
            literal[len] = 0;
            host = literal;
        }
        IP_SET_TYPE_VAL(*address, IPADDR_TYPE_V6);
        if (!ipv6_literal(host, ip_2_ip6(address)) ||
            (zone && !ip6_addr_islinklocal(ip_2_ip6(address))))
            return ERR_ARG;
        if (netif_default)
            ip6_addr_assign_zone(ip_2_ip6(address), IP6_UNICAST, netif_default);
        return ERR_OK;
    }
    ip4_addr_t v4;
    if (ip4addr_aton(host, &v4)) {
        if (ipv6_only || (!ip4_addr_isloopback(&v4) &&
                          (!netif_default || ip4_addr_isany_val(*netif_ip4_addr(netif_default)))))
            return ERR_RTE;
        ip_addr_copy_from_ip4(*address, v4);
        return ERR_OK;
    }
    u8 type = ipv6_only || ip4_addr_isany_val(*netif_ip4_addr(netif_default))
                  ? LWIP_DNS_ADDRTYPE_IPV6
                  : LWIP_DNS_ADDRTYPE_IPV4_IPV6;
    return dns_gethostbyname_addrtype(host, address, found, arg, type);
}
