#include "storage.h"
#include "diskio.h"
static FATFS volume;
static int active = -1;
static u32 first_sector, partition_size;
enum DiskState { UNKNOWN, EMPTY, FORMATTING, FAT, UNSUPPORTED };
static enum DiskState states[DISKS];
static __declspec(align(4096)) u8 scratch[256 * 1024];
static const char marker[] = "HaloOS FAT32 initialization v1";
static u32 rd32(const u8 *p) {
    u32 n;
    memcpy(&n, p, 4);
    return n;
}
static void wr32(u8 *p, u32 n) {
    memcpy(p, &n, 4);
}
int fs_mounted(void) {
    return active >= 0 && disks[active].online && volume.fs_type == FS_FAT32 ? active : -1;
}
const char *fs_disk_state(unsigned i) {
    if (i >= disk_count || !disks[i].online)
        return "offline";
    if ((int)i == fs_mounted())
        return "mounted /data";
    static const char *names[] = {"unknown", "unpartitioned (blank check required)",
                                  "interrupted init", "FAT32 partition", "existing/unsupported"};
    return names[states[i]];
}
DSTATUS disk_status(BYTE d) {
    return d || active < 0 || !disks[active].online ? STA_NOINIT : 0;
}
DSTATUS disk_initialize(BYTE d) {
    return disk_status(d);
}
static DRESULT transfer(BYTE d, LBA_t start, UINT n, void *buf, bool write) {
    if (disk_status(d))
        return RES_NOTRDY;
    if (!n || start >= partition_size || n > partition_size - start)
        return RES_PARERR;
    return block_io(active, (u64)first_sector + start, n, buf, write) ? RES_OK : RES_ERROR;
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
        return block_flush(active) ? RES_OK : RES_ERROR;
    case GET_SECTOR_COUNT:
        *(LBA_t *)ptr = partition_size;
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
static int mount_disk(unsigned d, u32 start, u32 count) {
    active = d;
    first_sector = start;
    partition_size = count;
    if (f_mount(&volume, "", 1) == FR_OK && volume.fs_type == FS_FAT32)
        return 0;
    f_mount(NULL, "", 0);
    active = -1;
    return H_IOERR;
}
void fs_probe(void) {
    for (unsigned d = 0; d < disk_count; d++) {
        u32 start = 0, count = 0;
        states[d] = inspect(d, &start, &count);
        if (states[d] == FAT && active < 0 && mount_disk(d, start, count) < 0)
            states[d] = UNSUPPORTED;
    }
}
int fs_seed(void) {
    if (fs_mounted() < 0)
        return H_NOENT;
    FRESULT r = f_mkdir("/bin");
    if (r != FR_OK && r != FR_EXIST)
        return H_IOERR;
    for (size_t i = 0; i < seed_count; i++) {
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
    if (d >= disk_count || !disks[d].online || active >= 0)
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
    active = d;
    first_sector = 2048;
    partition_size = (u32)total - first_sector;
    MKFS_PARM opts = {0};
    opts.fmt = FM_FAT32 | FM_SFD;
    opts.n_fat = 2;
    opts.au_size = total < 2097152 ? 1024 : 0;
    if (f_mkfs("", &opts, scratch, sizeof scratch) != FR_OK)
        goto fail;
    // FatFs sees a partition-relative block device. Supply the disk-relative BPB offset.
    if (!block_io(d, first_sector, 1, scratch, false))
        goto fail;
    wr32(scratch + 28, first_sector);
    unsigned backup = (unsigned)scratch[50] | ((unsigned)scratch[51] << 8);
    if (!backup || backup >= partition_size ||
        !block_io(d, first_sector + backup, 1, scratch, true) ||
        !block_io(d, first_sector, 1, scratch, true) || !block_flush(d) ||
        mount_disk(d, first_sector, partition_size) < 0)
        goto fail;
    if (fs_seed() < 0)
        goto fail;
    memset(scratch, 0, 512);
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
    f_mount(NULL, "", 0);
    active = -1;
    return H_IOERR;
}
int fs_sync(bool force_device_flush) {
    if (active < 0)
        return H_NOENT;
    if (fs_mounted() < 0)
        return H_IOERR;
    int rc = fs_flush_handles();
    if (rc < 0)
        return rc;
    if ((force_device_flush || disks[active].needs_flush) && !block_flush(active))
        return H_IOERR;
    return 0;
}
int fs_power_sync(void) {
    // An offline mounted volume is a sync failure. A machine booted with just the ISO is valid.
    if (active >= 0 && fs_sync(true) < 0)
        return H_IOERR;
    for (unsigned i = 0; i < disk_count; i++)
        if (disks[i].needs_flush && !block_flush(i))
            return H_IOERR;
    return 0;
}
