#include "halo.h"
#include "process.h"
#include "power.h"
#include "halo_version.h"
#include <intrin.h>
#define out8 __outbyte
#define in8 __inbyte
volatile u64 ticks;
u64 first_frame_ms;
static u64 cycles_per_ms;
__declspec(align(4096)) static u64 pml4[512], pdpt[512], pd[64][512];
#pragma pack(push, 1)
typedef struct {
    u16 lo, sel;
    u8 ist, type;
    u16 mid;
    u32 hi, res;
} Gate;
typedef struct {
    u16 limit;
    u64 base;
} Table;
#pragma pack(pop)
static Gate gates[256];
volatile u32 *apic_eoi;
u32 x2apic;
static volatile u32 *apic;
static u32 apic_read(unsigned reg) {
    return x2apic ? (u32)__readmsr(0x800 + reg / 16) : apic[reg / 4];
}
static void apic_write(unsigned reg, u32 value) {
    if (x2apic)
        __writemsr(0x800 + reg / 16, value);
    else
        apic[reg / 4] = value;
}
static bool local_timer(void) {
    int feature[4];
    __cpuid(feature, 1);
    if (!(feature[3] & (1 << 9)))
        return false;
    u64 base = __readmsr(0x1b);
    if (!(base & (1 << 11)))
        return false;
    x2apic = (base & (1 << 10)) != 0;
    apic = (volatile u32 *)(uintptr_t)(base & 0xfffff000ull);
    apic_write(0xf0, 0x1ff);
    apic_write(0x80, 0);
    apic_write(0x320, 0x10020);
    apic_write(0x3e0, 3); // Divide local APIC clock by 16.
    // Calibrate against a 10 ms one-shot on PIT channel 2 before enabling IRQs.
    u8 control = in8(0x61);
    out8(0x61, control & ~3);
    out8(0x43, 0xb0);
    out8(0x42, 11932 & 255);
    out8(0x42, 11932 >> 8);
    apic_write(0x380, 0xffffffff);
    u64 before = __rdtsc();
    out8(0x61, (control & ~2) | 1);
    unsigned limit = 1000000;
    while (limit && !(in8(0x61) & 32))
        limit--;
    u64 elapsed = __rdtsc() - before;
    u32 period = 0xffffffff - apic_read(0x390);
    out8(0x61, control);
    apic_write(0x380, 0);
    if (!limit || period < 100) {
        x2apic = 0;
        return false;
    }
    cycles_per_ms = elapsed / 10;
    if (!x2apic)
        apic_eoi = apic + 0xb0 / 4;
    out8(0x21, 0xff);
    apic_write(0x320, 0x20020);
    apic_write(0x380, period);
    return true;
}
static bool keyboard_ready(void) {
    for (unsigned i = 0; i < 100000; i++)
        if (!(in8(0x64) & 2))
            return true;
    return false;
}
static void keyboard_start(void) {
    if (!keyboard_ready())
        return;
    out8(0x64, 0xad);
    for (unsigned i = 0; i < 256 && (in8(0x64) & 1); i++)
        in8(0x60);
    if (!keyboard_ready())
        return;
    out8(0x64, 0x20);
    unsigned i = 0;
    while (i++ < 100000 && !(in8(0x64) & 1)) {
    }
    if (!(in8(0x64) & 1))
        return;
    u8 mode = in8(0x60);
    if (!keyboard_ready())
        return;
    out8(0x64, 0x60);
    if (!keyboard_ready())
        return;
    out8(0x60, (mode | 0x40) & ~0x11);
    if (!keyboard_ready())
        return;
    out8(0x64, 0xae);
    if (keyboard_ready())
        out8(0x60, 0xf4);
}
void load_idt(Table *);
void irq_enable(void);
void tick_isr(void);
void exception_isr(void);
void spurious_isr(void);
static void gate(unsigned i, void (*fn)(void)) {
    u64 v = (u64)fn;
    gates[i] = (Gate){(u16)v, 8, 0, 0x8e, (u16)(v >> 16), (u32)(v >> 32), 0};
}
void set_trap(unsigned vector,void (*fn)(void),bool user){
    gate(vector,fn);
    if(user)gates[vector].type |= 0x60;
}
void serial(const char *s) {
    while (*s) {
        unsigned n = 10000;
        while (n-- && !(in8(0x3fd) & 32)) {
        }
        out8(0x3f8, *s++);
    }
}
void fatal_exception(void) {
    serial("HaloOS: CPU exception\r\n");
    for (;;)
        __halt();
}
unsigned pci_read(unsigned bus, unsigned dev, unsigned fn, unsigned reg) {
    __outdword(0xcf8, 0x80000000 | (bus << 16) | (dev << 11) | (fn << 8) | (reg & 252));
    return __indword(0xcfc);
}
void pci_write(unsigned bus, unsigned dev, unsigned fn, unsigned reg, unsigned value) {
    __outdword(0xcf8, 0x80000000 | (bus << 16) | (dev << 11) | (fn << 8) | (reg & 252));
    __outdword(0xcfc, value);
}
int key_poll(void) {
    unsigned flags = in8(0x64);
    if (!(flags & 1))
        return 0;
    unsigned code = in8(0x60);
    return (flags & 32) ? 0 : decode_scancode(code);
}
u16 power_read16(bool mmio, u64 address) {
    return mmio ? *(volatile u16 *)(uintptr_t)address : __inword((u16)address);
}
void power_write16(bool mmio, u64 address, u16 value) {
    if (mmio)
        *(volatile u16 *)(uintptr_t)address = value;
    else
        __outword((u16)address, value);
}
void power_out8(u16 port, u8 value) {
    __outbyte(port, value);
}

void platform_start(void *pool, size_t bytes) {
    heap_init(pool, bytes);
    pml4[0] = (u64)pdpt | 3;
    for (unsigned i = 0; i < 64; i++) {
        pdpt[i] = (u64)pd[i] | 3;
        for (unsigned j = 0; j < 512; j++)
            pd[i][j] = (((u64)i << 30) | ((u64)j << 21) | 0x83);
    }
    __writecr3((u64)pml4);
    for (unsigned i = 0; i < 256; i++)
        gate(i, i < 32 ? exception_isr : spurious_isr);
    gate(32, tick_isr);
    Table idt = {sizeof gates - 1, (u64)gates};
    load_idt(&idt);
    out8(0x20, 0x11);
    out8(0xa0, 0x11);
    out8(0x21, 32);
    out8(0xa1, 40);
    out8(0x21, 4);
    out8(0xa1, 2);
    out8(0x21, 1);
    out8(0xa1, 1);
    out8(0x21, 0xfe);
    out8(0xa1, 0xff);
    out8(0x43, 0x36);
    out8(0x40, 11932 & 255);
    out8(0x40, 11932 >> 8);
    local_timer();
    keyboard_start();
    out8(0x3fb, 0x80);
    out8(0x3f8, 1);
    out8(0x3f9, 0);
    out8(0x3fb, 3);
    serial(HALO_RELEASE ": native CR3, IDT and PIT ready\r\n");
    process_init();
    irq_enable();
    app_start();
    app_draw();
    if (cycles_per_ms)
        first_frame_ms = (__rdtsc() - entry_tsc) / cycles_per_ms;
    network_start();
    unsigned drawn = ~revision;
    u64 last_draw = 0;
    for (;;) {
        power_poll_button();
        for (unsigned i = 0; i < 32 && (in8(0x64) & 1); i++) {
            int k = key_poll();
            if (k == KEY_POWER)
                power_request(POWER_SHUTDOWN);
            else if (k && !power_pending())
                app_key(k);
        }
        network_poll();
        model_backend.poll();
        storage_poll();
        power_dispatch();
        bool ran=process_poll();
        if (drawn != revision && ticks - last_draw >= 3) {
            app_draw();
            drawn = revision;
            last_draw = ticks;
        }
        if(!ran)cpu_idle();
    }
}
