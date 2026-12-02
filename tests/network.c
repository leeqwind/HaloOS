// Programmed-I/O boundary for a native e1000 descriptor-ring test.
#include "halo.h"
#include "dns_answers.h"
#include "netdiag.h"
#include "console.h"
#include <windows.h>
void fixture_shell(void);
void fixture_drain(void);
void fixture_heap(void);
bool os_command(const char *);
#define API __declspec(dllexport)
volatile u64 ticks;
unsigned revision;
static u32 *bar;
static unsigned tx_next, rx_next;
unsigned pci_read(unsigned b, unsigned d, unsigned f, unsigned r) {
    if (b != 0 || d != 1 || f != 0)
        return ~0u;
    if (r == 0)
        return 0x100f8086;
    if (r == 16)
        return (unsigned)(uintptr_t)bar;
    return 0;
}
void pci_write(unsigned b, unsigned d, unsigned f, unsigned r, unsigned v) {
    (void)b;
    (void)d;
    (void)f;
    (void)r;
    (void)v;
}
void serial(const char *p) {
    (void)p;
}
void fatal_exception(void) {
    abort();
}
API int nic_setup(void) {
    for (uintptr_t p = 0x20000000; p < 0xf0000000 && !bar; p += 0x1000000)
        bar = VirtualAlloc((void *)p, 65536, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!bar)
        return 0;
    bar[0x5400 / 4] = 0x33221102;
    bar[0x5404 / 4] = 0x80005544;
    bar[8 / 4] = 2;
    fixture_heap();
    fixture_shell();
    network_start();
    return 1;
}
static u8 *ring(unsigned offset) {
    return (u8 *)(uintptr_t)(bar[offset / 4] | ((u64)bar[offset / 4 + 1] << 32));
}
API unsigned nic_take(void *dst) {
    if (tx_next == bar[0x3818 / 4])
        return 0;
    u8 *d = ring(0x3800) + tx_next * 16;
    u16 n;
    memcpy(&n, d + 8, 2);
    memcpy(dst, *(u8 **)d, n);
    d[12] = 1;
    tx_next = (tx_next + 1) % 64;
    return n;
}
API void nic_give(const u8 *src, u16 n) {
    u8 *d = ring(0x2800) + rx_next * 16;
    if (n > 2048 || d[12])
        abort();
    memcpy(*(u8 **)d, src, n);
    memcpy(d + 8, &n, 2);
    d[12] = 3;
    rx_next = (rx_next + 1) % 64;
    network_poll();
    fixture_drain();
}
API void nic_step(void) {
    ticks++;
    network_poll();
    fixture_drain();
}
API const char *nic_address(void) {
    return network_info();
}
API void nic_link(int up) {
    bar[2] = up ? 2 : 0;
    network_poll();
    fixture_drain();
}
API void nic_config(const char *args) {
    char line[512] = "ifconfig ";
    append(line, sizeof line, args);
    os_command(line);
    fixture_drain();
}
API void nic_ping(const char *args) {
    char line[512] = "ping ";
    append(line, sizeof line, args);
    os_command(line);
    fixture_drain();
}
API unsigned nic_lines(void) {
    return console_count;
}
API const char *nic_line(unsigned i) {
    return console_lines[i % CONSOLE_LINES];
}
API const char *nic_dns_answers(const char *host, const char *primary) {
    static char result[DNS_ANSWER_LIMIT * IP6ADDR_STRLEN_MAX];
    ip_addr_t first, answers[DNS_ANSWER_LIMIT];
    result[0] = 0;
    if (ipaddr_aton(primary, &first)) {
        unsigned count = dns_cached_answers(host, &first, answers);
        for (unsigned i = 0; i < count; i++) {
            if (i)
                append(result, sizeof result, " ");
            append(result, sizeof result, ipaddr_ntoa(&answers[i]));
        }
    }
    return result;
}
API void nic_forget_dns(const char *host, const char *primary) {
    ip_addr_t first;
    if (ipaddr_aton(primary, &first))
        dns_forget_answer(host, &first);
}
