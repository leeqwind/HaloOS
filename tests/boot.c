#include "uefi.h"
#include <setjmp.h>
static jmp_buf jumped;
static unsigned attempts, maps, selected, released, handed_off;
static ModeInfo mode_info = {0, 1024, 768, 2, {0xff0000, 0xff00, 0xff, 0}, 1024};
static Mode mode = {1, 0, &mode_info, sizeof mode_info, 0x10000000, 1024 * 768 * 4};
static Status query(Gop *g, u32 n, size_t *size, ModeInfo **info) {
    (void)g;
    (void)n;
    *size = sizeof mode_info;
    *info = &mode_info;
    return 0;
}
static Status choose(Gop *g, u32 n) {
    (void)g;
    (void)n;
    selected++;
    return 0;
}
static Status release(void *p) {
    if (p != &mode_info)
        abort();
    released++;
    return 0;
}
static Gop gop = {query, choose, NULL, &mode};
static Status locate(const Guid *id, void *r, void **out) {
    if (id->a != 0x9042a9de || r)
        abort();
    *out = &gop;
    return 0;
}
static Status allocate(int type, int owner, size_t n, u64 *address) {
    if (type != 1 || owner != 2 || n != 4096 || *address != 0xffffffffu)
        abort();
    *address = 0x20000000;
    return 0;
}
static Status memmap(size_t *size, void *buf, size_t *key, size_t *step, u32 *ver) {
    if (*size < 96)
        abort();
    Descriptor d = {7, 0, 0x100000, 0, 1234, 0};
    memcpy(buf, &d, sizeof d);
    d.type = 0;
    memcpy((u8 *)buf + 48, &d, sizeof d);
    *size = 96;
    *step = 48;
    *key = ++maps;
    *ver = 1;
    return 0;
}
static Status leave(void *image, size_t key) {
    if (image != &mode || key != maps)
        abort();
    return ++attempts == 1 ? 0x8000000000000002ull : 0;
}
void enter_kernel(void *pool, size_t size) {
    if (pool != (void *)0x20000000 || size != 16 * 1024 * 1024 || screen.format != 1 ||
        screen.stride != 1024 || conventional_bytes != 1234 * 4096)
        abort();
    handed_off++;
    longjmp(jumped, 1);
}
__declspec(dllexport) int host_boot_test(void) {
    BootServices services = {0};
    services.allocate_pages = allocate;
    services.get_memory_map = memmap;
    services.free_pool = release;
    services.exit_boot_services = leave;
    services.locate_protocol = locate;
    System st = {0};
    st.boot = &services;
    if (!setjmp(jumped)) {
        efi_main(&mode, &st);
        return 0;
    }
    return attempts == 2 && maps == 2 && released == 1 && selected == 1 && handed_off == 1;
}
