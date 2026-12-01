#include "power.h"
#include <intrin.h>

// The real-mode loader leaves the VBE structures and 20-byte E820 entries in low RAM.
// The BIOS link reserves the heap as BSS. The loader verifies the complete image fits.
static __declspec(align(4096)) u8 pool[16 * 1024 * 1024];
static Descriptor ranges[208];
void enter_kernel(void *pool, size_t bytes);
static u16 word(const u8 *p) {
    u16 v;
    memcpy(&v, p, sizeof v);
    return v;
}
static u32 dword(const u8 *p) {
    u32 v;
    memcpy(&v, p, sizeof v);
    return v;
}
static void add_range(unsigned *n, u64 base, u64 size) {
    // Include only complete pages for ACPI table access.
    u64 start = (base + 4095) & ~4095ull;
    if (size && base + size >= base && start >= base && base + size > start) {
        Descriptor *d = ranges + (*n)++;
        d->physical = start;
        d->pages = (base + size - start) >> 12;
    }
}
void bios_main(void) {
    entry_tsc = __rdtsc();
    bios_boot = true;
    const u8 *vbe = (void *)0x4800;
    bool linear = word((void *)0x4004) >= 0x300;
    unsigned pitch = word(vbe + (linear ? 50 : 16));
    const u8 *masks = vbe + (linear ? 54 : 31);
    unsigned width = word(vbe + 18), height = word(vbe + 20);
    if (pitch >= width * 4 && !(pitch & 3) && masks[0] == 8 && masks[2] == 8 &&
        masks[3] == 8 && masks[4] == 8 && ((masks[1] == 16 && !masks[5]) ||
                                            (!masks[1] && masks[5] == 16))) {
        screen = (Display){(void *)(uintptr_t)dword(vbe + 40), width, height, pitch / 4,
                           masks[1] == 16};
        unsigned count = word((void *)0x4ff0), n = 0;
        const u8 *entry = (void *)0x5000;
        for (unsigned i = 0; i < count && i < 205; i++, entry += 20) {
            u64 base, bytes;
            memcpy(&base, entry, 8);
            memcpy(&bytes, entry + 8, 8);
            if (dword(entry + 16) == 1)
                conventional_bytes += bytes;
            if (base < (1ull << 32) && bytes <= (1ull << 32) - base)
                add_range(&n, base, bytes);
        }
        // EBDA and the BIOS ROM window can contain RSDP even if omitted by E820.
        u32 ebda = (u32)word((void *)0x40e) << 4;
        if (ebda >= 0x80000 && ebda < 0xa0000)
            add_range(&n, ebda & ~4095u, 8192);
        add_range(&n, 0xe0000, 0x20000);
        bios_discover_power(ranges, n, ebda);
        enter_kernel(pool, sizeof pool);
    }
    for (;;)
        __halt();
}
