#include "storage.h"
#include "diskio.h"
typedef struct {
    FATFS fs;
    unsigned disk;
    u32 first, size;
} Volume;
static Volume volumes[DISKS];
static unsigned volume_count;
_Static_assert(DISKS == FF_VOLUMES && DISKS <= 10, "numeric FatFs drives");
static const char *drive_names[] = {"0:", "1:", "2:", "3:", "4:", "5:", "6:", "7:"};
static const char *mount_names[] = {"mounted /data",  "mounted /data1", "mounted /data2",
                                    "mounted /data3", "mounted /data4", "mounted /data5",
                                    "mounted /data6", "mounted /data7"};
static int find_disk(unsigned d) {
    for (unsigned v = 0; v < volume_count; v++)
        if (volumes[v].disk == d)
            return (int)v;
    return -1;
}
bool fs_volume_ready(unsigned v) {
    return v < volume_count && disks[volumes[v].disk].online && volumes[v].fs.fs_type == FS_FAT32;
}
enum DiskState { UNKNOWN, EMPTY, FORMATTING, FAT, UNSUPPORTED };
static enum DiskState states[DISKS];
static __declspec(align(4096)) u8 scratch[256 * 1024];
static const char marker[] = "HaloOS FAT32 initialization v1";
// A hint in the unused MBR bootstrap area of newly initialized data disks
// keeps the original settings volume first when a second bus enumerates earlier.
static const char mount_hint[] = "HaloOS mount order";
static u32 rd32(const u8 *p) {
    u32 n;
    memcpy(&n, p, 4);
    return n;
}
static void wr32(u8 *p, u32 n) {
    memcpy(p, &n, 4);
}
int fs_mounted(void) {
    return fs_volume_ready(0) ? (int)volumes[0].disk : -1;
}
const char *fs_disk_state(unsigned i) {
    if (i >= disk_count || !disks[i].online)
        return "offline";
    int v = find_disk(i);
    if (v >= 0 && fs_volume_ready(v))
        return mount_names[v];
    static const char *names[] = {"unknown", "unpartitioned (blank check required)",
                                  "interrupted init", "FAT32 partition", "existing/unsupported"};
    return names[states[i]];
}
DSTATUS disk_status(BYTE d) {
    return d >= volume_count || !disks[volumes[d].disk].online ? STA_NOINIT : 0;
}
DSTATUS disk_initialize(BYTE d) {
    return disk_status(d);
}
static DRESULT transfer(BYTE d, LBA_t start, UINT n, void *buf, bool write) {
    if (disk_status(d))
        return RES_NOTRDY;
    Volume *v = &volumes[d];
    if (!n || start >= v->size || n > v->size - start)
        return RES_PARERR;
    return block_io(v->disk, (u64)v->first + start, n, buf, write) ? RES_OK : RES_ERROR;
}
DRESULT disk_read(BYTE d, BYTE *buf, LBA_t start, UINT n) {
    return transfer(d, start, n, buf, false);
}
DRESULT disk_write(BYTE d, const BYTE *buf, LBA_t start, UINT n) {
    return transfer(d, start, n, (void *)buf, true);
}
DRESULT disk_ioctl(BYTE d, BYTE cmd, void *ptr) {
    if (disk_status(d))
        return RES_NOTRDY;
    switch (cmd) {
    case CTRL_SYNC:
        return block_flush(volumes[d].disk) ? RES_OK : RES_ERROR;
    case GET_SECTOR_COUNT:
        *(LBA_t *)ptr = volumes[d].size;
        return RES_OK;
    case GET_SECTOR_SIZE:
        *(WORD *)ptr = 512;
        return RES_OK;
    case GET_BLOCK_SIZE:
        *(DWORD *)ptr = 1;
        return RES_OK;
    default:
        return RES_PARERR;
    }
}
static bool zeroes(const void *buf, size_t bytes) {
    const u64 *p = buf;
    for (size_t i = 0; i < bytes / 8; i++)
        if (p[i])
            return false;
    return true;
}
static bool valid_marker(unsigned d) {
    if (disks[d].sectors > UINT32_MAX || memcmp(scratch, marker, sizeof marker) ||
        rd32(scratch + 64) != (u32)disks[d].sectors)
        return false;
    u8 expected[512] = {0};
    memcpy(expected, marker, sizeof marker);
    wr32(expected + 64, (u32)disks[d].sectors);
    return !memcmp(expected, scratch, 512);
}
static enum DiskState inspect(unsigned d, u32 *start, u32 *count) {
    if (!block_io(d, 0, 1, scratch, false))
        return UNKNOWN;
    if (valid_marker(d))
        return FORMATTING;
    if (zeroes(scratch, 512))
        return EMPTY;
    if (scratch[510] != 0x55 || scratch[511] != 0xaa)
        return UNSUPPORTED;
    for (unsigned i = 0; i < 4; i++) {
        const u8 *e = scratch + 446 + 16 * i;
        if (e[4] == 0xee)
            return UNSUPPORTED;
    }
    for (unsigned i = 0; i < 4; i++) {
        const u8 *e = scratch + 446 + 16 * i;
        if (e[4] != 0x0c && e[4] != 0x0b)
            continue;
        u32 l = rd32(e + 8), n = rd32(e + 12);
        if (l && n && l < disks[d].sectors && n <= disks[d].sectors - l) {
            *start = l;
            *count = n;
            return FAT;
        }
    }
    return UNSUPPORTED;
}
static unsigned add_volume(unsigned d, u32 start, u32 count) {
    unsigned v = volume_count++;
    volumes[v].disk = d;
    volumes[v].first = start;
    volumes[v].size = count;
    return v;
}
static bool mount_volume(unsigned v) {
    return f_mount(&volumes[v].fs, drive_names[v], 1) == FR_OK && fs_volume_ready(v);
}
// Only the most recently reserved slot can fail during probe or initialization.
static void discard_volume(unsigned v) {
    f_mount(NULL, drive_names[v], 0);
    volume_count--;
}
void fs_probe(void) {
    u32 starts[DISKS] = {0}, counts[DISKS] = {0};
    unsigned rank[DISKS];
    for (unsigned d = 0; d < disk_count; d++) {
        states[d] = inspect(d, &starts[d], &counts[d]);
        unsigned slot = scratch[sizeof mount_hint];
        rank[d] = memcmp(scratch, mount_hint, sizeof mount_hint) || slot >= DISKS ? 1
                  : slot                                                          ? slot + 1
                                                                                  : 0;
    }
    for (unsigned order = 0; order <= DISKS; order++)
        for (unsigned d = 0; d < disk_count; d++) {
            if (states[d] != FAT || rank[d] != order)
                continue;
            unsigned v = add_volume(d, starts[d], counts[d]);
            if (!mount_volume(v)) {
                discard_volume(v);
                states[d] = UNSUPPORTED;
            }
        }
}
int fs_seed(void) {
    if (fs_mounted() < 0)
        return H_NOENT;
    FRESULT r = f_mkdir("/bin");
    if (r != FR_OK && r != FR_EXIST)
        return H_IOERR;
    for (size_t i = 0; i < seed_count; i++) {
        if (!seeds[i].seed_on_disk)
            continue;
        FIL file;
        FILINFO info;
        char path[HALO_PATH] = "/bin/";
        if (strlen(seeds[i].name) >= sizeof path - strlen(path))
            return H_LIMIT;
        append(path, sizeof path, seeds[i].name);
        r = f_stat(path, &info);
        if (r == FR_OK) {
            if (info.fattrib & AM_DIR)
                return H_DENIED;
            continue;
        }
        if (r != FR_NO_FILE)
            return H_IOERR;
        char tmp[64];
        for (unsigned attempt = 0; attempt < 100; attempt++) {
            strcpy(tmp, "/bin/.halo-seed-");
            format_uint(tmp, sizeof tmp, attempt);
            r = f_open(&file, tmp, FA_CREATE_NEW | FA_WRITE);
            if (r != FR_EXIST)
                break;
        }
        if (r != FR_OK)
            return H_IOERR;
        UINT actual = 0;
        r = f_write(&file, seeds[i].bytes, (UINT)seeds[i].size, &actual);
        FRESULT closed = f_close(&file);
        if (r != FR_OK || closed != FR_OK || actual != seeds[i].size ||
            f_rename(tmp, path) != FR_OK) {
            f_unlink(tmp);
            return H_IOERR;
        }
    }
    return fs_sync(true);
}
int fs_format(unsigned d) {
    if (d >= disk_count || !disks[d].online || find_disk(d) >= 0)
        return H_DENIED;
    u64 total = disks[d].sectors;
    if (total < 262144 || total > UINT32_MAX)
        return H_LIMIT;
    u32 start = 0, n = 0;
    enum DiskState state = inspect(d, &start, &n);
    if (state != EMPTY && state != FORMATTING)
        return H_DENIED;
    // Protect unpartitioned disks with data anywhere, including backup GPT and raw volumes.
    if (state == EMPTY) {
        for (u64 pos = 0; pos < total;) {
            unsigned blocks = total - pos > 512 ? 512 : (unsigned)(total - pos);
            if (!block_io(d, pos, blocks, scratch, false))
                return H_IOERR;
            if (!zeroes(scratch, blocks * 512)) {
                states[d] = UNSUPPORTED;
                return H_DENIED;
            }
            pos += blocks;
            worker_checkpoint();
        }
        memset(scratch, 0, 512);
        memcpy(scratch, marker, sizeof marker);
        wr32(scratch + 64, (u32)total);
        if (!block_io(d, 0, 1, scratch, true) || !block_flush(d))
            return H_IOERR;
    }
    states[d] = FORMATTING;
    u32 first_sector = 2048, partition_size = (u32)total - first_sector;
    unsigned v = add_volume(d, first_sector, partition_size);
    MKFS_PARM opts = {0};
    opts.fmt = FM_FAT32 | FM_SFD;
    opts.n_fat = 2;
    opts.au_size = total < 2097152 ? 1024 : 0;
    if (f_mkfs(drive_names[v], &opts, scratch, sizeof scratch) != FR_OK)
        goto fail;
    // FatFs sees a partition-relative block device. Supply the disk-relative BPB offset.
    if (!block_io(d, first_sector, 1, scratch, false))
        goto fail;
    wr32(scratch + 28, first_sector);
    unsigned backup = (unsigned)scratch[50] | ((unsigned)scratch[51] << 8);
    if (!backup || backup >= partition_size ||
        !block_io(d, first_sector + backup, 1, scratch, true) ||
        !block_io(d, first_sector, 1, scratch, true) || !block_flush(d) || !mount_volume(v))
        goto fail;
    if (v == 0 && fs_seed() < 0)
        goto fail;
    memset(scratch, 0, 512);
    memcpy(scratch, mount_hint, sizeof mount_hint);
    scratch[sizeof mount_hint] = (u8)v;
    u8 *e = scratch + 446;
    e[4] = 0x0c;
    e[1] = 0x20;
    e[2] = 0x21;
    e[5] = 0xfe;
    e[6] = 0xff;
    e[7] = 0xff;
    wr32(e + 8, 2048);
    wr32(e + 12, partition_size);
    scratch[510] = 0x55;
    scratch[511] = 0xaa;
    if (!block_io(d, 0, 1, scratch, true) || !block_flush(d))
        goto fail;
    states[d] = FAT;
    return 0;
fail:
    discard_volume(v);
    return H_IOERR;
}
int fs_sync(bool force_device_flush) {
    if (!volume_count)
        return H_NOENT;
    int rc = fs_flush_handles();
    for (unsigned v = 0; v < volume_count; v++) {
        unsigned d = volumes[v].disk;
        if (!fs_volume_ready(v) ||
            ((force_device_flush || disks[d].needs_flush) && !block_flush(d)))
            rc = H_IOERR;
    }
    return rc;
}
int fs_power_sync(void) {
    // An offline mounted volume is a sync failure. A machine booted with just the ISO is valid.
    if (volume_count && fs_sync(true) < 0)
        return H_IOERR;
    for (unsigned i = 0; i < disk_count; i++)
        if (disks[i].needs_flush && !block_flush(i))
            return H_IOERR;
    return 0;
}
