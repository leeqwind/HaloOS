#include "halo.h"
#include "netdiag.h"
#include <intrin.h>
#include "lwip/init.h"
#include "lwip/netif.h"
#include "lwip/timeouts.h"
#include "lwip/dhcp.h"
#include "lwip/etharp.h"
#include "lwip/ethip6.h"
#include "netif/ethernet.h"

enum { RING = 64, FRAME = 2048 };
typedef struct {
    u64 addr;
    u16 len, checksum;
    volatile u8 status;
    u8 errors;
    u16 vlan;
} Rx;
typedef struct {
    u64 addr;
    u16 len;
    u8 cso, cmd;
    volatile u8 status;
    u8 css;
    u16 vlan;
} Tx;
static __declspec(align(128)) Rx rx[RING];
static __declspec(align(128)) Tx tx[RING];
static __declspec(align(16)) u8 receive[RING][FRAME], send_buf[RING][FRAME];
static volatile u32 *regs;
static unsigned rxhead, txhead;
static struct netif iface;
static char netstatus[64] = "NIC not found: choose VMware e1000";
static u8 mac[6];
static u32 reg(unsigned r) {
    return regs[r / 4];
}
static void setreg(unsigned r, u32 v) {
    regs[r / 4] = v;
}
u32_t sys_now(void) {
    return (u32_t)(ticks * 10);
}
unsigned halo_net_rand(void) {
    static unsigned state;
    if (!state)
        state = (unsigned)__rdtsc() | 1;
    state ^= state << 13;
    state ^= state >> 17;
    state ^= state << 5;
    return state;
}
const char *network_info(void) {
    return netstatus;
}
static err_t output(struct netif *net, struct pbuf *p) {
    (void)net;
    if (p->tot_len > FRAME)
        return ERR_BUF;
    Tx *d = &tx[txhead];
    if (!(d->status & 1))
        return ERR_MEM;
    pbuf_copy_partial(p, send_buf[txhead], p->tot_len, 0);
    d->len = p->tot_len;
    d->cmd = 0x0b;
    d->status = 0;
    _ReadWriteBarrier();
    txhead = (txhead + 1) % RING;
    setreg(0x3818, txhead);
    return ERR_OK;
}
static err_t configure(struct netif *n) {
    n->name[0] = 'e';
    n->name[1] = '0';
    n->mtu = 1500;
    n->hwaddr_len = 6;
    memcpy(n->hwaddr, mac, 6);
    n->flags = NETIF_FLAG_BROADCAST | NETIF_FLAG_ETHARP | NETIF_FLAG_ETHERNET | NETIF_FLAG_MLD6;
    n->output = etharp_output;
    n->output_ip6 = ethip6_output;
    n->linkoutput = output;
    return ERR_OK;
}
static void address_changed(struct netif *n) {
    if (!netif_is_link_up(n)) {
        strcpy(netstatus, "Ethernet disconnected");
    } else if (ip4_addr_isany_val(*netif_ip4_addr(n))) {
        strcpy(netstatus, "DHCP: waiting for address");
        for (int i = LWIP_IPV6_NUM_ADDRESSES - 1; i >= 0; i--)
            if (ip6_addr_isvalid(netif_ip6_addr_state(n, i))) {
                strcpy(netstatus, "IPv6 ");
                ip6addr_ntoa_r(netif_ip6_addr(n, i), netstatus + 5, sizeof netstatus - 5);
                break;
            }
    } else {
        strcpy(netstatus, "IPv4 ");
        ip4addr_ntoa_r(netif_ip4_addr(n), netstatus + 5, 20);
    }
    revision++;
}
void network_start(void) {
    lwip_init();
    for (unsigned bus = 0; bus < 256 && !regs; bus++)
        for (unsigned dev = 0; dev < 32; dev++) {
            u32 id = pci_read(bus, dev, 0, 0);
            if (id != 0x100f8086 && id != 0x100e8086)
                continue;
            u32 bar = pci_read(bus, dev, 0, 16);
            if (bar & 1)
                continue;
            u64 address = bar & ~15u;
            if ((bar & 6) == 4)
                address |= (u64)pci_read(bus, dev, 0, 20) << 32;
            if (!address || address >= ((u64)64 << 30))
                continue;
            pci_write(bus, dev, 0, 4, (pci_read(bus, dev, 0, 4) & 65535) | 6);
            regs = (volatile u32 *)(uintptr_t)address;
            break;
        }
    if (!regs) {
        serial("HaloOS: no e1000\r\n");
        return;
    }
    setreg(0xd8, ~0u);
    setreg(0x100, 0);
    setreg(0x400, 0);
    u32 low = reg(0x5400), high = reg(0x5404);
    memcpy(mac, &low, 4);
    memcpy(mac + 4, &high, 2);
    setreg(0x5404, high | 0x80000000);
    setreg(0, reg(0) | 0x40);
    for (unsigned i = 0; i < RING; i++) {
        rx[i].addr = (u64)receive[i];
        tx[i].addr = (u64)send_buf[i];
        tx[i].status = 1;
    }
    setreg(0x2800, (u32)(uintptr_t)rx);
    setreg(0x2804, (u32)((u64)rx >> 32));
    setreg(0x2808, sizeof rx);
    setreg(0x2810, 0);
    setreg(0x2818, RING - 1);
    setreg(0x3800, (u32)(uintptr_t)tx);
    setreg(0x3804, (u32)((u64)tx >> 32));
    setreg(0x3808, sizeof tx);
    setreg(0x3810, 0);
    setreg(0x3818, 0);
    setreg(0x410, 0x0060200a);
    setreg(0x400, (1 << 1) | (1 << 3) | (15 << 4) | (64 << 12));
    // Accept multicast Ethernet frames for IPv6 ND, router advertisements and MLD.
    setreg(0x100, (1 << 1) | (1 << 4) | (1 << 15) | (1 << 26));
    if (!netif_add(&iface, NULL, NULL, NULL, NULL, configure, ethernet_input)) {
        regs = NULL;
        return;
    }
    netif_set_default(&iface);
    netif_set_status_callback(&iface, address_changed);
    netif_set_ip6_autoconfig_enabled(&iface, 1);
    netif_create_ip6_linklocal_address(&iface, 1);
    netif_set_up(&iface);
    if (reg(8) & 2)
        netif_set_link_up(&iface);
    address_changed(&iface);
    dhcp_start(&iface);
}
void network_poll(void) {
    if (regs) {
        bool link = (reg(8) & 2) != 0;
        if (link && !netif_is_link_up(&iface)) {
            netif_set_link_up(&iface);
            address_changed(&iface);
        }
        if (!link && netif_is_link_up(&iface)) {
            netif_set_link_down(&iface);
            address_changed(&iface);
        }
        for (unsigned work = 0; work < RING && (rx[rxhead].status & 1); work++) {
            Rx *d = &rx[rxhead];
            _ReadWriteBarrier();
            if ((d->status & 2) && !d->errors && d->len && d->len <= FRAME) {
                struct pbuf *p = pbuf_alloc(PBUF_RAW, d->len, PBUF_POOL);
                if (p) {
                    if (pbuf_take(p, receive[rxhead], d->len) != ERR_OK ||
                        iface.input(p, &iface) != ERR_OK)
                        pbuf_free(p);
                }
            }
            d->status = 0;
            _ReadWriteBarrier();
            setreg(0x2818, rxhead);
            rxhead = (rxhead + 1) % RING;
        }
    }
    sys_check_timeouts();
    netif_poll_all();
    ping_poll();
}
