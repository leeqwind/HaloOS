// Usage: ifconfig [eth0 [dhcp | static IP MASK [GW [DNS]] | inet6 add/del ADDRESS/64]]
// Help: 省略参数或输入 eth0，查看链路、地址、路由和 DNS。
// Help: eth0 dhcp 获取 IPv4 地址。eth0 static IP MASK [GW [DNS]] 配置静态 IPv4。
// Help: eth0 inet6 add 或 del 管理手动 IPv6 地址，前缀必须为 /64。
// Help: 示例：ifconfig eth0 inet6 add 2001:db8::10/64
// Grant: GRANT_NETWORK
#include "tool.h"
static int field(char dest[64], const char *s) {
    if (strlen(s) >= 64)
        return H_INVALID;
    strcpy(dest, s);
    return 0;
}
int program(unsigned n, const char **v) {
    HaloNetConfig cfg = {0};
    unsigned op = NET_SHOW;
    if (n > 1 && strcmp(v[1], "eth0"))
        return H_INVALID;
    if (n == 3 && !strcmp(v[2], "dhcp"))
        op = NET_DHCP;
    else if (n >= 5 && n <= 7 && !strcmp(v[2], "static")) {
        op = NET_STATIC;
        if (field(cfg.address, v[3]) || field(cfg.mask, v[4]) ||
            (n > 5 && field(cfg.gateway, v[5])) || (n > 6 && field(cfg.dns, v[6])))
            return H_INVALID;
    } else if (n == 5 && !strcmp(v[2], "inet6")) {
        if (!strcmp(v[3], "add"))
            op = NET_V6_ADD;
        else if (!strcmp(v[3], "del"))
            op = NET_V6_DEL;
        else
            return H_INVALID;
        if (field(cfg.address, v[4]))
            return H_INVALID;
        char *suffix = strchr(cfg.address, '/');
        if (!suffix || strcmp(suffix, "/64"))
            return H_INVALID;
        *suffix = 0;
    } else if (n > 2)
        return H_INVALID;
    HaloInterface s;
    int rc = (int)call3(H_NET_CONFIG, op, &cfg, &s);
    if (rc < 0) {
        print(rc == H_NOENT ? "ifconfig: interface or address not found"
                            : "ifconfig: invalid host address, subnet mask, gateway or DNS");
        return rc;
    }
    char line[256] = "eth0  e1000  ";
    strcat(line, s.up ? "UP" : "DOWN");
    strcat(line, s.link ? "  link up  mtu " : "  link down  mtu ");
    format_uint(line, sizeof line, s.mtu);
    print(line);
    const char hex[] = "0123456789abcdef";
    strcpy(line, "  ether ");
    for (unsigned i = 0; i < 6; i++) {
        char pair[] = {hex[s.mac[i] >> 4], hex[s.mac[i] & 15], i < 5 ? ':' : 0, 0};
        strcat(line, pair);
    }
    print(line);
    strcpy(line, "  inet ");
    strcat(line, s.address);
    strcat(line, "  netmask ");
    strcat(line, s.mask);
    strcat(line, "  gateway ");
    strcat(line, s.gateway);
    print(line);
    strcpy(line, s.mode == 2 ? "  static IPv4" : s.mode ? "  DHCP bound" : "  DHCP waiting");
    strcat(line, "  DNS");
    strcat(line, s.dns);
    print(line);
    for (unsigned i = 0; i < s.count; i++) {
        strcpy(line, "  inet6 ");
        strcat(line, s.v6[i].address);
        strcat(line, s.v6[i].kind == 0   ? "  link-local"
                     : s.v6[i].kind == 1 ? "  static"
                                         : "  SLAAC");
        const char *states[] = {"", " (tentative)", " (duplicate)", " (deprecated)"};
        strcat(line, states[s.v6[i].state]);
        print(line);
    }
    return 0;
}
