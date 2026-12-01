#include "uefi.h"
#include "power.h"
#include <intrin.h>
u64 entry_tsc;
static const Guid gop_guid = {
    0x9042a9de, 0x23dc, 0x4a38, {0x96, 0xfb, 0x7a, 0xde, 0xd0, 0x80, 0x51, 0x6a}};
Display screen;
bool bios_boot;
size_t conventional_bytes;
static __declspec(align(16)) u8 memory_map[128 * 1024];
void enter_kernel(void *pool, size_t bytes);
static unsigned pixel_format(const ModeInfo *m) {
    if (m->format < 2)
        return m->format;
    if (m->format == 2 && m->mask[1] == 0xff00) {
        if (m->mask[0] == 0xff0000 && m->mask[2] == 0xff)
            return 1;
        if (m->mask[2] == 0xff0000 && m->mask[0] == 0xff)
            return 0;
    }
    return 3;
}
Status efi_main(void *image, System *st) {
    entry_tsc = __rdtsc();
    BootServices *b = st->boot;
    Gop *g = NULL;
    if (b->locate_protocol(&gop_guid, NULL, (void **)&g) || !g)
        return 0x8000000000000003ull;
    for (u32 i = 0; i < g->mode->count; i++) {
        ModeInfo *m = NULL;
        size_t size = 0;
        if (g->query(g, i, &size, &m))
            continue;
        bool match = m->width == 1024 && m->height == 768 && pixel_format(m) <= 1;
        b->free_pool(m);
        if (match && !g->set(g, i))
            break;
    }
    ModeInfo *m = g->mode->info;
    if (pixel_format(m) > 1 || !g->mode->fb || m->width < 640 || m->height < 400 ||
        m->stride < m->width || (u64)m->stride * m->height > g->mode->fb_size / 4)
        return 0x8000000000000003ull;
    screen =
        (Display){(u32 *)(uintptr_t)g->mode->fb, m->width, m->height, m->stride, pixel_format(m)};
    u64 pool = 0xffffffffu;
    const size_t heap_size = 16 * 1024 * 1024;
    if (b->allocate_pages(1, 2, heap_size / 4096, &pool))
        return 0x8000000000000009ull;
    for (unsigned retry = 0; retry < 8; retry++) {
        size_t size = sizeof memory_map, key, step;
        u32 ver;
        Status s = b->get_memory_map(&size, memory_map, &key, &step, &ver);
        if (s)
            return s;
        if (step < sizeof(Descriptor) || size > sizeof memory_map)
            return 0x8000000000000002ull;
        conventional_bytes = 0;
        for (size_t off = 0; off + sizeof(Descriptor) <= size; off += step) {
            Descriptor *d = (void *)(memory_map + off);
            if (d->type == 7)
                conventional_bytes += d->pages * 4096;
        }
        power_discover(st, memory_map, size, step);
        if (!b->exit_boot_services(image, key)) {
            enter_kernel((void *)(uintptr_t)pool, heap_size);
            for (;;) {
            }
        }
    }
    return 0x8000000000000002ull;
}
