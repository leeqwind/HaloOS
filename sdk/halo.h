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
    H_KILL,
    H_SHELL_LINE,
    H_LAUNCH,
    H_CLEAR,
    H_TASK_INFO,
    H_DISK_INFO,
    H_DISK_ARM,
    H_DISK_INIT,
    H_DISK_SEED,
    H_POWER,
    H_SESSION,
    H_SYSTEM_INFO,
    H_TTY_OPEN,
    H_TTY_FRAME,
    H_TTY_KEY,
    H_REALPATH,
    H_REPLACE,
    H_NET_CONFIG,
    H_ECHO_START,
    H_ECHO_NEXT,
    H_ECHO_STOP,
    H_DETACH,
    H_FOREGROUND_WAIT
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
    H_CROSS_DEVICE = -13,
    H_CHANGED = -14,
    H_NOTEMPTY = -15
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

enum { HALO_ROWS = 56, HALO_COLS = 160, HALO_LINE_BYTES = HALO_COLS * 3 + 1 };
enum { HALO_UP = 130, HALO_DOWN, HALO_LEFT, HALO_RIGHT, HALO_PAGEUP, HALO_PAGEDOWN };
enum { HALO_TEXT_KEY = 0x110000 };
typedef struct {
    unsigned rows, columns;
} HaloTermSize;
typedef struct {
    char title[HALO_PATH + 8], status[256], hint[128];
    unsigned rows, cursor_row, cursor_col, insert;
    char lines[HALO_ROWS][HALO_LINE_BYTES];
} HaloFrame;
typedef struct {
    char magic[8], usage[180];
} HaloHpxHelp;
typedef struct {
    char magic[8], detail[768];
    HaloHpxHelp brief;
} HaloHpxHelpDetail;
typedef struct {
    unsigned pid, state;
    uint64_t slices;
    char name[96];
} HaloTask;
typedef struct {
    uint64_t sectors;
    unsigned ide, port;
    char state[80];
} HaloDisk;
typedef struct {
    uint64_t heap, memory, boot_ms;
    char version[80], network[160], power[100], button[100];
} HaloSystem;
enum HaloGrant {
    GRANT_DISK = 1,
    GRANT_POWER = 2,
    GRANT_NETWORK = 4,
    GRANT_MODEL = 8,
    GRANT_JOBS = 16
};
enum HaloSessionOp {
    SESSION_CHAT,
    SESSION_MODEL,
    SESSION_CONFIG,
    SESSION_SLASH,
    SESSION_ENDPOINT,
    SESSION_KEY,
    SESSION_KEY_SAVE,
    SESSION_KEY_CLEAR,
    SESSION_SAVE,
    SESSION_PROTOCOL
};
enum HaloNetOp { NET_SHOW, NET_DHCP, NET_STATIC, NET_V6_ADD, NET_V6_DEL };
typedef struct {
    char address[64], mask[64], gateway[64], dns[64];
} HaloNetConfig;
typedef struct {
    unsigned up, link, mtu, mode, count;
    unsigned char mac[6];
    char address[16], mask[16], gateway[16], dns[192];
    struct {
        char address[64];
        unsigned kind, state;
    } v6[8];
} HaloInterface;
enum HaloEchoKind { ECHO_RESOLVING, ECHO_TARGET, ECHO_REPLY, ECHO_TIMEOUT, ECHO_ERROR, ECHO_DONE };
typedef struct {
    unsigned kind, sequence, ms;
    char detail[100];
} HaloEcho;
typedef struct {
    unsigned existed, before_size, after_size;
    uint64_t before, after;
} HaloReplace;
