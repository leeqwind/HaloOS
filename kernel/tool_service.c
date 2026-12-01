#include "process.h"
#include "power.h"
#include "session.h"
#include "settings.h"
#include "netdiag.h"
#include "halo_version.h"

u32 shell_pid, tty_foreground;
unsigned tty_owner;
HaloFrame tty_frame;
static int armed = -1;
static unsigned line_head, line_count, key_head, key_count;
static char lines[8][HALO_ARG_BYTES];
static unsigned keys[128];

void wake_input(u32 pid) {
    Task *t = task_find(pid);
    if (t && t->state == WAIT_INPUT)
        t->state = WAIT_IO;
}
bool os_command(const char *line) {
    if (power_pending() || line_count == 8 || strlen(line) >= HALO_ARG_BYTES) {
        status("Shell input queue busy");
        return false;
    }
    strcpy(lines[(line_head + line_count++) % 8], line);
    wake_input(shell_pid);
    return true;
}
void start_shell(void) {
    static const HaloArgs args = {1, {0}, "shell"};
    int pid = task_spawn(0, "/data", "/sys/bin/shell.hpx", &args);
    if (pid > 0)
        shell_pid = pid;
}
bool cancel_foreground(void) {
    Task *shell = task_find(shell_pid);
    u32 pid = tty_foreground;
    if (!pid && shell && shell->state == WAIT_CHILD)
        pid = shell->waiting;
    return pid && !tty_owner && task_kill(pid) == 0;
}
void tty_input(unsigned key) {
    if (key_count == 128)
        return;
    keys[(key_head + key_count++) % 128] = key;
    wake_input(tty_owner);
}
void terminal_task_exit(u32 pid) {
    echo_release(pid);
    if (tty_owner == pid) {
        tty_owner = key_count = key_head = 0;
        memset(&tty_frame, 0, sizeof tty_frame);
        composition[0] = 0;
        revision++;
    }
    if (tty_foreground == pid)
        tty_foreground = 0;
}
static void system_snapshot(HaloSystem *s) {
    s->heap = heap_available();
    s->memory = conventional_bytes;
    s->boot_ms = first_frame_ms;
    strcpy(s->version, bios_boot ? HALO_RELEASE " (x86_64, BIOS)" : HALO_RELEASE " (x86_64, UEFI)");
    append(s->network, sizeof s->network, network_info());
    strcpy(s->power, bios_boot
                         ? (firmware_can_shutdown() ? "BIOS reboot and ACPI S5: ready"
                                                    : "BIOS reboot ready; ACPI S5 unavailable")
                     : firmware_can_reset() ? "UEFI ResetSystem: ready"
                                            : "UEFI ResetSystem: unavailable");
    append(s->button, sizeof s->button, acpi_button_status());
}
static int write_result(Task *t, u64 dst, const void *buf, size_t n, int ok) {
    return space_write(&t->space, dst, buf, n) ? ok : H_INVALID;
}
int tool_service(Task *t) {
    u64 op = t->frame.rcx, a = t->frame.rdx, b = t->frame.r8, c = t->frame.r9;
    AddressSpace *m = &t->space;
    unsigned grant = 0;
    if (op == H_POWER)
        grant = GRANT_POWER;
    if (op == H_DISK_ARM || op == H_DISK_INIT || op == H_DISK_SEED)
        grant = GRANT_DISK;
    if (op == H_NET_CONFIG && a != NET_SHOW)
        grant = GRANT_NETWORK;
    if (op == H_SESSION && (a != SESSION_CHAT && a != SESSION_SLASH))
        grant = GRANT_MODEL;
    if ((t->grants & grant) != grant)
        return H_DENIED;
    switch (op) {
    case H_SHELL_LINE:
        if (t->pid != shell_pid)
            return H_DENIED;
        if (!line_count) {
            t->state = WAIT_INPUT;
            return 0;
        }
        if (b <= strlen(lines[line_head]) ||
            !space_write(m, a, lines[line_head], strlen(lines[line_head]) + 1))
            return H_INVALID;
        memset(lines[line_head], 0, sizeof lines[line_head]);
        line_head = (line_head + 1) % 8;
        line_count--;
        return 0;
    case H_LAUNCH: {
        if (t->pid != shell_pid)
            return H_DENIED;
        char path[HALO_PATH];
        HaloArgs args;
        if (!space_string(m, a, path, sizeof path) || !space_read(m, b, &args, sizeof args))
            return H_INVALID;
        int pid = task_spawn(t->pid, t->fs.cwd, path, &args);
        if (pid > 0) {
            task_find(pid)->background = c != 0;
            if (!c)
                tty_foreground = pid;
        }
        return pid;
    }
    case H_DETACH: {
        t->detached = true;
        Task *p = task_find(shell_pid);
        if (p && p->state == WAIT_CHILD && p->waiting == t->pid &&
            p->frame.rcx == H_FOREGROUND_WAIT) {
            p->frame.rax = 0;
            p->state = READY;
        }
        if (tty_foreground == t->pid)
            tty_foreground = 0;
        return 0;
    }
    case H_CLEAR:
        if (t->pid != shell_pid)
            return H_DENIED;
        console_clear();
        scroll_rows = 0;
        status(busy ? "生成中…" : "Ready");
        return 0;
    case H_TASK_INFO: {
        if (a >= TASKS)
            return 0;
        Task *p = tasks + a;
        HaloTask e = {0};
        if (p->state != UNUSED) {
            e.pid = p->pid;
            e.state = p->state;
            e.slices = p->slices;
            strcpy(e.name, p->name);
        }
        return write_result(t, b, &e, sizeof e, 1);
    }
    case H_DISK_INFO: {
        if (a >= disk_count)
            return 0;
        HaloDisk d = {disks[a].sectors, disks[a].ide, disks[a].port};
        strcpy(d.state, fs_disk_state((unsigned)a));
        return write_result(t, b, &d, sizeof d, 1);
    }
    case H_DISK_ARM:
        if (a >= disk_count)
            return H_INVALID;
        armed = (int)a;
        return 0;
    case H_DISK_INIT: {
        if (a >= disk_count || armed != (int)a)
            return H_DENIED;
        armed = -1;
        int rc = fs_format((unsigned)a);
        if (!rc) {
            if (fs_mounted() == (int)a)
                settings_load();
            console_line(fs_disk_state((unsigned)a));
        }
        return rc;
    }
    case H_DISK_SEED:
        return fs_seed();
    case H_POWER:
        if (t->pid != tty_foreground)
            return H_DENIED;
        if (a != POWER_SHUTDOWN && a != POWER_REBOOT)
            return H_INVALID;
        power_request((PowerAction)a);
        return 0;
    case H_SYSTEM_INFO: {
        HaloSystem s = {0};
        system_snapshot(&s);
        return write_result(t, a, &s, sizeof s, 0);
    }
    case H_SESSION: {
        char text[HALO_ARG_BYTES];
        if (!space_string(m, b, text, sizeof text) || a > SESSION_PROTOCOL)
            return H_INVALID;
        return session_request((unsigned)a, text);
    }
    case H_TTY_OPEN: {
        if (tty_foreground != t->pid || tty_owner)
            return H_BUSY;
        unsigned rows = screen.height > 155 ? (screen.height - 155) / 20 + 1 : 1;
        unsigned cols = screen.width > 72 ? (screen.width - 64) / 8 : 2;
        HaloTermSize size = {rows > HALO_ROWS ? HALO_ROWS : rows,
                             cols > HALO_COLS ? HALO_COLS : cols};
        if (!space_write(m, a, &size, sizeof size))
            return H_INVALID;
        tty_owner = t->pid;
        composition[0] = 0;
        candidate_page = 0;
        revision++;
        return 0;
    }
    case H_TTY_FRAME:
        if (t->pid != tty_owner)
            return H_DENIED;
        if (!space_read(m, a, &tty_frame, sizeof tty_frame))
            return H_INVALID;
        tty_frame.title[sizeof tty_frame.title - 1] = 0;
        tty_frame.status[sizeof tty_frame.status - 1] = 0;
        tty_frame.hint[sizeof tty_frame.hint - 1] = 0;
        if (tty_frame.rows > HALO_ROWS)
            tty_frame.rows = HALO_ROWS;
        for (unsigned i = 0; i < tty_frame.rows; i++)
            tty_frame.lines[i][HALO_LINE_BYTES - 1] = 0;
        revision++;
        return 0;
    case H_TTY_KEY:
        if (t->pid != tty_owner)
            return H_DENIED;
        if (!key_count) {
            t->state = WAIT_INPUT;
            return 0;
        }
        {
            unsigned key = keys[key_head];
            key_head = (key_head + 1) % 128;
            key_count--;
            return key;
        }
    case H_REALPATH: {
        char path[HALO_PATH], resolved[HALO_PATH];
        if (!space_string(m, a, path, sizeof path))
            return H_INVALID;
        int rc = fs_path(&t->fs, path, resolved, c != 0);
        return rc < 0 ? rc : write_result(t, b, resolved, strlen(resolved) + 1, 0);
    }
    case H_REPLACE:
        return replace_from_user(t, a, b);
    case H_NET_CONFIG: {
        HaloNetConfig cfg;
        if (a > NET_V6_DEL || !space_read(m, b, &cfg, sizeof cfg) ||
            !memchr(cfg.address, 0, sizeof cfg.address) || !memchr(cfg.mask, 0, sizeof cfg.mask) ||
            !memchr(cfg.gateway, 0, sizeof cfg.gateway) || !memchr(cfg.dns, 0, sizeof cfg.dns))
            return H_INVALID;
        HaloInterface state = {0};
        if (!space_range(m, c, sizeof state, true))
            return H_INVALID;
        int rc = network_configure((unsigned)a, &cfg, &state);
        return rc < 0 ? rc : write_result(t, c, &state, sizeof state, 0);
    }
    case H_ECHO_START: {
        char host[256];
        if (!space_string(m, a, host, sizeof host) || b < 1 || b > 16)
            return H_INVALID;
        return echo_start(t->pid, host, (unsigned)b, c != 0);
    }
    case H_ECHO_NEXT: {
        HaloEcho e;
        if (!space_range(m, a, sizeof e, true))
            return H_INVALID;
        int rc = echo_next(t->pid, &e);
        if (!rc)
            t->state = WAIT_INPUT;
        return rc == 1 ? write_result(t, a, &e, sizeof e, 1) : rc;
    }
    case H_ECHO_STOP:
        return echo_stop();
    default:
        return H_INVALID;
    }
}
