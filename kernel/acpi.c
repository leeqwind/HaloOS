#include "power.h"

// ACPI 6.x FADT fixed-register interface. Physical table pointers are consumed
// with the UEFI mappings still active; the kernel retains only register addresses.
typedef struct {
    u64 address;
    bool mmio;
} Register;
typedef struct {
    Register event[2], control;
    unsigned enable_offset;
    u16 smi_port;
    u8 enable_command;
} Button;
typedef struct {
    const u8 *data;
    size_t size, stride;
} MemoryMap;
static Button button;
static ResetService reset_service;
static Register sleep_a, sleep_b;
static u16 sleep_type[2];
static enum { DISABLED, INIT, WAIT_SCI, ARMED } state;
static u64 next_poll, deadline;
// Byte offsets in the packed FADT. Extended register addresses are optional.
enum {
    FADT_SMI_CMD = 48,
    FADT_ACPI_ENABLE = 52,
    FADT_PM1A_EVT = 56,
    FADT_PM1B_EVT = 60,
    FADT_PM1A_CNT = 64,
    FADT_PM1_EVT_LEN = 88,
    FADT_PM1_CNT_LEN = 89,
    FADT_FLAGS = 112,
    FADT_X_PM1A_EVT = 148,
    FADT_X_PM1B_EVT = 160,
    FADT_X_PM1A_CNT = 172
};
static const Guid rsdp20 = {
    0x8868e871, 0xe4f1, 0x11d3, {0xbc, 0x22, 0, 0x80, 0xc7, 0x3c, 0x88, 0x81}};
static const Guid rsdp10 = {
    0xeb9d2d30, 0x2d88, 0x11d3, {0x9a, 0x16, 0, 0x90, 0x27, 0x3f, 0xc1, 0x4d}};

static u32 word32(const u8 *p) {
    u32 v;
    memcpy(&v, p, sizeof v);
    return v;
}
static u64 word64(const u8 *p) {
    u64 v;
    memcpy(&v, p, sizeof v);
    return v;
}
static bool checksum(const u8 *p, size_t n) {
    u8 sum = 0;
    while (n--)
        sum += *p++;
    return sum == 0;
}
static const u8 *mapped(const MemoryMap *map, u64 address, size_t n) {
    if (!address || n > UINT64_MAX - address)
        return NULL;
    for (size_t i = 0; i < map->size; i += map->stride) {
        Descriptor d;
        memcpy(&d, map->data + i, sizeof d);
        if (d.type > 10 || !d.pages || d.pages > UINT64_MAX / 4096 || address < d.physical)
            continue;
        u64 offset = address - d.physical, bytes = d.pages * 4096;
        if (offset <= bytes && n <= bytes - offset)
            return (const u8 *)(uintptr_t)address;
    }
    return NULL;
}
static const u8 *table(const MemoryMap *map, u64 addr, const char *sig, u32 min_len) {
    const u8 *p = mapped(map, addr, 36);
    if (!p || memcmp(p, sig, 4))
        return NULL;
    u32 n = word32(p + 4);
    return n >= min_len && n <= 1024 * 1024 && mapped(map, addr, n) && checksum(p, n) ? p : NULL;
}
static bool valid_register(u64 base, unsigned size, bool mmio) {
    // The native identity map spans the first 64 GiB. The fixed registers use word accesses.
    u64 limit = mmio ? (UINT64_C(64) << 30) : 65536;
    return base && !(base & 1) && base <= limit - size;
}
static Register fixed_register(const u8 *f, unsigned legacy, unsigned extended, unsigned size) {
    if (word32(f + 4) >= extended + 12) {
        const u8 *gas = f + extended;
        u64 a = word64(gas + 4);
        if (gas[0] <= 1 && !gas[2] && valid_register(a, size, gas[0] == 0))
            return (Register){a, gas[0] == 0};
    }
    u32 a = word32(f + legacy);
    return (Register){valid_register(a, size, false) ? a : 0, false};
}
static bool read_fadt(const u8 *f) {
    u32 flags = word32(f + FADT_FLAGS);
    if (flags & ((1u << 4) | (1u << 20)))
        return false; // Control-method button or HW-reduced ACPI.
    unsigned event_len = f[FADT_PM1_EVT_LEN];
    if (event_len < 4 || event_len % 4 || f[FADT_PM1_CNT_LEN] < 2)
        return false;
    Button b = {0};
    b.event[0] = fixed_register(f, FADT_PM1A_EVT, FADT_X_PM1A_EVT, event_len);
    b.event[1] = fixed_register(f, FADT_PM1B_EVT, FADT_X_PM1B_EVT, event_len);
    b.control = fixed_register(f, FADT_PM1A_CNT, FADT_X_PM1A_CNT, f[FADT_PM1_CNT_LEN]);
    if (!b.event[0].address || !b.control.address)
        return false;
    b.enable_offset = event_len / 2;
    u32 port = word32(f + FADT_SMI_CMD);
    if (port && port <= UINT16_MAX) {
        b.smi_port = (u16)port;
        b.enable_command = f[FADT_ACPI_ENABLE];
    }
    button = b;
    return true;
}
// VMware exposes S5 as a constant AML Name(_S5_, Package(...)).
// Accept only this literal form. Dynamic AML requires an interpreter.
static void read_sleep(const MemoryMap *map, const u8 *f) {
    u64 address = word32(f + 40);
    if (word32(f + 4) >= 148 && word64(f + 140))
        address = word64(f + 140);
    const u8 *d = table(map, address, "DSDT", 36);
    if (!d)
        return;
    const u8 *end = d + word32(d + 4);
    for (const u8 *p = d + 36; end - p >= 10; p++) {
        if (*p != 0x08)
            continue;
        const u8 *q = p + 1 + (p[1] == 0x5c);
        if (memcmp(q, "_S5_", 4) || q[4] != 0x12)
            continue;
        q += 5;
        unsigned extra = *q >> 6, length = *q & (extra ? 15 : 63);
        if (end - q < (int)extra + 1)
            continue;
        for (unsigned j = 0; j < extra; j++)
            length |= (unsigned)q[j+1] << (4 + j*8);
        if (length > (size_t)(end - q) || length < extra + 4)
            continue;
        const u8 *limit = q + length;
        q += extra + 1;
        if (*q++ < 2)
            continue;
        unsigned n = 0;
        for (; n < 2 && q < limit; n++) {
            unsigned value = *q++;
            if (value == 0x0a && q < limit)
                value = *q++;
            else if (value > 1)
                break;
            if (value > 7)
                break;
            sleep_type[n] = (u16)(value << 10);
        }
        if (n == 2) {
            sleep_a = fixed_register(f, FADT_PM1A_CNT, FADT_X_PM1A_CNT, 2);
            sleep_b = fixed_register(f, 68, 184, 2);
            return;
        }
    }
}
static bool read_root(const MemoryMap *map, u64 address, bool wide) {
    const u8 *p = table(map, address, wide ? "XSDT" : "RSDT", 36);
    unsigned step = wide ? 8 : 4;
    if (!p || (word32(p + 4) - 36) % step)
        return false;
    for (unsigned i = 36; i < word32(p + 4); i += step) {
        const u8 *f = table(map, wide ? word64(p + i) : word32(p + i), "FACP", 116);
        if (f && bios_boot)
            read_sleep(map, f);
        if (f && read_fadt(f))
            return true;
    }
    return false;
}
static bool discover_button(const MemoryMap *map, u64 addr) {
    const u8 *p = mapped(map, addr, 20);
    if (!p || memcmp(p, "RSD PTR ", 8) || !checksum(p, 20))
        return false;
    if (p[15] >= 2 && mapped(map, addr, 36)) {
        u32 size = word32(p + 20);
        if (size >= 36 && size <= 4096 && mapped(map, addr, size) && checksum(p, size) &&
            read_root(map, word64(p + 24), true))
            return true;
    }
    return read_root(map, word32(p + 16), false);
}
void bios_discover_power(const Descriptor *ranges, unsigned count, u32 ebda) {
    MemoryMap map = {(const u8 *)ranges, count * sizeof *ranges, sizeof *ranges};
    for (unsigned pass = 0; pass < 2; pass++) {
        if (!pass && (ebda < 0x80000 || ebda >= 0xa0000))
            continue;
        u32 start = pass ? 0xe0000 : ebda;
        u32 end = pass ? 0x100000 : start + 1024;
        for (u32 p = start; p < end; p += 16)
            if (discover_button(&map, p)) {
                state = INIT;
                return;
            }
    }
}
void power_discover(const System *st, const void *data, size_t bytes, size_t stride) {
    state = DISABLED;
    next_poll = 0;
    RuntimeServices *rt = st->runtime;
    reset_service =
        rt && rt->header.signature == UINT64_C(0x56524553544e5552) &&
                rt->header.size >= offsetof(RuntimeServices, reset) + sizeof(ResetService)
            ? rt->reset
            : NULL;
    if (!data || stride < sizeof(Descriptor) || bytes % stride || !st->entries)
        return;
    MemoryMap map = {data, bytes, stride};
    for (int pass = 0; pass < 2; pass++) {
        const Guid *id = pass ? &rsdp10 : &rsdp20;
        for (size_t i = 0; i < st->entry_count; i++) {
            const ConfigEntry *entry = st->entries + i;
            if (!memcmp(&entry->guid, id, sizeof *id) && discover_button(&map, (u64)entry->table)) {
                state = INIT;
                return;
            }
        }
    }
}
bool acpi_power_button(u64 now) {
    enum { POWER_BIT = 1u << 8 };
    if (state == DISABLED || now < next_poll)
        return false;
    next_poll = now + 1;
    if (state != ARMED) {
        if (!(power_read16(button.control.mmio, button.control.address) & 1)) {
            if (state == INIT && button.smi_port && button.enable_command) {
                power_out8(button.smi_port, button.enable_command);
                deadline = now + 300;
                state = WAIT_SCI;
            } else if (state != WAIT_SCI || now >= deadline)
                state = DISABLED;
            return false;
        }
        for (unsigned i = 0; i < 2; i++) {
            Register r = button.event[i];
            if (!r.address)
                continue;
            power_write16(r.mmio, r.address, POWER_BIT); // W1C stale boot event only.
            u64 en = r.address + button.enable_offset;
            power_write16(r.mmio, en, power_read16(r.mmio, en) | POWER_BIT);
        }
        state = ARMED;
        return false;
    }
    // SCI is masked on this single-CPU target. The timer wakes the loop to consume
    // the sticky PM1 status even when there is no keyboard, network or disk traffic.
    bool pressed = false;
    for (unsigned i = 0; i < 2; i++) {
        Register r = button.event[i];
        if (!r.address)
            continue;
        if (power_read16(r.mmio, r.address) & POWER_BIT) {
            power_write16(r.mmio, r.address, POWER_BIT);
            pressed = true;
        }
    }
    return pressed;
}
bool firmware_can_reset(void) {
    return bios_boot || reset_service != NULL;
}
bool firmware_can_shutdown(void) {
    return bios_boot ? sleep_a.address != 0 : firmware_can_reset();
}
const char *acpi_button_status(void) {
    if (state == ARMED)
        return "ACPI fixed power button: armed";
    if (state == DISABLED)
        return "ACPI fixed power button: unavailable";
    return "ACPI fixed power button: initializing";
}
void firmware_reset(PowerAction action) {
    if (bios_boot) {
        if (action == POWER_REBOOT)
            power_out8(0x64, 0xfe);
        if (action == POWER_SHUTDOWN && sleep_a.address) {
            Register regs[] = {sleep_a, sleep_b};
            for (unsigned i = 0; i < 2; i++)
                if (regs[i].address) {
                    u16 control = power_read16(regs[i].mmio, regs[i].address);
                    power_write16(regs[i].mmio, regs[i].address,
                                  (control & ~0x3c00) | sleep_type[i] | 0x2000);
                }
        }
        return;
    }
    if (reset_service && (action == POWER_SHUTDOWN || action == POWER_REBOOT))
        firmware_reset_call(reset_service, action == POWER_SHUTDOWN ? 2 : 0);
}
