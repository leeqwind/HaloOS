// Native ACPI model. All I/O and the final UEFI call terminate in this fixture.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "power.h"

enum { BIT = 1 << 8 };
static u16 status_a, status_b, enable_a, enable_b, control;
static unsigned smi_calls, resets, last_type;
static bool legacy_reset;
static bool bad_io, use_mmio;
static void reset_stub(unsigned type, Status status, size_t n, void *data) {
    if (status || n || data)
        bad_io = true;
    last_type = type;
    resets++;
}
void firmware_reset_call(ResetService reset, unsigned type) {
    reset(type, 0, 0, NULL);
}
u16 power_read16(bool mmio, u64 a) {
    if (a == 0x300 && !mmio)
        return control;
    if (mmio == use_mmio && a == (use_mmio ? 0xfed84000 : 0x1000))
        return status_a;
    if (mmio == use_mmio && a == (use_mmio ? 0xfed84002 : 0x1002))
        return enable_a;
    if (!mmio && a == 0x2000)
        return status_b;
    if (!mmio && a == 0x2002)
        return enable_b;
    bad_io = true;
    return 0;
}
void power_write16(bool mmio, u64 a, u16 value) {
    if (a == 0x300 && !mmio)
        control = value;
    else if (mmio == use_mmio && a == (use_mmio ? 0xfed84000 : 0x1000))
        status_a &= ~value;
    else if (mmio == use_mmio && a == (use_mmio ? 0xfed84002 : 0x1002))
        enable_a = value;
    else if (!mmio && a == 0x2000)
        status_b &= ~value;
    else if (!mmio && a == 0x2002)
        enable_b = value;
    else
        bad_io = true;
}
void power_out8(u16 port, u8 value) {
    if (port == 0x64 && value == 0xfe) {
        legacy_reset = true;
        return;
    }
    if (port != 0xb2 || value != 0xa1)
        bad_io = true;
    smi_calls++;
}
static void set32(u8 *p, u32 v) {
    memcpy(p, &v, 4);
}
static void set64(u8 *p, u64 v) {
    memcpy(p, &v, 8);
}
static void fix_sum(u8 *p, unsigned n, unsigned offset) {
    p[offset] = 0;
    u8 sum = 0;
    for (unsigned i = 0; i < n; i++)
        sum += p[i];
    p[offset] = (u8)-sum;
}
static void header(u8 *p, const char *sig, unsigned n) {
    memcpy(p, sig, 4);
    set32(p + 4, n);
    p[8] = 3;
    fix_sum(p, n, 9);
}
__declspec(dllexport) int host_power_test(void) {
    u8 *mem = VirtualAlloc((void *)0x34000000, 4096, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    if (!mem)
        return __LINE__;
    int error = 0;
#define CHECK(expr)                                                                                \
    do {                                                                                           \
        if (!(expr)) {                                                                             \
            error = __LINE__;                                                                      \
            goto done;                                                                             \
        }                                                                                          \
    } while (0)
    u8 *rsdp = mem, *xsdt = mem + 128, *rsdt = mem + 256, *f = mem + 512;
    memcpy(rsdp, "RSD PTR ", 8);
    rsdp[15] = 2;
    set32(rsdp + 16, (u32)(uintptr_t)rsdt);
    set32(rsdp + 20, 36);
    set64(rsdp + 24, (u64)xsdt);
    fix_sum(rsdp, 20, 8);
    fix_sum(rsdp, 36, 32);
    set64(xsdt + 36, (u64)f);
    header(xsdt, "XSDT", 44);
    set32(rsdt + 36, (u32)(uintptr_t)f);
    header(rsdt, "RSDT", 40);
    set32(f + 48, 0xb2);
    f[52] = 0xa1;
    set32(f + 56, 0x1000);
    set32(f + 60, 0x2000);
    set32(f + 64, 0x300);
    f[88] = 4;
    f[89] = 2;
    f[149] = 32;
    set64(f + 152, 0xfed84000);
    header(f, "FACP", 244);
    ConfigEntry config = {
        {0x8868e871, 0xe4f1, 0x11d3, {0xbc, 0x22, 0, 0x80, 0xc7, 0x3c, 0x88, 0x81}}, rsdp};
    RuntimeServices rt = {0};
    rt.header.signature = UINT64_C(0x56524553544e5552);
    rt.header.size = sizeof rt;
    rt.reset = reset_stub;
    System st = {0};
    st.runtime = &rt;
    st.entry_count = 1;
    st.entries = &config;
    Descriptor map = {9, 0, (u64)mem, 0, 1, 0};
    use_mmio = true;
    control = 0;
    smi_calls = resets = 0;
    bad_io = false;
    status_a = status_b = BIT | 4;
    enable_a = enable_b = 2;
    power_discover(&st, &map, sizeof map, sizeof map);
    CHECK(firmware_can_reset());
    CHECK(!acpi_power_button(0) && smi_calls == 1);
    CHECK(!acpi_power_button(1) && smi_calls == 1 && enable_a == 2);
    control = 1;
    CHECK(!acpi_power_button(2));
    CHECK(enable_a == (BIT | 2) && enable_b == (BIT | 2) && status_a == 4 && status_b == 4);
    status_a |= BIT;
    status_b |= BIT;
    CHECK(acpi_power_button(3) && !acpi_power_button(3) && !acpi_power_button(4));
    CHECK(status_a == 4 && status_b == 4);
    status_b |= BIT;
    CHECK(acpi_power_button(5) && status_b == 4);
    firmware_reset(POWER_SHUTDOWN);
    CHECK(resets == 1 && last_type == 2);
    firmware_reset(POWER_REBOOT);
    CHECK(resets == 2 && last_type == 0);

    // Legacy RSDT and I/O ports; ignore an inaccessible XSDT instead of dereferencing it.
    set64(rsdp + 24, UINT64_MAX - 16);
    fix_sum(rsdp, 36, 32);
    header(f, "FACP", 116);
    use_mmio = false;
    enable_a = 0;
    power_discover(&st, &map, sizeof map, sizeof map);
    CHECK(!acpi_power_button(0) && (enable_a & BIT));
    status_a |= BIT;
    CHECK(acpi_power_button(1));
    set32(f + 112, 1u << 4);
    fix_sum(f, 116, 9);
    enable_a = 0;
    power_discover(&st, &map, sizeof map, sizeof map);
    status_a = BIT;
    CHECK(!acpi_power_button(0) && enable_a == 0 && status_a == BIT);
    set32(f + 112, 0);
    fix_sum(f, 116, 9);
    f[9]++;
    power_discover(&st, &map, sizeof map, sizeof map);
    CHECK(!acpi_power_button(0) && !acpi_power_button(1) && enable_a == 0);
    fix_sum(f, 116, 9);
    control = 0;
    power_discover(&st, &map, sizeof map, sizeof map);
    CHECK(!acpi_power_button(0) && !acpi_power_button(310));
    control = 1;
    CHECK(!acpi_power_button(320) && enable_a == 0 && smi_calls == 2);
    CHECK(decode_scancode(0xe0) == 0 && decode_scancode(0x5e) == KEY_POWER);
    CHECK(decode_scancode(0xe0) == 0 && decode_scancode(0x5e) == 0);
    CHECK(decode_scancode(0xe0) == 0 && decode_scancode(0xde) == 0);
    // The legacy path can discover the RSDP in the last 128 KiB of BIOS ROM.
    u8 *rom = VirtualAlloc((void *)0xe0000, 65536, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    CHECK(rom);
    memcpy(rom + 16, rsdp, 36);
    Descriptor ranges[] = {map, {0, 0, (u64)rom, 0, 16, 0}};
    u8 *dsdt = mem + 1024;
    const u8 s5[] = {8, 0x5c, '_', 'S', '5', '_', 0x12, 6, 2, 0x0a, 5, 0x0a, 5};
    memcpy(dsdt + 36, s5, sizeof s5);
    header(dsdt, "DSDT", 36 + sizeof s5);
    set32(f + 40, (u32)(uintptr_t)dsdt);
    fix_sum(f, 116, 9);
    bios_boot = true;
    bios_discover_power(ranges, 2, 0);
    CHECK(firmware_can_reset() && firmware_can_shutdown());
    firmware_reset(POWER_SHUTDOWN);
    CHECK(control == 0x3401);
    firmware_reset(POWER_REBOOT);
    CHECK(legacy_reset && !bad_io);
    VirtualFree(rom, 0, MEM_RELEASE);
done:
    bios_boot = false;
    VirtualFree(mem, 0, MEM_RELEASE);
    return error;
}
