// Diskless kernel fixture. Execute the actual shell and tool HPXs on every user slice.
#include "process.h"
#include "power.h"
#include "session.h"
#include "netdiag.h"
#include "settings.h"
#include <stdio.h>
#define CHECK(x)                                                                                   \
    do {                                                                                           \
        if (!(x)) {                                                                                \
            fprintf(stderr, "guest CPU: %s\n", #x);                                                \
            abort();                                                                               \
        }                                                                                          \
    } while (0)
#include "guest_cpu.h"
u64 gdt[7], trap_table[32];
void load_task_register(void) {}
void user_syscall(void) {}
void set_trap(unsigned n, void (*fn)(void), bool user) {}
void user_enter(UserFrame *f, void *fx, u64 root) {
    execute_hpx((Task *)((u8 *)f - offsetof(Task, frame)));
}
BlockDisk disks[DISKS];
unsigned disk_count;
DWORD get_fattime(void) {
    return 0x58210000;
}
void storage_probe(void) {}
bool block_io(unsigned d, u64 l, unsigned n, void *buf, bool write) {
    return false;
}
bool block_flush(unsigned d) {
    return false;
}
void settings_load(void) {}
bool settings_writeback(void) {
    return true;
}
void fixture_drain(void) {
    for (unsigned i = 0; i < 2000; i++) {
        storage_poll();
        if (!process_poll()) {
            bool active = false;
            for (unsigned j = 0; j < TASKS; j++) {
                TaskState s = tasks[j].state;
                if (s == READY || s == FINISHING || s == WAIT_IO)
                    active = true;
            }
            if (!active)
                return;
        }
    }
    abort();
}
void fixture_shell(void) {
    process_enabled = true;
    worker_start();
    fixture_drain();
}
#ifdef FIXTURE_NET
void extensions_worker(void) {}
const Shortcut *shortcut_at(unsigned index) { return NULL; }
size_t conventional_bytes;
u64 first_frame_ms;
bool bios_boot, busy;
char composition[16], info[320];
unsigned candidate_page, scroll_rows;
Display screen;
static u8 heap[3 * 1024 * 1024];
void fixture_heap(void) {
    heap_init(heap, sizeof heap);
}
static void cancel(void) {}
const ModelBackend model_backend = {NULL, NULL, cancel};
void status(const char *s) {
    strcpy(info, s);
}
int session_request(unsigned op, const char *s) {
    return H_INVALID;
}
void app_draw(void) {}
bool acpi_power_button(u64 now) {
    return false;
}
const char *acpi_button_status(void) {
    return "";
}
void firmware_reset(PowerAction a) {}
bool firmware_can_reset(void) {
    return false;
}
bool firmware_can_shutdown(void) {
    return false;
}
#else
int network_configure(unsigned op, const HaloNetConfig *cfg, HaloInterface *state) {
    return H_NOENT;
}
int echo_start(unsigned pid, const char *host, unsigned count, bool ipv6) {
    return H_NOENT;
}
int echo_next(unsigned pid, HaloEcho *out) {
    return H_DENIED;
}
int echo_stop(void) {
    return H_NOENT;
}
void echo_release(unsigned pid) {}
#endif
