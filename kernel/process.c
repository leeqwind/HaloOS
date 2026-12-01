#include "process.h"
#include <intrin.h>
Task tasks[TASKS];
bool process_enabled;
static u32 next_pid, turn;
static struct {
    u32 pid;
    int code;
} exited[32];
static unsigned exit_next;
extern u64 gdt[], trap_table[];
void user_syscall(void);
void load_task_register(void);
static __declspec(align(16)) u8 tss[104];
void user_cpu_init(void) {
    int feat[4];
    __cpuid(feat, 0x80000000);
    if ((u32)feat[0] < 0x80000001)
        return;
    __cpuid(feat, 0x80000001);
    if (!(feat[3] & (1 << 20)))
        return;
    // User code gets x87/SSE state, a closed I/O bitmap, and supervisor-only machine registers.
    __writemsr(0xc0000080, (__readmsr(0xc0000080) | (1ull << 11)) & ~1ull);
    __writecr4(__readcr4() & ~((1ull << 16) | (1ull << 18)));
    __writecr0(__readcr0() | (1ull << 16));
    __cpuid(feat, 1);
    if (feat[3] & (1 << 11))
        __writemsr(0x174, 0);
    u64 addr = (u64)tss;
    tss[102] = sizeof tss;
    gdt[5] = 103 | ((addr & 0xffffff) << 16) | (0x89ull << 40) | ((addr & 0xff000000ull) << 32);
    gdt[6] = addr >> 32;
    load_task_register();
    system_root = __readcr3();
    for (unsigned i = 0; i < 32; i++)
        set_trap(i, (void (*)(void))trap_table[i], false);
    set_trap(128, user_syscall, true);
    process_enabled = true;
}
Task *task_find(u32 pid) {
    for (unsigned i = 0; i < TASKS; i++)
        if (tasks[i].state != UNUSED && tasks[i].pid == pid)
            return tasks + i;
    return NULL;
}
int task_last(u32 pid, int *code) {
    if (!pid)
        return H_NOENT;
    for (unsigned i = 0; i < 32; i++)
        if (exited[i].pid == pid) {
            *code = exited[i].code;
            return 0;
        }
    return H_NOENT;
}
int task_spawn(u32 parent, const char *cwd, const char *path, const HaloArgs *args) {
    if (!process_enabled)
        return H_DENIED;
    Task *t = NULL;
    for (unsigned i = 0; i < TASKS; i++)
        if (tasks[i].state == UNUSED) {
            t = tasks + i;
            break;
        }
    if (!t)
        return H_LIMIT;
    memset(t, 0, sizeof *t);
    strcpy(t->fs.cwd, cwd);
    HaloEntry info;
    int rc = fs_stat(&t->fs, path, &info);
    if (rc < 0)
        return rc;
    if (info.directory || !info.size || info.size > 1024 * 1024)
        return H_BADIMAGE;
    int fd = fs_open(&t->fs, path, H_RDONLY, false);
    if (fd < 0)
        return fd;
    FileHandle *h = &t->fs.handles[fd];
    if (parent == shell_pid && h->kind == 3)
        t->grants = seeds[h->asset].grants;
    // Keep one slot available for inspecting or stopping jobs when ordinary slots are full.
    if (t == &tasks[TASKS - 1] && !(t->grants & GRANT_JOBS)) {
        fs_close(&t->fs, fd);
        return H_LIMIT;
    }
    void *image = heap_alloc(info.size);
    rc = image ? fs_transfer(&t->fs, fd, image, info.size, false) : H_LIMIT;
    int closed = fs_close(&t->fs, fd);
    if (rc == (int)info.size && !closed)
        rc = load_hpx(t, image, info.size, args);
    else if (rc >= 0)
        rc = H_IOERR;
    heap_free(image);
    if (rc < 0)
        return rc;
    do {
        next_pid = next_pid == INT32_MAX ? 1 : next_pid + 1;
    } while (task_find(next_pid));
    t->pid = next_pid;
    t->parent = parent;
    append(t->name, sizeof t->name, info.name);
    t->state = READY;
    return t->pid;
}
void task_exit(Task *t, int code) {
    t->exit_code = code;
    t->state = FINISHING;
}
int task_kill(u32 pid) {
    if (pid && pid == shell_pid)
        return H_DENIED;
    Task *t = task_find(pid);
    if (!t)
        return H_NOENT;
    t->cancel = true;
    if (!t->in_service)
        task_exit(t, H_CANCELLED);
    return 0;
}
int task_wait(Task *t, u32 pid) {
    int code;
    if (!task_last(pid, &code))
        return code;
    if (!task_find(pid) || pid == t->pid)
        return H_INVALID;
    for (Task *child = task_find(pid); child && child->state == WAIT_CHILD;
         child = task_find(child->waiting))
        if (child->waiting == t->pid)
            return H_INVALID;
    t->state = WAIT_CHILD;
    t->waiting = pid;
    return 0;
}
void shell_finished(u32 pid, int code);
int task_reap(Task *t) {
    int rc = fs_release(&t->fs);
    if (rc < 0 && !t->exit_code)
        t->exit_code = rc;
    space_drop(&t->space);
    exited[exit_next].pid = t->pid;
    exited[exit_next].code = t->exit_code;
    exit_next = (exit_next + 1) % 32;
    for (unsigned i = 0; i < TASKS; i++) {
        Task *w = tasks + i;
        if (w->state == WAIT_CHILD && w->waiting == t->pid) {
            w->frame.rax = (u64)(int64_t)t->exit_code;
            w->state = READY;
        }
    }
    terminal_task_exit(t->pid);
    shell_finished(t->pid, t->exit_code);
    t->state = UNUSED;
    t->pid = 0;
    return rc;
}
bool process_poll(void) {
    // Each trip back through the host loop services keyboard and network before another time slice.
    for (unsigned i = 0; i < TASKS; i++) {
        Task *t = tasks + (turn++ % TASKS);
        if (t->state == SLEEPING && ticks >= t->wake)
            t->state = READY;
        if (t->state != READY)
            continue;
        // IRET faults on noncanonical return addresses before CPL changes.
        // Restore only the arithmetic and direction flags accepted by this ABI.
        if (t->frame.rip < HPX_BASE || t->frame.rip >= USER_END || t->frame.rsp < HPX_BASE ||
            t->frame.rsp > USER_END) {
            task_exit(t, H_FAULT);
            return true;
        }
        t->frame.flags = (t->frame.flags & 0xcd5) | 0x202;
        t->frame.cs = 0x23;
        t->frame.ss = 0x1b;
        u64 top = (u64)(t->kernel_stack + sizeof t->kernel_stack);
        memcpy(tss + 4, &top, 8);
        user_enter(&t->frame, t->fx, (u64)t->space.root);
        t->slices++;
        if (t->frame.vector == 32)
            return true;
        if (t->frame.vector != 128) {
            task_exit(t, H_FAULT);
            return true;
        }
        switch (t->frame.rcx) {
        case H_EXIT:
            task_exit(t, (int)t->frame.rdx);
            break;
        case H_PID:
            t->frame.rax = t->pid;
            break;
        case H_SLEEP:
            t->wake = ticks + ((u32)t->frame.rdx + 9ull) / 10;
            t->state = SLEEPING;
            t->frame.rax = 0;
            break;
        case H_FOREGROUND_WAIT: {
            Task *child = task_find((u32)t->frame.rdx);
            if (t->pid != shell_pid) {
                t->frame.rax = H_DENIED;
                break;
            }
            if (child && child->detached) {
                t->frame.rax = 0;
                break;
            }
            t->frame.rax = (u64)(int64_t)task_wait(t, (u32)t->frame.rdx);
            break;
        }
        case H_WAIT:
            t->frame.rax = (u64)(int64_t)task_wait(t, (u32)t->frame.rdx);
            break;
        case H_KILL:
            t->frame.rax = (u64)(int64_t)task_kill((u32)t->frame.rdx);
            break;
        default:
            t->state = WAIT_IO;
            break;
        }
        return true;
    }
    return false;
}
void process_init(void) {
    user_cpu_init();
    worker_start();
}
