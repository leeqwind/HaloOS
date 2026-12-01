#include "storage.h"
#include <intrin.h>
BlockDisk disks[DISKS];
unsigned disk_count;
// One non-NCQ slot per disk. Quarantine on timeout: DMA storage stays private to that port.
typedef struct {
    __declspec(align(1024)) u8 headers[1024];
    __declspec(align(256)) u8 fis[256];
    __declspec(align(128)) u8 table[256];
    __declspec(align(4096)) u8 data[256 * 1024];
    volatile u32 *port;
} AhciPort;
static AhciPort ports[DISKS];
enum { CLB = 0, FB = 2, IS = 4, IE = 5, CMD = 6, TFD = 8, SIG = 9, SSTS = 10, SERR = 12, CI = 14 };
static bool wait_clear(volatile u32 *reg, u32 mask) {
    u64 start = ticks;
    while (*reg & mask) {
        if (ticks - start > 300)
            return false;
        worker_yield();
    }
    return true;
}
static void dma_pointer(volatile u32 *regs, uintptr_t addr) {
    regs[0] = (u32)addr;
    regs[1] = (u32)((u64)addr >> 32);
}
static bool issue(unsigned idx, u8 op, u64 lba, unsigned sectors, unsigned bytes, bool write) {
    AhciPort *s = &ports[idx];
    volatile u32 *p = s->port;
    if (!disks[idx].online || bytes > sizeof s->data)
        return false;
    if (!wait_clear(p + TFD, 0x88))
        goto failed;
    memset(s->table, 0, sizeof s->table);
    u8 *f = s->table;
    f[0] = 0x27;
    f[1] = 0x80;
    f[2] = op;
    f[7] = 0x40;
    f[4] = (u8)lba;
    f[5] = (u8)(lba >> 8);
    f[6] = (u8)(lba >> 16);
    f[8] = (u8)(lba >> 24);
    f[9] = (u8)(lba >> 32);
    f[10] = (u8)(lba >> 40);
    f[12] = (u8)sectors;
    f[13] = (u8)(sectors >> 8);
    u32 *header = (u32 *)s->headers;
    header[0] = 5 | (write ? 64 : 0) | (bytes ? 1u << 16 : 0);
    header[1] = 0;
    dma_pointer(header + 2, (uintptr_t)s->table);
    if (bytes) {
        u32 *prd = (u32 *)(s->table + 128);
        dma_pointer(prd, (uintptr_t)s->data);
        prd[3] = bytes - 1;
    }
    p[IS] = ~0u;
    _mm_mfence();
    p[CI] = 1;
#ifdef HALO_AHCI_FIXTURE
    extern void fixture_command(volatile u32 * regs);
    fixture_command(p);
#endif
    u64 start = ticks;
    while (p[CI] & 1) {
        if ((p[IS] & (1u << 30)) || ticks - start > 500)
            goto failed;
        for (unsigned i = 0; i < 64; i++)
            _mm_pause();
        if (p[CI] & 1)
            worker_yield();
    }
    _mm_lfence();
    if ((p[TFD] & 1) || (p[IS] & (1u << 30)) || (bytes && ((volatile u32 *)header)[1] != bytes))
        goto failed;
    return true;
failed:
    disks[idx].online = false;
    p[CMD] &= ~1u;
    return false;
}
static void scan_controllers(bool ide) {
    for (unsigned bus = 0; bus < 256; bus++) {
        worker_checkpoint();
        for (unsigned dev = 0; dev < 32; dev++)
            for (unsigned fn = 0; fn < 8; fn++) {
                u32 id = pci_read(bus, dev, fn, 0);
                if ((id & 65535) == 65535) {
                    if (!fn)
                        break;
                    continue;
                }
                u32 class_code = pci_read(bus, dev, fn, 8);
                if (ide) {
                    if ((class_code >> 16) == 0x0101)
                        ide_probe(bus, dev, fn, (class_code >> 8) & 255);
                    continue;
                }
                if ((class_code >> 8) != 0x010601)
                    continue;
                u32 bar = pci_read(bus, dev, fn, 0x24);
                if (!bar || (bar & 7))
                    continue;
                volatile u32 *h = (volatile u32 *)(uintptr_t)(bar & ~15u);
                pci_write(bus, dev, fn, 4, (pci_read(bus, dev, fn, 4) & 65535) | 6);
                if (h[9] & 1) {
                    h[10] |= 2;
                    if (!wait_clear(h + 10, 17))
                        continue;
                }
                h[1] = (h[1] | 0x80000000) & ~2u;
                for (unsigned n = 0; n < 32 && disk_count < DISKS; n++) {
                    if (!(h[3] & (1u << n)))
                        continue;
                    volatile u32 *p = h + 0x40 + n * 0x20;
                    if ((p[SSTS] & 15) != 3)
                        continue;
                    // Firmware may not have fetched the signature yet. An unclassified
                    // port must still complete IDENTIFY DEVICE before any disk writes.
                    u32 sig = p[SIG];
                    if (sig != 0x101 && sig != UINT32_MAX && sig != 0)
                        continue;
                    unsigned i = disk_count++;
                    AhciPort *s = &ports[i];
                    s->port = p;
                    disks[i].port = n;
                    if (!(h[0] >> 31) && (uintptr_t)(s + 1) > UINT32_MAX)
                        continue;
                    if (!wait_clear(p + CI, ~0u) || !wait_clear(p + 13, ~0u))
                        continue;
                    p[CMD] &= ~1u;
                    if (!wait_clear(p + CMD, 1 << 15))
                        continue;
                    p[CMD] &= ~16u;
                    if (!wait_clear(p + CMD, 1 << 14))
                        continue;
                    dma_pointer(p + CLB, (uintptr_t)s->headers);
                    dma_pointer(p + FB, (uintptr_t)s->fis);
                    p[IE] = 0;
                    p[SERR] = ~0u;
                    p[IS] = ~0u;
                    p[CMD] |= 16;
                    p[CMD] |= 1;
                    disks[i].online = true;
                    if (!issue(i, 0xec, 0, 0, 512, false))
                        continue;
                    u16 *w = (u16 *)s->data;
                    u64 capacity;
                    memcpy(&capacity, w + 100, 8);
                    if (!(w[83] & (1 << 10)) ||
                        ((w[106] & 0xd000) == 0x5000 && (w[117] != 256 || w[118])) || !capacity) {
                        disks[i].online = false;
                        continue;
                    }
                    disks[i].sectors = capacity;
                }
            }
    }
}
void storage_probe(void) {
    scan_controllers(false); // Preserve SATA disk order when adding an IDE controller.
    scan_controllers(true);
}
bool block_io(unsigned d, u64 lba, unsigned count, void *buf, bool write) {
    if (d >= disk_count || !count || lba >= disks[d].sectors || count > disks[d].sectors - lba)
        return false;
    if (disks[d].ide)
        return disks[d].online && ide_io(d, lba, count, buf, write);
    while (count) {
        unsigned n = count > 512 ? 512 : count;
        unsigned bytes = n * 512;
        AhciPort *s = &ports[d];
        if (write) {
            disks[d].needs_flush = true;
            memcpy(s->data, buf, bytes);
        }
        if (!issue(d, write ? 0x35 : 0x25, lba, n, bytes, write))
            return false;
        if (!write)
            memcpy(buf, s->data, bytes);
        count -= n;
        lba += n;
        buf = (u8 *)buf + bytes;
        worker_checkpoint();
    }
    return true;
}
bool block_flush(unsigned d) {
    if (d >= disk_count || !disks[d].online ||
        !(disks[d].ide ? ide_flush(d) : issue(d, 0xea, 0, 0, 0, false)))
        return false;
    disks[d].needs_flush = false;
    return true;
}
