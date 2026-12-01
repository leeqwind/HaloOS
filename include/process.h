#pragma once
#include "storage.h"
#include "console.h"
enum { TASKS = 10, PAGE = 4096, USER_PAGES = 512, STACK_PAGES = 24 };
#define USER_END (HPX_BASE + (u64)USER_PAGES * PAGE)
typedef struct {
    u64 r15, r14, r13, r12, r11, r10, r9, r8, rdi, rsi, rbp, rbx, rdx, rcx, rax, vector, error, rip,
        cs, flags, rsp, ss;
} UserFrame;
typedef struct {
    __declspec(align(4096)) u64 root[512], pdpt[512], pd[512], pt[512];
} AddressSpace;
typedef enum { UNUSED, READY, SLEEPING, WAIT_IO, WAIT_CHILD, FINISHING, WAIT_INPUT } TaskState;
typedef struct {
    AddressSpace space;
    __declspec(align(16)) u8 fx[512], kernel_stack[16384];
    UserFrame frame;
    FsClient fs;
    u32 pid, parent, waiting, grants;
    TaskState state;
    bool in_service, cancel, detached, background;
    u64 wake, slices;
    int exit_code;
    char name[96];
} Task;
extern Task tasks[TASKS];
extern bool process_enabled;
extern u64 system_root;
void process_init(void);
bool process_poll(void);
void storage_poll(void);
void task_io(Task *t);
void task_exit(Task *t, int code);
int task_spawn(u32 parent, const char *cwd, const char *path, const HaloArgs *args);
int task_wait(Task *t, u32 pid);
int task_kill(u32 pid);
int task_reap(Task *t);
Task *task_find(u32 pid);
int task_last(u32 pid, int *code);
unsigned page_available(void);
void space_init(AddressSpace *s);
void space_drop(AddressSpace *s);
bool space_range(AddressSpace *s, u64 va, size_t n, bool write);
bool space_read(AddressSpace *s, u64 va, void *dst, size_t n);
bool space_write(AddressSpace *s, u64 va, const void *src, size_t n);
bool space_string(AddressSpace *s, u64 va, char *dst, size_t cap);
int load_hpx(Task *t, const u8 *image, size_t length, const HaloArgs *args);
void user_enter(UserFrame *frame, void *fx, u64 root);
void user_cpu_init(void);
void set_trap(unsigned vector, void (*fn)(void), bool user);
void worker_start(void);
bool os_command(const char *);

extern u32 shell_pid, tty_foreground;
void terminal_task_exit(u32 pid);
int tool_service(Task *t);
void start_shell(void);
int replace_from_user(Task *, u64 path, u64 request);
