#pragma once
#include <stdint.h>
// HaloOS x64 ABI v1: Microsoft x64 C convention, INT 80h, 4 integer arguments.
// Signed returns: negative error, zero success, or handle/byte count/PID as documented.
#define HPX_BASE UINT64_C(0x10000000000)
#define HALO_PATH 512
#define HALO_ARGS 16
#define HALO_ARG_BYTES 2048
#define HALO_IO 4096
enum HaloOp {
    H_EXIT = 1,
    H_PID,
    H_SLEEP,
    H_PRINT,
    H_SPAWN,
    H_WAIT,
    H_OPEN,
    H_READ,
    H_WRITE,
    H_SEEK,
    H_CLOSE,
    H_OPENDIR,
    H_NEXT,
    H_MKDIR,
    H_UNLINK,
    H_RENAME,
    H_STAT,
    H_CWD,
    H_CHDIR,
    H_SYNC,
    H_STAGE,
    H_COMMIT,
    H_CHECK_REMOVE,
    H_KILL
};
enum HaloError {
    H_INVALID = -1,
    H_NOENT = -2,
    H_EXISTS = -3,
    H_DENIED = -4,
    H_IOERR = -5,
    H_NOSPACE = -6,
    H_BUSY = -7,
    H_LIMIT = -8,
    H_NOTDIR = -9,
    H_BADIMAGE = -10,
    H_CANCELLED = -11,
    H_FAULT = -12,
    H_CROSS_DEVICE = -13
};
enum HaloOpen { H_RDONLY, H_CREATE_NEW, H_TRUNCATE, H_APPEND };
typedef struct {
    unsigned directory;
    unsigned size;
    char name[HALO_PATH];
} HaloEntry;
typedef struct {
    unsigned count;
    unsigned offset[HALO_ARGS];
    char bytes[HALO_ARG_BYTES];
} HaloArgs;
typedef int64_t HResult;
HResult halo_call(uint64_t op, uint64_t a, uint64_t b, uint64_t c);
#define HARG(x) ((uint64_t)(uintptr_t)(x))
#define call0(op) halo_call(op, 0, 0, 0)
#define call1(op, a) halo_call(op, HARG(a), 0, 0)
#define call2(op, a, b) halo_call(op, HARG(a), HARG(b), 0)
#define call3(op, a, b, c) halo_call(op, HARG(a), HARG(b), HARG(c))
