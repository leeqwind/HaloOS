#include "process.h"
#define V 1ull
#define W 2ull
#define U 4ull
#define NX (1ull << 63)
#define ADDRESS_MASK 0x000ffffffffff000ull
// Dedicated guest physical pages live inside the EFI loader's reserved image allocation.
enum { POOL_PAGES = 2048 };
static __declspec(align(4096)) u8 pool[POOL_PAGES][PAGE];
static u32 used[POOL_PAGES / 32];
static unsigned free_count = POOL_PAGES;
u64 system_root;
unsigned page_available(void) {
    return free_count;
}
void space_init(AddressSpace *s) {
    memset(s, 0, sizeof *s);
    if (system_root)
        s->root[0] = ((u64 *)system_root)[0]; // Supervisor-only direct map.
    s->root[HPX_BASE >> 39] = (u64)s->pdpt | 7;
    s->pdpt[0] = (u64)s->pd | 7;
    s->pd[0] = (u64)s->pt | 7;
}
static u8 *physical(u64 e) {
    return (u8 *)(uintptr_t)(e & ADDRESS_MASK);
}
static bool new_page(AddressSpace *s, unsigned vpn, u64 attrs) {
    if (vpn >= USER_PAGES || s->pt[vpn])
        return false;
    for (unsigned j = 0; j < POOL_PAGES / 32; j++)
        if (used[j] != UINT32_MAX) {
            unsigned k = 0;
            while (used[j] & (1u << k))
                k++;
            unsigned i = j * 32 + k;
            used[j] |= 1u << k;
            free_count--;
            memset(pool[i], 0, PAGE);
            s->pt[vpn] = (u64)pool[i] | V | U | attrs;
            return true;
        }
    return false;
}
void space_drop(AddressSpace *s) {
    for (unsigned i = 0; i < USER_PAGES; i++)
        if (s->pt[i] & V) {
            size_t index = ((uintptr_t)physical(s->pt[i]) - (uintptr_t)pool) / PAGE;
            used[index / 32] &= ~(1u << (index % 32));
            free_count++;
        }
    memset(s, 0, sizeof *s);
}
bool space_range(AddressSpace *s, u64 va, size_t n, bool write) {
    if (va < HPX_BASE || va >= USER_END || n > USER_END - va)
        return false;
    if (!n)
        return true;
    unsigned first = (unsigned)(va - HPX_BASE) / PAGE,
             last = (unsigned)(va + n - 1 - HPX_BASE) / PAGE;
    for (unsigned i = first; i <= last; i++) {
        u64 e = s->pt[i];
        if (!(e & V) || !(e & U) || (write && !(e & W)))
            return false;
    }
    return true;
}
static void copy_pages(AddressSpace *s, u64 va, void *buf, size_t n, bool to_user) {
    while (n) {
        unsigned vpn = (unsigned)(va - HPX_BASE) / PAGE, off = (unsigned)(va % PAGE);
        size_t k = PAGE - off;
        if (k > n)
            k = n;
        u8 *p = physical(s->pt[vpn]) + off;
        if (to_user)
            memcpy(p, buf, k);
        else
            memcpy(buf, p, k);
        buf = (u8 *)buf + k;
        va += k;
        n -= k;
    }
}
bool space_read(AddressSpace *s, u64 va, void *dst, size_t n) {
    if (!space_range(s, va, n, false))
        return false;
    copy_pages(s, va, dst, n, false);
    return true;
}
bool space_write(AddressSpace *s, u64 va, const void *src, size_t n) {
    if (!space_range(s, va, n, true))
        return false;
    copy_pages(s, va, (void *)src, n, true);
    return true;
}
bool space_string(AddressSpace *s, u64 va, char *dst, size_t cap) {
    for (size_t i = 0; i < cap; i++) {
        if (!space_read(s, va + i, dst + i, 1))
            return false;
        if (!dst[i])
            return true;
    }
    return false;
}
static u16 get16(const u8 *p) {
    u16 x;
    memcpy(&x, p, 2);
    return x;
}
static u32 get32(const u8 *p) {
    u32 x;
    memcpy(&x, p, 4);
    return x;
}
static u64 get64(const u8 *p) {
    u64 x;
    memcpy(&x, p, 8);
    return x;
}
static bool fits(size_t pos, size_t n, size_t limit) {
    return pos <= limit && n <= limit - pos;
}
int load_hpx(Task *t, const u8 *b, size_t n, const HaloArgs *a) {
    if (n < 64 || get16(b) != 0x5a4d || a->count > HALO_ARGS)
        return H_BADIMAGE;
    for (unsigned i = 0; i < a->count; i++)
        if (a->offset[i] >= HALO_ARG_BYTES ||
            !memchr(a->bytes + a->offset[i], 0, HALO_ARG_BYTES - a->offset[i]))
            return H_INVALID;
    size_t p = get32(b + 60);
    if (!fits(p, 24, n) || get32(b + p) != 0x4550 || get16(b + p + 4) != 0x8664)
        return H_BADIMAGE;
    unsigned sections = get16(b + p + 6), optional = get16(b + p + 20);
    p += 24;
    if (!sections || sections > 16 || optional < 240 || !fits(p, optional + sections * 40, n))
        return H_BADIMAGE;
    const u8 *o = b + p;
    u32 entry = get32(o + 16), size = get32(o + 56);
    if (get16(o) != 0x20b || get64(o + 24) != HPX_BASE || get32(o + 32) != PAGE ||
        get16(o + 68) != 1 || size > (USER_PAGES - STACK_PAGES - 1) * PAGE || entry >= size ||
        get32(o + 108) != 16)
        return H_BADIMAGE;
    for (unsigned i = 0; i < 16; i++)
        if (get64(o + 112 + i * 8)) {
            // MSVC emits optional exception and toolchain debug records; neither requires loader
            // actions.
            if ((i != 3 && i != 6) || !fits(get32(o + 112 + i * 8), get32(o + 116 + i * 8), size))
                return H_BADIMAGE;
        }
    space_init(&t->space);
    bool executable = false;
    int error = H_BADIMAGE;
    for (unsigned i = 0; i < sections; i++) {
        const u8 *h = o + optional + i * 40;
        u32 va = get32(h + 12), virt = get32(h + 8), raw = get32(h + 16), at = get32(h + 20),
            flags = get32(h + 36);
        u32 span = virt > raw ? virt : raw;
        bool x = !!(flags & 0x20000000), w = !!(flags & 0x80000000);
        if (!span || va < PAGE || va % PAGE || !fits(va, span, size) || !fits(at, raw, n) ||
            (x && w))
            goto bad;
        for (unsigned j = va / PAGE; j < (va + span + PAGE - 1) / PAGE; j++) {
            if (t->space.pt[j])
                goto bad;
            if (!new_page(&t->space, j, (w ? W : 0) | (x ? 0 : NX))) {
                error = H_LIMIT;
                goto bad;
            }
        }
        copy_pages(&t->space, HPX_BASE + va, (void *)(b + at), raw, true);
        if (x && entry >= va && entry - va < virt && entry - va < raw)
            executable = true;
    }
    if (!executable)
        goto bad;
    for (unsigned j = USER_PAGES - STACK_PAGES; j < USER_PAGES; j++)
        if (!new_page(&t->space, j, W | NX)) {
            error = H_LIMIT;
            goto bad;
        }
    u64 args = (USER_END - sizeof *a) & ~15ull;
    space_write(&t->space, args, a, sizeof *a);
    t->frame = (UserFrame){0};
    t->frame.rip = HPX_BASE + entry;
    t->frame.rcx = args;
    t->frame.rsp = args - 40;
    t->frame.cs = 0x23;
    t->frame.ss = 0x1b;
    t->frame.flags = 0x202;
    memset(t->fx, 0, sizeof t->fx);
    *(u16 *)t->fx = 0x37f;
    *(u32 *)(t->fx + 24) = 0x1f80;
    return 0;
bad:
    space_drop(&t->space);
    return error;
}
