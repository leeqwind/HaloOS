#pragma once
#include "halo.h"
#include "../sdk/halo.h"
#include "ff.h"
enum { DISKS = 8, OPEN_FILES = 12 };
typedef struct {
    u64 sectors;
    unsigned port;
    bool online, needs_flush, ide;
} BlockDisk;
extern BlockDisk disks[DISKS];
extern unsigned disk_count;
void storage_probe(void);
void ide_probe(unsigned bus, unsigned dev, unsigned fn, unsigned programming_if);
bool ide_io(unsigned drive, u64 lba, unsigned count, void *buf, bool write);
bool ide_flush(unsigned drive);
bool fs_volume_ready(unsigned volume);
bool fs_root(const char *canonical);
const char *fs_fatpath(const char *canonical, char out[HALO_PATH]);
bool block_io(unsigned drive, u64 lba, unsigned sectors, void *buf, bool write);
bool block_flush(unsigned drive);
void worker_yield(void);
void worker_checkpoint(void);
typedef struct {
    unsigned kind, offset;
    int asset;
    union {
        FIL file;
        DIR dir;
    } obj;
    char path[HALO_PATH];
} FileHandle;
typedef struct {
    char cwd[HALO_PATH], stage[HALO_PATH], target[HALO_PATH];
    char moving_from[HALO_PATH], moving_to[HALO_PATH];
    FileHandle handles[OPEN_FILES];
} FsClient;
typedef struct {
    const char *name;
    const unsigned char *bytes;
    size_t size;
    bool seed_on_disk;
    unsigned grants;
    const char *usage;
} SeedFile;
extern const SeedFile seeds[];
extern const size_t seed_count;
void fs_probe(void);
int fs_format(unsigned drive);
const char *fs_disk_state(unsigned drive);
int fs_mounted(void);
int fs_seed(void);
int fs_path(FsClient *c, const char *name, char out[HALO_PATH], bool missing);
int fs_open(FsClient *c, const char *path, int mode, bool directory);
int fs_close(FsClient *c, int fd);
int fs_transfer(FsClient *c, int fd, void *data, unsigned n, bool write);
int fs_seek(FsClient *c, int fd, u32 offset);
int fs_next(FsClient *c, int fd, HaloEntry *entry);
int fs_stat(FsClient *c, const char *path, HaloEntry *entry);
int fs_mkdir(FsClient *c, const char *path);
int fs_remove(FsClient *c, const char *path);
int fs_move(FsClient *c, const char *src, const char *dst);
int fs_cd(FsClient *c, const char *path);
int fs_stage(FsClient *c, const char *dst, bool directory, char out[HALO_PATH]);
int fs_commit(FsClient *c);
int fs_release(FsClient *c);
int fs_sync(bool force_device_flush);
int fs_power_sync(void);
int fs_flush_handles(void);
bool fs_in_use(const char *path);
bool stage_private(FsClient *caller, const char *path);
bool fs_contains(const char *root, const char *path);
const char *os_error(int code);
