#include "process.h"
#include "session.h"
#include "power.h"
#include "settings.h"
FsClient shell_fs = {"/data"};
static unsigned foreground;
static HaloArgs jobs[8];
static unsigned job_head, job_count;
static int armed = -1;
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
static void report(int rc) {
    if (rc < 0)
        console_line(os_error(rc));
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
    int rc = flush_client(&shell_fs);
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
static const char *arg(const HaloArgs *a, unsigned i) {
    return i < a->count ? a->bytes + a->offset[i] : "";
}
static int split(const char *s, HaloArgs *a, bool *background) {
    memset(a, 0, sizeof *a);
    size_t out = 0;
    *background = false;
    while (*s) {
        while (*s == ' ')
            s++;
        if (!*s)
            break;
        if (a->count == HALO_ARGS)
            return H_LIMIT;
        a->offset[a->count++] = (unsigned)out;
        bool quoted = false, used_quotes = false;
        while (*s && (*s != ' ' || quoted)) {
            if (*s == '"') {
                quoted = !quoted;
                used_quotes = true;
                s++;
                continue;
            }
            if (out + 1 >= sizeof a->bytes)
                return H_LIMIT;
            a->bytes[out++] = *s++;
        }
        if (quoted || out >= sizeof a->bytes)
            return H_INVALID;
        a->bytes[out++] = 0;
        if (!used_quotes && !strcmp(arg(a, a->count - 1), "&")) {
            while (*s == ' ')
                s++;
            if (*s)
                return H_INVALID;
            a->count--;
            *background = true;
            break;
        }
    }
    return a->count ? 0 : H_INVALID;
}
static int number(const char *s, u32 *out) {
    if (!*s)
        return H_INVALID;
    u64 n = 0;
    while (*s) {
        if (*s < '0' || *s > '9')
            return H_INVALID;
        n = n * 10 + *s++ - '0';
        if (n > INT32_MAX)
            return H_LIMIT;
    }
    *out = (u32)n;
    return 0;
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
    if (foreground == pid)
        foreground = 0;
    char tail[100] = "exit ";
    if (code < 0)
        append(tail, sizeof tail, os_error(code));
    else
        format_uint(tail, sizeof tail, code);
    pid_line("PID ", pid, tail);
}
bool fs_in_use(const char *p) {
    if (fs_contains(p, shell_fs.cwd))
        return true;
    for (unsigned j = 0; j < OPEN_FILES; j++)
        if (shell_fs.handles[j].kind && fs_contains(p, shell_fs.handles[j].path))
            return true;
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
static void list_disks(void) {
    if (!disk_count)
        console_line("No data disk. Add a VMware SATA or IDE hard disk.");
    for (unsigned i = 0; i < disk_count; i++) {
        char b[128] = "disk ";
        format_uint(b, sizeof b, i);
        append(b, sizeof b, disks[i].ide ? "  IDE unit " : "  SATA port ");
        format_uint(b, sizeof b, disks[i].port);
        append(b, sizeof b, "  ");
        format_uint(b, sizeof b, disks[i].sectors / 2048);
        append(b, sizeof b, " MiB  ");
        append(b, sizeof b, fs_disk_state(i));
        console_line(b);
    }
}
static void shell_job(HaloArgs *a) {
    const char *cmd = arg(a, 0);
    if (!strcmp(cmd, "disk")) {
        if (a->count == 2 && !strcmp(arg(a, 1), "list")) {
            list_disks();
            return;
        }
        if (a->count == 2 && !strcmp(arg(a, 1), "seed")) {
            int rc = fs_seed();
            if (rc < 0)
                report(rc);
            else
                console_line("Tools ready in /data/bin.");
            return;
        }
        u32 d;
        if (a->count < 3 || strcmp(arg(a, 1), "init") || number(arg(a, 2), &d) < 0 ||
            d >= disk_count) {
            console_line("disk list | disk init <id> | disk seed");
            return;
        }
        if (a->count == 3) {
            armed = d;
            list_disks();
            char b[96] = "To initialize this blank disk type: disk init ";
            format_uint(b, sizeof b, d);
            append(b, sizeof b, " CONFIRM");
            console_line(b);
            return;
        }
        if (a->count != 4 || strcmp(arg(a, 3), "CONFIRM") || armed != (int)d) {
            armed = -1;
            report(H_DENIED);
            return;
        }
        armed = -1;
        console_line("Checking disk and initializing FAT32...");
        int rc = fs_format(d);
        if (rc < 0)
            report(rc);
        else {
            if ((int)d == fs_mounted())
                settings_load();
            console_line(fs_disk_state(d));
        }
        return;
    }
    if (!strcmp(cmd, "edit")) {
        editor_open(&shell_fs, arg(a, 1));
        return;
    }
    if (!strcmp(cmd, "pwd")) {
        console_line(shell_fs.cwd);
        return;
    }
    if (!strcmp(cmd, "cd")) {
        report(a->count == 2 ? fs_cd(&shell_fs, arg(a, 1)) : H_INVALID);
        return;
    }
}
static bool background_jobs[8];
static void launch(HaloArgs *a, bool bg) {
    const char *path = "/data/bin/files.hpx";
    HaloArgs args = *a;
    if (!strcmp(arg(a, 0), "run")) {
        if (a->count < 2) {
            report(H_INVALID);
            return;
        }
        path = arg(a, 1);
        args.count--;
        for (unsigned i = 0; i < args.count; i++)
            args.offset[i] = a->offset[i + 1];
    }
    int pid = task_spawn(0, shell_fs.cwd, path, &args);
    if (pid < 0) {
        report(pid);
        return;
    }
    if (!bg)
        foreground = pid;
    pid_line("Started PID ", pid, bg ? "(background)" : "(foreground)");
}
static bool shell_builtin(const char *cmd) {
    return !strcmp(cmd, "disk") || !strcmp(cmd, "cd") || !strcmp(cmd, "pwd") ||
           !strcmp(cmd, "edit");
}
bool os_command(const char *s) {
    static const char *names[] = {"shutdown", "reboot", "power",  "disk", "pwd", "cd",
                                  "run",      "ps",     "kill",   "wait", "ls",  "mkdir", "touch",
                                  "cat",      "write",  "append", "cp",   "mv",  "rm",    "rmdir", "edit"};
    bool found = false;
    for (unsigned i = 0; i < sizeof names / sizeof *names; i++) {
        size_t n = strlen(names[i]);
        if (!strncmp(s, names[i], n) && (!s[n] || s[n] == ' ')) {
            found = true;
            break;
        }
    }
    if (!found)
        return false;
    HaloArgs a;
    bool bg;
    int rc = split(s, &a, &bg);
    if (rc < 0) {
        report(rc);
        return true;
    }
    const char *cmd = arg(&a, 0);
    if (!strcmp(cmd, "shutdown") || !strcmp(cmd, "reboot") || !strcmp(cmd, "power")) {
        if (a.count != 1 || bg)
            report(H_INVALID);
        else if (!strcmp(cmd, "power")) {
            console_line(bios_boot ? (firmware_can_shutdown() ? "BIOS reboot and ACPI S5: ready"
                                                              : "BIOS reboot ready; ACPI S5 unavailable")
                          : firmware_can_reset() ? "UEFI ResetSystem: ready"
                                              : "UEFI ResetSystem: unavailable");
            console_line(acpi_button_status());
        } else
            power_request(!strcmp(cmd, "shutdown") ? POWER_SHUTDOWN : POWER_REBOOT);
        return true;
    }
    if (power_pending()) {
        report(H_BUSY);
        return true;
    }
    if (!strcmp(cmd, "ps")) {
        console_line("PID  STATE  SLICES  PROGRAM");
        const char *states[] = {"unused", "ready", "sleep", "I/O", "wait", "exiting"};
        for (unsigned i = 0; i < TASKS; i++)
            if (tasks[i].state != UNUSED) {
                Task *t = tasks + i;
                char b[128] = "";
                format_uint(b, sizeof b, t->pid);
                append(b, sizeof b, "  ");
                append(b, sizeof b, states[t->state]);
                append(b, sizeof b, "  ");
                format_uint(b, sizeof b, t->slices);
                append(b, sizeof b, "  ");
                append(b, sizeof b, t->name);
                console_line(b);
            }
        char b[80] = "Free user pages: ";
        format_uint(b, sizeof b, page_available());
        console_line(b);
        return true;
    }
    if (!strcmp(cmd, "kill") || !strcmp(cmd, "wait")) {
        u32 pid;
        if (a.count != 2 || number(arg(&a, 1), &pid) < 0) {
            report(H_INVALID);
            return true;
        }
        if (!strcmp(cmd, "kill"))
            report(task_kill(pid));
        else if (task_find(pid)) {
            foreground = pid;
            pid_line("Waiting for ", pid, "");
        } else {
            int code;
            if (!task_last(pid, &code))
                shell_finished(pid, code);
            else
                report(H_NOENT);
        }
        return true;
    }
    if (!strcmp(cmd, "edit") && (a.count != 2 || bg)) {
        console_line("Usage: edit PATH");
        return true;
    }
    if (foreground || job_count == 8) {
        report(H_BUSY);
        return true;
    }
    unsigned at = (job_head + job_count) % 8;
    jobs[at] = a;
    background_jobs[at] = bg;
    job_count++;
    return true;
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
    switch (f->rcx) {
    case H_PRINT:
        if (b > HALO_IO || !space_read(m, a, data, (size_t)b))
            return H_INVALID;
        data[b] = 0;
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
    else {
        t->frame.rax = (u64)(int64_t)rc;
        t->state = READY;
    }
}
static void work(void) {
    storage_probe();
    fs_probe();
    settings_load();
    for (;;) {
        if (job_count) {
            unsigned i = job_head;
            HaloArgs args = jobs[i];
            bool bg = background_jobs[i];
            job_head = (i + 1) % 8;
            job_count--;
            if (shell_builtin(arg(&args, 0)))
                shell_job(&args);
            else if (foreground)
                report(H_BUSY);
            else
                launch(&args, bg);
        }
        editor_writeback(&shell_fs);
        settings_writeback();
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
            if (stop_tasks && tasks[i].state != UNUSED && tasks[i].state != FINISHING)
                task_exit(tasks + i, H_CANCELLED);
            if (tasks[i].state == FINISHING && task_reap(tasks + i) < 0 && power_pending())
                power_abort("File cleanup failed. Power action cancelled.");
        }
        if (power_pending() && !power_ready && !job_count) {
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
