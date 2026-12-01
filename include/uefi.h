#pragma once
#include "halo.h"
// UEFI 2.x x64 ABI. Unused slots retain their specified table offsets.
typedef u64 Status;
typedef struct {
    u32 a;
    u16 b, c;
    u8 d[8];
} Guid;
typedef struct {
    u64 signature;
    u32 revision, size, crc, reserved;
} EfiHeader;
typedef struct {
    EfiHeader header;
    void *tpl[2];
    Status (*allocate_pages)(int, int, size_t, u64 *);
    void *free_pages;
    Status (*get_memory_map)(size_t *, void *, size_t *, size_t *, u32 *);
    void *allocate_pool;
    Status (*free_pool)(void *);
    void *events_and_protocols[19];
    Status (*exit_boot_services)(void *, size_t);
    void *miscellaneous[10];
    Status (*locate_protocol)(const Guid *, void *, void **);
} BootServices;
typedef struct {
    Guid guid;
    void *table;
} ConfigEntry;
typedef void (*ResetService)(unsigned type, Status status, size_t size, void *data);
typedef struct {
    EfiHeader header;
    void *before_reset[10];
    ResetService reset;
} RuntimeServices;
typedef struct {
    EfiHeader header;
    void *vendor;
    u32 revision;
    void *in_handle, *in, *out_handle, *out, *err_handle, *err;
    RuntimeServices *runtime;
    BootServices *boot;
    size_t entry_count;
    ConfigEntry *entries;
} System;
typedef struct {
    u32 version, width, height, format, mask[4], stride;
} ModeInfo;
typedef struct {
    u32 count, id;
    ModeInfo *info;
    size_t info_size;
    u64 fb;
    size_t fb_size;
} Mode;
typedef struct Gop Gop;
struct Gop {
    Status (*query)(Gop *, u32, size_t *, ModeInfo **);
    Status (*set)(Gop *, u32);
    void *blt;
    Mode *mode;
};
typedef struct {
    u32 type, pad;
    u64 physical, virt, pages, attr;
} Descriptor;
_Static_assert(offsetof(System, boot) == 96, "EFI_SYSTEM_TABLE layout");
_Static_assert(offsetof(System, entries) == 112, "EFI configuration table");
_Static_assert(offsetof(RuntimeServices, reset) == 104, "EFI ResetSystem slot");
_Static_assert(offsetof(BootServices, exit_boot_services) == 232, "ExitBootServices slot");
_Static_assert(offsetof(BootServices, locate_protocol) == 320, "LocateProtocol slot");
Status efi_main(void *, System *);
