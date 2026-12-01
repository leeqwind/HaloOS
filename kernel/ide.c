#include "storage.h"
#include <intrin.h>

// One storage worker owns the ATA task file while a PIO request is in flight.
typedef struct {
    u16 base, control;
    u8 unit;
    bool lba48;
} Ata;
static Ata devices[DISKS];
static bool fail_channel(unsigned d) {
    // An unfinished PIO command owns the shared task file, including its sibling.
    for (unsigned i = 0; i < disk_count; i++)
        if (disks[i].ide && devices[i].base == devices[d].base)
            disks[i].online = false;
    return false;
}
#ifdef HALO_AHCI_FIXTURE
u8 ata_in(u16 port);
void ata_out(u16 port, u8 value);
u16 ata_read(u16 port);
void ata_write(u16 port, u16 value);
#else
#define ata_in __inbyte
#define ata_out __outbyte
#define ata_read __inword
#define ata_write __outword
#endif
static void settle(Ata a) {
    for (unsigned i = 0; i < 4; i++)
        ata_in(a.control);
}
static bool wait_status(Ata a, bool data) {
    u64 start = ticks;
    do {
        u8 s = ata_in(a.base + 7);
        if (!s || s == 0xff)
            return false;
        if (!(s & 0x80)) {
            if (s & 0x21)
                return false;
            if (!!(s & 8) == data)
                return true;
        }
        worker_checkpoint();
    } while (ticks - start <= 300);
    return false;
}
static void select_unit(Ata a, unsigned head) {
    ata_out(a.base + 6, (u8)(0xe0 | (a.unit << 4) | head));
    settle(a);
}
static void identify(Ata a, unsigned port) {
    select_unit(a, 0);
    for (unsigned i = 2; i <= 5; i++)
        ata_out(a.base + i, 0);
    ata_out(a.base + 7, 0xec);
    settle(a);
    if (!wait_status(a, true))
        return; // Empty target or packet device.
    u16 words[256];
    for (unsigned i = 0; i < 256; i++)
        words[i] = ata_read(a.base);
    if (!wait_status(a, false) || (words[0] & 0x8000) || !(words[49] & 0x200) ||
        ((words[106] & 0xd000) == 0x5000 && (words[117] != 256 || words[118])))
        return;
    a.lba48 = (words[83] & 0xc400) == 0x4400;
    u64 capacity = 0;
    memcpy(&capacity, words + (a.lba48 ? 100 : 60), a.lba48 ? 8 : 4);
    if (!capacity || capacity > (a.lba48 ? 1ull << 48 : 1ull << 28))
        return;
    devices[disk_count] = a;
    disks[disk_count++] = (BlockDisk){capacity, port, true, false, true};
}
static u16 io_bar(unsigned bus, unsigned dev, unsigned fn, unsigned reg) {
    u32 bar = pci_read(bus, dev, fn, reg);
    return (bar & 1) && bar <= 0xfff9 ? (u16)(bar & ~3u) : 0;
}
void ide_probe(unsigned bus, unsigned dev, unsigned fn, unsigned programming_if) {
    pci_write(bus, dev, fn, 4, (pci_read(bus, dev, fn, 4) & 0xffff) | 1);
    for (unsigned ch = 0; ch < 2; ch++) {
        Ata a = {ch ? 0x170 : 0x1f0, ch ? 0x376 : 0x3f6};
        if (programming_if & (1u << (2 * ch))) {
            a.base = io_bar(bus, dev, fn, 0x10 + ch * 8);
            a.control = io_bar(bus, dev, fn, 0x14 + ch * 8);
            if (!a.base || !a.control)
                continue;
            a.control += 2;
        }
        ata_out(a.control, 2); // nIEN: poll both devices on this channel.
        for (a.unit = 0; a.unit < 2 && disk_count < DISKS; a.unit++)
            identify(a, ch * 2 + a.unit);
    }
}
bool ide_io(unsigned d, u64 lba, unsigned count, void *buf, bool write) {
    Ata a = devices[d];
    u8 *bytes = buf;
    if (write)
        disks[d].needs_flush = true;
    while (count) {
        unsigned n = count > 128 ? 128 : count;
        select_unit(a, a.lba48 ? 0 : (unsigned)(lba >> 24) & 15);
        if (a.lba48) {
            ata_out(a.base + 2, 0);
            for (unsigned j = 0; j < 3; j++)
                ata_out(a.base + 3 + j, (u8)(lba >> (24 + 8 * j)));
        }
        ata_out(a.base + 2, (u8)n);
        for (unsigned j = 0; j < 3; j++)
            ata_out(a.base + 3 + j, (u8)(lba >> (8 * j)));
        ata_out(a.base + 7, a.lba48 ? (write ? 0x34 : 0x24) : (write ? 0x30 : 0x20));
        for (unsigned sector = 0; sector < n; sector++) {
            settle(a);
            if (!wait_status(a, true))
                goto failed;
            for (unsigned j = 0; j < 256; j++, bytes += 2) {
                if (write)
                    ata_write(a.base, (u16)(bytes[0] | (bytes[1] << 8)));
                else {
                    u16 word = ata_read(a.base);
                    memcpy(bytes, &word, 2);
                }
            }
            worker_checkpoint();
        }
        settle(a);
        if (!wait_status(a, false))
            goto failed;
        count -= n;
        lba += n;
    }
    return true;
failed:
    return fail_channel(d);
}
bool ide_flush(unsigned d) {
    Ata a = devices[d];
    select_unit(a, 0);
    ata_out(a.base + 7, a.lba48 ? 0xea : 0xe7);
    settle(a);
    return wait_status(a, false) || fail_channel(d);
}
