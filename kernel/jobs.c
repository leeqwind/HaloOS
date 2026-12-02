#include "process.h"
#include "agent_commands.h"
#include "extensions.h"
#include "session.h"
#include "power.h"
#include "settings.h"

static __declspec(align(16)) u8 worker_stack[256 * 1024];
static void *main_sp, *worker_sp;
static u64 slice_start;
static PowerAction requested_power;
static u64 drain_deadline;
static bool power_ready, stop_tasks;
void fiber_switch(void **save, void *next);
void worker_yield(void) {
    fiber_switch(&worker_sp, main_sp);
}
void worker_checkpoint(void) {
    if (ticks != slice_start)
        worker_yield();
}
static void system_notice(const char *message) {
    console_line(message);
    status(message);
}
bool power_pending(void) {
    return requested_power != POWER_NONE;
}
void power_request(PowerAction action) {
    if (power_pending() || (action != POWER_SHUTDOWN && action != POWER_REBOOT))
        return;
    if (!(action == POWER_SHUTDOWN ? firmware_can_shutdown() : firmware_can_reset())) {
        system_notice(bios_boot ? "ACPI S5 unavailable" : "UEFI ResetSystem unavailable");
        return;
    }
    requested_power = action;
    drain_deadline =
        ticks + 200; // Two seconds of normal scheduling before cancelling remaining tasks.
    stop_tasks = power_ready = false;
    model_backend.cancel();
    system_notice(action == POWER_SHUTDOWN ? "Preparing shutdown..." : "Preparing reboot...");
}
void power_poll_button(void) {
    if (acpi_power_button(ticks))
        power_request(POWER_SHUTDOWN);
}
static void power_abort(const char *message) {
    requested_power = POWER_NONE;
    power_ready = stop_tasks = false;
    system_notice(message);
}
void power_dispatch(void) {
    // Called on the main kernel stack after the storage worker has yielded.
    if (!power_ready)
        return;
    system_notice(requested_power == POWER_SHUTDOWN ? "Powering off..." : "Rebooting...");
    app_draw();
    firmware_reset(requested_power);
    power_abort(bios_boot ? "BIOS power action returned without completing."
                          : "Firmware returned from ResetSystem. Power action failed.");
}
static int flush_client(FsClient *c) {
    int rc = 0;
    for (unsigned j = 0; j < OPEN_FILES; j++) {
        FileHandle *h = c->handles + j;
        // FatFs also tracks changes still entirely in a file's RAM buffer.
        if (h->kind == 1 && f_sync(&h->obj.file) != FR_OK)
            rc = H_IOERR;
    }
    return rc;
}
int fs_flush_handles(void) {
    int rc = 0;
    for (unsigned i = 0; i < TASKS; i++) {
        if (tasks[i].state != UNUSED && flush_client(&tasks[i].fs) < 0)
            rc = H_IOERR;
    }
    return rc;
}
static void auto_sync(void) {
    static u64 last_check;
    static bool reported_failure;
    if (power_pending() || ticks - last_check < 100)
        return;
    int rc = fs_sync(false);
    last_check = ticks;
    bool failed = rc < 0 && rc != H_NOENT;
    if (failed && !reported_failure)
        system_notice("Automatic disk sync failed. Check the data disk.");
    reported_failure = failed;
}
static void pid_line(const char *label, u32 pid, const char *tail) {
    char b[256] = "";
    append(b, sizeof b, label);
    format_uint(b, sizeof b, pid);
    append(b, sizeof b, " ");
    append(b, sizeof b, tail);
    console_line(b);
}
void shell_finished(u32 pid, int code) {
    if (pid == shell_pid) {
        shell_pid = 0;
        return;
    }
    Task *t = task_find(pid);
    if (!t || !t->background)
        return;
    char tail[100] = "exit ";
    if (code < 0)
        append(tail, sizeof tail, os_error(code));
    else
        format_uint(tail, sizeof tail, code);
    pid_line("PID ", pid, tail);
}
bool fs_in_use(const char *p) {
    for (unsigned i = 0; i < TASKS; i++) {
        Task *t = tasks + i;
        if (t->state == UNUSED)
            continue;
        if (fs_contains(p, t->fs.cwd) || (*t->fs.stage && fs_contains(p, t->fs.stage)))
            return true;
        for (unsigned j = 0; j < OPEN_FILES; j++)
            if (t->fs.handles[j].kind && fs_contains(p, t->fs.handles[j].path))
                return true;
    }
    return false;
}
bool stage_private(FsClient *caller, const char *p) {
    for (unsigned i = 0; i < TASKS; i++) {
        FsClient *c = &tasks[i].fs;
        if (tasks[i].state == UNUSED || c == caller)
            continue;
        if (*c->stage && fs_contains(c->stage, p))
            return true;
        if (*c->moving_from && (fs_contains(c->moving_from, p) || fs_contains(p, c->moving_from) ||
                                fs_contains(c->moving_to, p) || fs_contains(p, c->moving_to)))
            return true;
    }
    return false;
}
static int service_call(Task *t) {
    UserFrame *f = &t->frame;
    AddressSpace *m = &t->space;
    u64 a = f->rdx, b = f->r8, c = f->r9;
    char p[HALO_PATH], q[HALO_PATH];
    u8 data[HALO_IO + 1];
    HaloEntry e = {0};
    int rc;
    FsClient *fs = &t->fs;
    if (f->rcx >= H_SHELL_LINE)
        return tool_service(t);
    switch (f->rcx) {
    case H_PRINT:
        if (b > HALO_IO || !space_read(m, a, data, (size_t)b))
            return H_INVALID;
        data[b] = 0;
        if (!agent_command_capture(t->pid, data, (size_t)b))
            console_line((char *)data);
        return (int)b;
    case H_READ:
    case H_WRITE: {
        bool write = f->rcx == H_WRITE;
        if (c > HALO_IO || !space_range(m, b, (size_t)c, !write))
            return H_INVALID;
        if (write)
            space_read(m, b, data, (size_t)c);
        rc = fs_transfer(fs, (int)a, data, (unsigned)c, write);
        if (!write && rc > 0)
            space_write(m, b, data, rc);
        return rc;
    }
    case H_SEEK:
        return b > UINT32_MAX ? H_INVALID : fs_seek(fs, (int)a, (u32)b);
    case H_CLOSE:
        return fs_close(fs, (int)a);
    case H_NEXT:
        if (!space_range(m, b, sizeof e, true))
            return H_INVALID;
        rc = fs_next(fs, (int)a, &e);
        if (rc > 0)
            space_write(m, b, &e, sizeof e);
        return rc;
    case H_CWD:
        if (b <= strlen(fs->cwd) || !space_write(m, a, fs->cwd, strlen(fs->cwd) + 1))
            return H_INVALID;
        return 0;
    case H_SYNC:
        return fs_sync(true);
    case H_COMMIT:
        return fs_commit(fs);
    }
    if (!space_string(m, a, p, sizeof p))
        return H_INVALID;
    switch (f->rcx) {
    case H_OPEN:
        return b > H_APPEND ? H_INVALID : fs_open(fs, p, (int)b, false);
    case H_OPENDIR:
        return fs_open(fs, p, 0, true);
    case H_STAT:
        if (!space_range(m, b, sizeof e, true))
            return H_INVALID;
        rc = fs_stat(fs, p, &e);
        if (!rc)
            space_write(m, b, &e, sizeof e);
        return rc;
    case H_MKDIR:
        return fs_mkdir(fs, p);
    case H_UNLINK:
        return fs_remove(fs, p);
    case H_CHDIR:
        return fs_cd(fs, p);
    case H_RENAME:
        if (!space_string(m, b, q, sizeof q))
            return H_INVALID;
        rc = fs_move(fs, p, q);
        if (rc == H_CROSS_DEVICE) {
            // Hold both names until the file utility finishes its copy/sync/remove sequence.
            char from[HALO_PATH], to[HALO_PATH];
            rc = fs_path(fs, p, from, false);
            if (!rc)
                rc = fs_path(fs, q, to, true);
            if (rc < 0)
                return rc;
            strcpy(fs->moving_from, from);
            strcpy(fs->moving_to, to);
            return H_CROSS_DEVICE;
        }
        return rc;
    case H_STAGE: {
        if (!space_string(m, b, q, sizeof q) || !space_range(m, c, HALO_PATH, true))
            return H_INVALID;
        char src[HALO_PATH], dst[HALO_PATH];
        rc = fs_path(fs, p, src, false);
        if (rc < 0)
            return rc;
        rc = fs_path(fs, q, dst, true);
        if (rc < 0)
            return rc;
        if (fs_contains(src, dst))
            return H_DENIED;
        rc = fs_stat(fs, src, &e);
        if (rc < 0)
            return rc;
        char temp[HALO_PATH];
        rc = fs_stage(fs, dst, e.directory, temp);
        if (!rc)
            space_write(m, c, temp, strlen(temp) + 1);
        return rc;
    }
    case H_CHECK_REMOVE: {
        char canonical[HALO_PATH];
        rc = fs_path(fs, p, canonical, false);
        if (rc < 0)
            return rc;
        return fs_root(canonical) || fs_in_use(canonical) ? H_BUSY : 0;
    }
    case H_SPAWN: {
        HaloArgs args;
        if (power_pending())
            return H_BUSY;
        if (!space_read(m, b, &args, sizeof args))
            return H_INVALID;
        return task_spawn(t->pid, fs->cwd, p, &args);
    }
    default:
        return H_INVALID;
    }
}
void task_io(Task *t) {
    t->in_service = true;
    int rc = service_call(t);
    t->in_service = false;
    if (t->cancel)
        task_exit(t, H_CANCELLED);
    else if (t->state != WAIT_INPUT) {
        t->frame.rax = (u64)(int64_t)rc;
        t->state = READY;
    }
}
static void work(void) {
    storage_probe();
    fs_probe();
    settings_load();
    for (;;) {
        if (!power_pending() && !shell_pid)
            start_shell();
        settings_writeback();
        if (!power_pending()) {
            extensions_worker();
            agent_command_worker();
        }
        auto_sync();
        if (power_pending() && !stop_tasks && ticks >= drain_deadline) {
            if (fs_flush_handles() < 0)
                power_abort("Disk sync failed. Power action cancelled.");
            else
                stop_tasks = true;
        }
        for (unsigned i = 0; i < TASKS; i++) {
            if (tasks[i].state == WAIT_IO)
                task_io(tasks + i);
            bool shell_idle =
                power_pending() && tasks[i].pid == shell_pid && tasks[i].state == WAIT_INPUT;
            if (shell_idle && fs_flush_handles() < 0) {
                power_abort("Disk sync failed. Power action cancelled.");
            } else if ((stop_tasks || shell_idle) && tasks[i].state != UNUSED &&
                       tasks[i].state != FINISHING) {
                task_exit(tasks + i, H_CANCELLED);
            }
            if (tasks[i].state == FINISHING && task_reap(tasks + i) < 0 && power_pending())
                power_abort("File cleanup failed. Power action cancelled.");
        }
        if (power_pending() && !power_ready) {
            unsigned i = 0;
            while (i < TASKS && tasks[i].state == UNUSED)
                i++;
            if (i == TASKS) {
                if (!settings_writeback() || fs_power_sync() < 0)
                    power_abort("Disk sync failed. Power action cancelled.");
                else
                    power_ready = true;
            }
        }
        worker_yield();
    }
}
void worker_start(void) {
    uintptr_t top = (uintptr_t)(worker_stack + sizeof worker_stack) - 40;
    u64 *ret = (u64 *)(top - 8);
    *ret = (u64)work;
    worker_sp = (u8 *)ret - 224;
}
void storage_poll(void) {
    slice_start = ticks;
    fiber_switch(&main_sp, worker_sp);
}
