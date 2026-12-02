// Usage: shell
// Help: 系统的交互式解释器，由内核在启动时自动运行。
// Help: 按 F1 进入命令行，在 Shell 中输入 help 查看命令。
#include "parse.h"
static const struct {
    const char *usage, *detail;
} builtins[] = {
#define SHELL_COMMAND(usage, detail) {usage, detail},
#include "shell_commands.inc"
#undef SHELL_COMMAND
};
static const char *dirs[] = {"/sys/bin", "/data/bin"};

static int resolve_tool(const char *name, bool explicit_path, char path[HALO_PATH]) {
    size_t len = strlen(name);
    if (!len || len >= HALO_PATH)
        return H_INVALID;
    if (explicit_path || strchr(name, '/')) {
        strcpy(path, name);
        return 0;
    }
    const char *suffix = len >= 4 && !strcmp(name + len - 4, ".hpx") ? "" : ".hpx";
    for (unsigned i = 0; i < 2; i++) {
        if (len + strlen(dirs[i]) + strlen(suffix) + 2 > HALO_PATH)
            return H_LIMIT;
        strcpy(path, dirs[i]);
        strcat(path, "/");
        strcat(path, name);
        strcat(path, suffix);
        HaloEntry e;
        int rc = (int)call2(H_STAT, path, &e);
        if (rc != H_NOENT)
            return rc;
    }
    return H_NOENT;
}

static int help_for(const char *name) {
    size_t n = strlen(name);
    for (unsigned i = 0; i < sizeof builtins / sizeof builtins[0]; i++) {
        const char *usage = builtins[i].usage;
        if (!strncmp(name, usage, n) && (!usage[n] || usage[n] == ' ')) {
            print(usage);
            print(builtins[i].detail);
            return 0;
        }
    }
    if (name[0] == '/' && name[1] && !strchr(name + 1, '/') && !strchr(name, '.')) {
        char line[HALO_ARG_BYTES] = "/help ";
        if (n + sizeof "/help " > sizeof line)
            return H_LIMIT;
        strcat(line, name);
        return (int)call2(H_SESSION, SESSION_SLASH, line);
    }
    char path[HALO_PATH];
    HaloEntry info;
    int rc = resolve_tool(name, false, path);
    if (!rc)
        rc = (int)call2(H_STAT, path, &info);
    if (rc < 0)
        return rc;
    if (info.directory)
        return H_INVALID;
    HaloHpxHelpDetail help;
    if (info.size >= sizeof help.brief) {
        bool full = info.size >= sizeof help;
        size_t bytes = full ? sizeof help : sizeof help.brief;
        void *buffer = full ? (void *)&help : (void *)&help.brief;
        int fd = (int)call2(H_OPEN, path, H_RDONLY);
        if (fd < 0)
            return fd;
        rc = (int)call2(H_SEEK, fd, info.size - bytes);
        if (!rc)
            rc = (int)call3(H_READ, fd, buffer, bytes);
        int closed = (int)call1(H_CLOSE, fd);
        if (closed < 0 || rc < 0)
            return closed < 0 ? closed : rc;
        if (rc == (int)bytes && !memcmp(help.brief.magic, "HPXHELP1", 8) &&
            memchr(help.brief.usage, 0, sizeof help.brief.usage)) {
            print(help.brief.usage);
            if (full && !memcmp(help.magic, "HPXHELP2", 8) &&
                memchr(help.detail, 0, sizeof help.detail))
                print(help.detail);
            return 0;
        }
    }
    print("This HPX has no embedded help.");
    return 0;
}

static void help(void) {
    char row[80] = "";
    for (unsigned i = 0; i < sizeof builtins / sizeof builtins[0]; i++) {
        if (i)
            strcat(row, "  ");
        append(row, sizeof row, builtins[i].usage);
    }
    print(row);
    row[0] = 0;
    for (unsigned i = 0; i < 2; i++) {
        int fd = (int)call1(H_OPENDIR, dirs[i]);
        if (fd < 0)
            continue;
        HaloEntry e;
        while (call2(H_NEXT, fd, &e) == 1) {
            size_t n = strlen(e.name);
            if (e.directory || n <= 4 || strcmp(e.name + n - 4, ".hpx"))
                continue;
            if (i) {
                char path[HALO_PATH] = "/sys/bin/";
                if (strlen(path) + n >= sizeof path)
                    continue;
                strcat(path, e.name);
                HaloEntry system;
                if (!call2(H_STAT, path, &system))
                    continue;
            }
            e.name[n - 4] = 0;
            if (strlen(row) + n >= sizeof row) {
                if (*row)
                    print(row);
                row[0] = 0;
            }
            if (n - 4 >= sizeof row)
                print(e.name);
            else {
                if (*row)
                    strcat(row, "  ");
                strcat(row, e.name);
            }
        }
        call1(H_CLOSE, fd);
    }
    if (*row)
        print(row);
    print("Use help COMMAND or COMMAND --help for detailed help.");
}
static void report_exit(unsigned pid, int code) {
    char message[100] = "PID ";
    format_uint(message, sizeof message, pid);
    append(message, sizeof message, " exit ");
    if (code < 0)
        append(message, sizeof message, os_error(code));
    else
        format_uint(message, sizeof message, code);
    print(message);
}
static int dispatch(char *line) {
    HaloArgs a;
    bool bg;
    int rc = split(line, &a, &bg);
    if (rc < 0)
        return rc;
    const char *cmd = arg(&a, 0);
    if (!bg && a.count == 2 && !strcmp(arg(&a, 1), "--help"))
        for (unsigned i = 0; i < sizeof builtins / sizeof builtins[0]; i++) {
            size_t n = strlen(cmd);
            if (!strncmp(cmd, builtins[i].usage, n) &&
                (!builtins[i].usage[n] || builtins[i].usage[n] == ' '))
                return help_for(cmd);
        }
    if (!strcmp(cmd, "cd"))
        return !bg && a.count == 2 ? (int)call1(H_CHDIR, arg(&a, 1)) : H_INVALID;
    if (!strcmp(cmd, "clear")) {
        if (bg || a.count != 1) {
            print("Usage: clear");
            return 0;
        }
        return (int)call0(H_CLEAR);
    }
    if (!strcmp(cmd, "wait")) {
        unsigned pid;
        if (bg || a.count != 2 || number(arg(&a, 1), &pid))
            return H_INVALID;
        int code = (int)call1(H_WAIT, pid);
        report_exit(pid, code);
        return 0;
    }
    if (!strcmp(cmd, "help")) {
        if (a.count == 1) {
            help();
            return 0;
        }
        if (a.count != 2 || bg)
            return H_INVALID;
        return help_for(arg(&a, 1));
    }
    bool run = !strcmp(cmd, "run");
    if (run) {
        if (--a.count == 0)
            return H_INVALID;
        for (unsigned i = 0; i < a.count; i++)
            a.offset[i] = a.offset[i + 1];
    }
    if (!run && cmd[0] == '/' && (cmd[1] == '/' || !strchr(cmd + 1, '/')))
        return (int)call2(H_SESSION, SESSION_SLASH, line);
    char path[HALO_PATH];
    int pid = resolve_tool(arg(&a, 0), run, path);
    if (!pid)
        pid = (int)call3(H_LAUNCH, path, &a, bg);
    if (pid == H_NOENT && !run) {
        print("Unknown command. Type help");
        return 0;
    }
    if (pid < 0)
        return pid;
    if (bg) {
        char msg[64] = "Started PID ";
        format_uint(msg, sizeof msg, pid);
        append(msg, sizeof msg, " (background)");
        print(msg);
    } else {
        int code = (int)call1(H_FOREGROUND_WAIT, pid);
        if (run)
            report_exit(pid, code);
        else
            return code;
    }
    return 0;
}
int program(unsigned n, const char **v) {
    (void)n;
    (void)v;
    char line[HALO_ARG_BYTES];
    for (;;) {
        int rc = (int)call2(H_SHELL_LINE, line, sizeof line);
        if (rc < 0)
            return rc;
        rc = dispatch(line);
        memset(line, 0, sizeof line);
        if (rc < 0)
            print(os_error(rc));
    }
}
