// Native component harness. The TCP byte queues stand in for e1000/lwIP.
// Requests, history, HTTP, TLS, SSE, input and rendering use the kernel objects.
#include "dns_answers.h"
#include "process.h"
#include "session.h"
#include "settings.h"
#include "console.h"
#include "wire.h"
#include <time.h>
#include "lwip/tcp.h"
#include "lwip/dns.h"
#include "mbedtls/platform_time.h"
#define API __declspec(dllexport)
// The separate OS fixture exercises the storage worker and its commands.
bool settings_ready(void) {
    return true;
}
bool settings_has_disk(void) {
    return false;
}
const char *settings_status(void) {
    return "Settings in memory only: no mounted /data";
}
void settings_changed(void) {}
void fixture_shell(void);
void fixture_drain(void);
volatile u64 ticks;
u64 first_frame_ms;
static u32 pixels[1024 * 768];
static struct netif network;
struct netif *netif_default = &network;
typedef struct {
    struct tcp_pcb pcb;
    bool in_use;
    tcp_connected_fn connected;
} TestConnection;
static TestConnection connections[2];
static struct tcp_pcb *active_socket;
static bool dns_failure, tcp_pending;
static unsigned dns_scenario, dns_refreshes;
static dns_found_callback pending_dns;
static void *dns_arg;
static u8 outgoing[131072];
static size_t count;
static __declspec(align(16)) u8 heap[16 * 1024 * 1024];
struct netif *netif_find(const char *name) {
    (void)name;
    return NULL;
}
const char *network_info(void) {
    return "test TCP transport";
}
void fatal_exception(void) {
    abort();
}
mbedtls_ms_time_t mbedtls_ms_time(void) {
    return ticks * 10;
}
void mbedtls_platform_zeroize(void *p, size_t n) {
    volatile u8 *b = p;
    while (n--)
        *b++ = 0;
}
struct tm *mbedtls_platform_gmtime_r(const mbedtls_time_t *t, struct tm *out) {
    return gmtime_s(out, t) ? NULL : out;
}
struct tcp_pcb *tcp_new_ip_type(u8_t type) {
    for (unsigned i = 0; i < sizeof connections / sizeof connections[0]; i++) {
        TestConnection *slot = &connections[i];
        if (!slot->in_use) {
            memset(slot, 0, sizeof *slot);
            slot->in_use = true;
            slot->pcb.snd_buf = 30000;
            IP_SET_TYPE_VAL(slot->pcb.local_ip, type);
            return &slot->pcb;
        }
    }
    return NULL;
}
void tcp_arg(struct tcp_pcb *p, void *arg) {
    p->callback_arg = arg;
}
void tcp_err(struct tcp_pcb *p, tcp_err_fn fn) {
    p->errf = fn;
}
void tcp_recv(struct tcp_pcb *p, tcp_recv_fn fn) {
    p->recv = fn;
    if (fn)
        active_socket = p;
}
void tcp_abort(struct tcp_pcb *p) {
    if (active_socket == p)
        active_socket = NULL;
    ((TestConnection *)p)->in_use = false;
}
void tcp_recved(struct tcp_pcb *p, u16_t n) {
    (void)p;
    (void)n;
}
err_t tcp_connect(struct tcp_pcb *p, const ip_addr_t *ip, u16_t port, tcp_connected_fn fn) {
    if (IP_GET_TYPE(&p->local_ip) != IP_GET_TYPE(ip))
        return ERR_RTE;
    (void)port;
    p->remote_ip = *ip;
    ((TestConnection *)p)->connected = fn;
    ip_addr_t unreachable;
    IP_ADDR4(&unreachable, 192, 0, 2, 1);
    if (tcp_pending || (dns_scenario && ip_addr_eq(ip, &unreachable)))
        return ERR_OK;
    return fn(p->callback_arg, p, ERR_OK);
}
err_t tcp_write(struct tcp_pcb *p, const void *data, u16_t n, u8_t flags) {
    if (p != active_socket)
        abort();
    (void)flags;
    if (count + n > sizeof outgoing)
        return ERR_MEM;
    memcpy(outgoing + count, data, n);
    count += n;
    return ERR_OK;
}
err_t tcp_output(struct tcp_pcb *p) {
    (void)p;
    return ERR_OK;
}
err_t dns_gethostbyname_addrtype(const char *name, ip_addr_t *ip, dns_found_callback cb, void *arg,
                                 u8_t type) {
    (void)name;
    if (dns_failure)
        return ERR_VAL;
    if (dns_scenario && type != LWIP_DNS_ADDRTYPE_IPV6) {
        if (dns_scenario == 2 && dns_refreshes) {
            pending_dns = cb;
            dns_arg = arg;
            return ERR_INPROGRESS;
        }
        IP_ADDR4(ip, 192, 0, 2, 1);
        return ERR_OK;
    }
    ip_addr_set_loopback(type == LWIP_DNS_ADDRTYPE_IPV6, ip);
    return ERR_OK;
}
unsigned dns_cached_answers(const char *name, const ip_addr_t *primary,
                            ip_addr_t answers[DNS_ANSWER_LIMIT]) {
    (void)name;
    answers[0] = *primary;
    if (dns_scenario == 1) {
        IP_ADDR4(&answers[1], 192, 0, 2, 2);
        return 2;
    }
    return 1;
}
void dns_forget_answer(const char *name, const ip_addr_t *primary) {
    (void)name;
    (void)primary;
    dns_refreshes++;
}
u16_t pbuf_copy_partial(const struct pbuf *p, void *dst, u16_t n, u16_t off) {
    memcpy(dst, (char *)p->payload + off, n);
    return n;
}
u8_t pbuf_free(struct pbuf *p) {
    (void)p;
    return 1;
}
API size_t host_heap_free(void) {
    return heap_available();
}
API void host_init(void) {
    heap_init(heap, sizeof heap);
    network.flags = NETIF_FLAG_UP | NETIF_FLAG_LINK_UP;
    ip_addr_set_loopback(0, &network.ip_addr);
    screen = (Display){pixels, 1024, 768, 1024, 1};
    fixture_shell();
    app_start();
}
API void host_ipv6_only(int enabled) {
    if (enabled)
        ip_addr_set_zero_ip4(&network.ip_addr);
    else
        ip_addr_set_loopback(0, &network.ip_addr);
    network.ip6_addr_state[0] = enabled ? IP6_ADDR_PREFERRED : IP6_ADDR_INVALID;
}
API int host_endpoint_ok(const char *base) {
    Url parsed;
    return parse_endpoint(base, true, &parsed);
}
API void host_key(int k) {
    app_key(k);
    fixture_drain();
}
API void host_scan(unsigned s) {
    int key = decode_scancode(s);
    if (key)
        app_key(key);
}
API void host_command(const char *s) {
    command(s);
    fixture_drain();
}
API void host_poll(void) {
    ticks++;
    model_backend.poll();
}
API void host_pump_storage(void) {
    fixture_drain();
    storage_poll();
}
API void host_advance(unsigned elapsed_ticks) {
    ticks += elapsed_ticks;
    model_backend.poll();
}
API void host_link(int up) {
    if (up)
        network.flags |= NETIF_FLAG_LINK_UP;
    else
        network.flags &= ~NETIF_FLAG_LINK_UP;
}
API void host_dns_failure(int fail) {
    dns_failure = fail != 0;
}
API void host_dns_scenario(unsigned scenario) {
    dns_scenario = scenario;
    dns_refreshes = 0;
}
API int host_replied_dns(void) {
    if (!pending_dns)
        return 0;
    dns_found_callback cb = pending_dns;
    pending_dns = NULL;
    ip_addr_t ip;
    IP_ADDR4(&ip, 192, 0, 2, 2);
    cb("refresh.fixture.local", &ip, dns_arg);
    return 1;
}
API void host_tcp_pending(int pending) {
    tcp_pending = pending != 0;
}
API void host_reset_connection(void) {
    struct tcp_pcb *p = active_socket;
    if (!p)
        for (unsigned i = 0; i < sizeof connections / sizeof connections[0]; i++)
            if (connections[i].in_use)
                p = &connections[i].pcb;
    if (p && p->errf) {
        tcp_err_fn on_error = p->errf;
        void *arg = p->callback_arg;
        tcp_abort(p);
        on_error(arg, ERR_RST);
    }
}
API unsigned host_open_connections(void) {
    unsigned count = 0;
    for (unsigned i = 0; i < sizeof connections / sizeof connections[0]; i++)
        count += connections[i].in_use;
    return count;
}
API void host_connect_peer(unsigned last_octet) {
    ip_addr_t ip;
    IP_ADDR4(&ip, 192, 0, 2, last_octet);
    for (unsigned i = 0; i < sizeof connections / sizeof connections[0]; i++) {
        TestConnection *slot = &connections[i];
        if (slot->in_use && ip_addr_eq(&slot->pcb.remote_ip, &ip)) {
            slot->connected(slot->pcb.callback_arg, &slot->pcb, ERR_OK);
            return;
        }
    }
}
API void host_input(const u8 *p, unsigned n) {
    struct pbuf b = {0};
    b.len = b.tot_len = (u16_t)n;
    b.payload = (void *)p;
    if (active_socket && active_socket->recv)
        active_socket->recv(NULL, active_socket, n ? &b : NULL, ERR_OK);
}
API unsigned host_take(void *dst) {
    unsigned n = (unsigned)count;
    memcpy(dst, outgoing, n);
    count = 0;
    return n;
}
API const char *host_text(void) {
    return message_count ? history[message_count - 1].text : "";
}
API const char *host_status(void) {
    return info;
}
API const char *host_console(unsigned back) {
    if (back >= console_count || back >= CONSOLE_LINES)
        return NULL;
    return console_lines[(console_count - 1 - back) % CONSOLE_LINES];
}
API const char *host_panel(void) {
    return session_panel();
}
API const char *host_draft(void) {
    return input;
}
API int host_busy(void) {
    return busy;
}
API int host_count(void) {
    return message_count;
}
API const u32 *host_frame(void) {
    app_draw();
    return pixels;
}
