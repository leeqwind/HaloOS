// Native component harness. The TCP byte queues stand in for e1000/lwIP.
// Requests, history, HTTP, TLS, SSE, input and rendering use the kernel objects.
#include "session.h"
#include "settings.h"
#include "console.h"
#include <time.h>
#include "lwip/tcp.h"
#include "lwip/dns.h"
#include "mbedtls/platform_time.h"
#define API __declspec(dllexport)
// The separate OS fixture exercises the storage worker and its commands.
bool remember_model_key;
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
bool os_command(const char *s) {
    (void)s;
    return false;
}
volatile u64 ticks;
u64 first_frame_ms;
static u32 pixels[1024 * 768];
static struct netif network;
struct netif *netif_default = &network;
static struct tcp_pcb connection;
static u8 outgoing[131072];
static size_t count;
static __declspec(align(16)) u8 heap[16 * 1024 * 1024];
void ifconfig_command(const char *args) { (void)args; }
void ping_command(const char *args) { (void)args; }
const char *network_info(void) {
    return "test TCP transport";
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
struct tcp_pcb *tcp_new(void) {
    memset(&connection, 0, sizeof connection);
    connection.snd_buf = 30000;
    return &connection;
}
void tcp_arg(struct tcp_pcb *p, void *arg) {
    p->callback_arg = arg;
}
void tcp_err(struct tcp_pcb *p, tcp_err_fn fn) {
    p->errf = fn;
}
void tcp_recv(struct tcp_pcb *p, tcp_recv_fn fn) {
    p->recv = fn;
}
void tcp_abort(struct tcp_pcb *p) {
    (void)p;
}
void tcp_recved(struct tcp_pcb *p, u16_t n) {
    (void)p;
    (void)n;
}
err_t tcp_connect(struct tcp_pcb *p, const ip_addr_t *ip, u16_t port, tcp_connected_fn fn) {
    (void)ip;
    (void)port;
    return fn(NULL, p, ERR_OK);
}
err_t tcp_write(struct tcp_pcb *p, const void *data, u16_t n, u8_t flags) {
    (void)p;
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
err_t dns_gethostbyname(const char *name, ip_addr_t *ip, dns_found_callback cb, void *arg) {
    (void)name;
    (void)cb;
    (void)arg;
    ip->addr = 0x0100007f;
    return ERR_OK;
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
    network.ip_addr.addr = 0x0100007f;
    screen = (Display){pixels, 1024, 768, 1024, 1};
    app_start();
}
API void host_key(int k) {
    app_key(k);
}
API void host_scan(unsigned s) {
    int key = decode_scancode(s);
    if (key)
        app_key(key);
}
API void host_command(const char *s) {
    command(s);
}
API void host_poll(void) {
    ticks++;
    model_backend.poll();
}
API void host_input(const u8 *p, unsigned n) {
    struct pbuf b = {0};
    b.len = b.tot_len = (u16_t)n;
    b.payload = (void *)p;
    if (connection.recv)
        connection.recv(NULL, &connection, n ? &b : NULL, ERR_OK);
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
