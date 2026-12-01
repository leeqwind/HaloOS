#include "session.h"
#include "editor.h"
#include "netdiag.h"
#include "context.h"
#include "console.h"
#include "halo_version.h"
#include "settings.h"
#include "wire.h"
bool os_command(const char *);
// An extra pair lets a rejected submission leave a full history intact.
Message history[MAX_MESSAGES + 2];
unsigned message_count, revision, candidate_page, scroll_rows;
bool busy, terminal, pinyin_on, responses = true;
char input[INPUT_SIZE], composition[16], info[320];
char endpoint[320], model_name[120], api_key[260];
static char saved_chat[INPUT_SIZE], saved_cli[INPUT_SIZE];
static bool oversized, has_prompt, console_reply;
// A command can update the status several times. Record its final feedback once.
static enum { CLI_IDLE, CLI_RUNNING, CLI_HAS_STATUS } cli_command;
typedef struct {
    const char *syllable, *chars;
} Reading;
static const Reading readings[] = {
#include "pinyin.inc"
};
const char *candidate_list(void) {
    if (!*composition)
        return "";
    int lo = 0, hi = (int)(sizeof readings / sizeof readings[0]);
    while (lo < hi) {
        int mid = (lo + hi) / 2;
        int cmp = strcmp(composition, readings[mid].syllable);
        if (!cmp)
            return readings[mid].chars;
        if (cmp < 0)
            hi = mid;
        else
            lo = mid + 1;
    }
    return "";
}
void status(const char *s) {
    info[0] = 0;
    append(info, sizeof info, s);
    if (cli_command == CLI_RUNNING)
        cli_command = CLI_HAS_STATUS;
    revision++;
}
void app_start(void) {
    status("F1 配置模型服务    / 查看对话指令");
}
void reply_delta(const char *s) {
    if (!busy)
        return;
    if (context_is_compacting()) {
        context_delta(s);
        return;
    }
    Message *m = &history[message_count - 1];
    if (strlen(m->text) + strlen(s) >= sizeof m->text) {
        oversized = true;
        return;
    }
    if (!oversized) {
        append(m->text, sizeof m->text, s);
        if (console_reply)
            console_delta(s);
        revision++;
    }
}
void reply_end(bool ok, const char *detail) {
    if (!busy)
        return;
    if (context_is_compacting()) {
        const char *error = context_finish(ok);
        if (ok && !error && has_prompt) {
            context_plan(history[message_count - 2].text, false);
            if (model_backend.begin())
                return;
            // The backend already supplied a reason when synchronous startup failed.
            context_finish(false);
            detail = info;
        } else if (ok && !error) {
            busy = false;
            status("摘要已更新，/context 可查看");
            return;
        } else {
            char message[320] = "";
            append(message, sizeof message, error ? error : "摘要未更新，已保留原文");
            append(message, sizeof message, has_prompt ? "。用 /retry 重试" : "。用 /compact 重试");
            if (!error) {
                append(message, sizeof message, " · ");
                append(message, sizeof message, detail);
            }
            status(message);
            detail = info;
        }
        ok = false;
    }
    busy = false;
    if (has_prompt) {
        Message *u = history + message_count - 2;
        const char *answer = u[1].text;
        while (*answer && (u8)*answer <= 32)
            answer++;
        if (ok && !*answer) {
            ok = false;
            detail = "模型未返回文本，可用 /retry 重试";
        }
        u[0].complete = u[1].complete = ok && !oversized;
        if (u->complete)
            context_record(u[0].text, u[1].text);
    }
    has_prompt = false;
    if (oversized)
        status("Reply exceeded 16 KiB; omitted from future context");
    else if (detail != info)
        status(detail);
    if (console_reply && (!ok || oversized) && cli_command == CLI_IDLE)
        console_line(info);
    console_reply = false;
}
static bool submit(const char *s) {
    if (!*s || busy)
        return false;
    if (!settings_ready()) {
        status("Loading model settings; try again shortly");
        return false;
    }
    if (strlen(s) >= INPUT_SIZE) {
        status("Prompt exceeds input limit");
        return false;
    }
    Message *u = &history[message_count++];
    u->assistant = false;
    u->complete = true;
    strcpy(u->text, s);
    Message *a = &history[message_count++];
    a->assistant = true;
    a->complete = false;
    a->text[0] = 0;
    busy = true;
    has_prompt = true;
    oversized = false;
    context_plan(u->text, false);
    scroll_rows = 0;
    if (!model_backend.begin()) {
        context_finish(false);
        busy = has_prompt = false;
        message_count -= 2;
        return false;
    }
    console_reply = terminal;
    if (message_count > MAX_MESSAGES) {
        memmove(history, history + 2, MAX_MESSAGES * sizeof(Message));
        message_count -= 2;
    }
    if (context_is_compacting())
        status("正在整理历史摘要，完成后将发送问题");
    return true;
}
enum { VIEW_CHAT, VIEW_HELP, VIEW_CONTEXT };
static int view;
unsigned shortcut_index, panel_scroll;
static bool selected_by_arrow;
static const Shortcut shortcuts[] = {
    {"help", "", "查看对话指令"},
    {"context", "", "查看固定信息、历史摘要和上下文用量"},
    {"remember", "内容", "将信息原样保留在本次对话"},
    {"forget", "", "清除固定信息"},
    {"compact", "", "请当前模型压缩较早的对话"},
    {"new", "", "开始新对话，清空记录、固定信息和摘要"},
    {"stop", "", "停止正在生成的回答或摘要"},
    {"retry", "", "重新发送最近一次失败或取消的问题"},
};
#define SHORTCUT_COUNT (sizeof shortcuts / sizeof shortcuts[0])
bool shortcut_typing(void) {
    return input[0] == '/' && input[1] != '/' && !strchr(input, ' ');
}
const Shortcut *shortcut_option(unsigned index) {
    if (!shortcut_typing())
        return NULL;
    size_t n = strlen(input + 1);
    for (unsigned i = 0; i < SHORTCUT_COUNT; i++) {
        if (!strncmp(shortcuts[i].name, input + 1, n) && index-- == 0)
            return &shortcuts[i];
    }
    return NULL;
}
const char *session_panel(void) {
    static char text[CONTEXT_NOTE_SIZE + SUMMARY_SIZE + 1024];
    if (view == VIEW_CHAT)
        return NULL;
    if (view == VIEW_CONTEXT) {
        context_describe(text, sizeof text);
        return text;
    }
    strcpy(text, "对话指令\n\n");
    for (unsigned i = 0; i < SHORTCUT_COUNT; i++) {
        append(text, sizeof text, "/");
        append(text, sizeof text, shortcuts[i].name);
        append(text, sizeof text, " ");
        append(text, sizeof text, shortcuts[i].argument);
        append(text, sizeof text, "    ");
        append(text, sizeof text, shortcuts[i].description);
        append(text, sizeof text, "\n");
    }
    append(text, sizeof text, "\n发送以 / 开头的原文时，请输入 //。");
    return text;
}
static void complete_shortcut(const Shortcut *item) {
    strcpy(input, "/");
    strcat(input, item->name);
    if (*item->argument)
        strcat(input, " ");
    shortcut_index = 0;
    selected_by_arrow = false;
}
static bool slash(const char *s) {
    if (s[1] == '/') {
        if (!submit(s + 1))
            return false;
        view = VIEW_CHAT;
        return true;
    }
    const char *args = s + 1;
    while (*args && *args != ' ')
        args++;
    size_t n = args - (s + 1);
    while (*args == ' ')
        args++;
    const Shortcut *item = NULL;
    if (!n && !*args)
        item = shortcuts;
    for (unsigned i = 0; i < SHORTCUT_COUNT && !item; i++)
        if (strlen(shortcuts[i].name) == n && !strncmp(shortcuts[i].name, s + 1, n))
            item = shortcuts + i;
    if (!item) {
        status("未知指令。输入 /help 查看，用 // 发送以 / 开头的原文");
        return false;
    }
    if (!!*args != !!*item->argument) {
        status(*item->argument ? "请输入 /remember 内容" : "这条指令没有参数");
        return false;
    }
    const char *name = item->name;
    panel_scroll = 0;
    if (!strcmp(name, "help") || !strcmp(name, "context")) {
        view = !strcmp(name, "help") ? VIEW_HELP : VIEW_CONTEXT;
        status("PgUp/PgDn 滚动    Esc 返回对话");
        return true;
    }
    view = VIEW_CHAT;
    if (!strcmp(name, "stop")) {
        if (busy)
            model_backend.cancel();
        else
            status("当前没有生成任务");
        return true;
    }
    if (busy) {
        status("生成中，可用 /stop 停止后再操作");
        return false;
    }
    if (!strcmp(name, "remember")) {
        if (!context_remember(args)) {
            status("固定信息最多 2047 个 UTF-8 字节");
            return false;
        }
        status("已记住，/context 可查看");
        return true;
    }
    if (!strcmp(name, "forget")) {
        context_forget();
        status("固定信息已清除");
        return true;
    }
    if (!strcmp(name, "new")) {
        context_clear();
        memset(history, 0, sizeof history);
        message_count = scroll_rows = 0;
        memset(saved_chat, 0, sizeof saved_chat);
        memset(saved_cli, 0, sizeof saved_cli);
        status("新对话已就绪");
        return true;
    }
    if (!strcmp(name, "retry")) {
        if (message_count < 2 || history[message_count - 1].complete) {
            status("没有需要重试的问题");
            return true;
        }
        return submit(history[message_count - 2].text);
    }
    if (!context_plan("", true)) {
        status("尚无可压缩的完整对话");
        return true;
    }
    has_prompt = false;
    oversized = false;
    busy = true;
    if (!model_backend.begin()) {
        context_finish(false);
        busy = false;
        return false;
    }
    status("正在整理历史摘要…");
    return true;
}
static bool setting(char *target, size_t cap, const char *value) {
    if (strlen(value) >= cap) {
        status("Value too long");
        return false;
    }
    for (const char *p = value; *p; p++)
        if ((u8)*p < 32 || (u8)*p == 127) {
            status("Invalid control character");
            return false;
        }
    strcpy(target, value);
    return true;
}
typedef void (*CommandFn)(const char *);
static void cmd_chat(const char *s) {
    if (!*s) {
        terminal = false;
        revision++;
    } else if (busy)
        status("Generation in progress");
    else
        submit(s);
}
static void cmd_model(const char *s) {
    if (*s) {
        if (setting(model_name, sizeof model_name, s)) {
            settings_changed();
            status(settings_status());
        }
    } else
        status(*model_name ? model_name : "model <name>");
}
static void cmd_config(const char *s) {
    if (!strncmp(s, "endpoint ", 9)) {
        Url previous, parsed;
        if (!parse_endpoint(s + 9, responses, &parsed)) {
            status("Invalid HTTP(S) base URL");
            return;
        }
        bool changed = *endpoint && parse_endpoint(endpoint, responses, &previous) &&
                       (previous.tls != parsed.tls || strcmp(previous.authority, parsed.authority));
        if (!setting(endpoint, sizeof endpoint, s + 9))
            return;
        settings_changed();
        if (changed && *api_key) {
            memset(api_key, 0, sizeof api_key);
            remember_model_key = false;
            status("Endpoint changed; set its API key");
        } else
            status(settings_status());
    } else if (!strncmp(s, "key ", 4)) {
        if (setting(api_key, sizeof api_key, s + 4)) {
            if (remember_model_key)
                settings_changed();
            remember_model_key = false;
            status("API key set in memory");
        }
    } else if (!strcmp(s, "key-save")) {
        if (!settings_has_disk()) {
            status("Saving a key requires a mounted /data disk");
            return;
        }
        if (!*endpoint || !*api_key) {
            status("Set an endpoint and its API key first");
            return;
        }
        remember_model_key = true;
        settings_changed();
        status("API key queued for plaintext storage on /data");
    } else if (!strncmp(s, "key-save ", 9)) {
        status("Use config key <key> first, then config key-save without arguments");
    } else if (!strcmp(s, "key-clear")) {
        memset(api_key, 0, sizeof api_key);
        remember_model_key = false;
        settings_changed();
        status("API key cleared");
    } else if (!strcmp(s, "save")) {
        settings_changed();
        status(settings_status());
    } else if (!strcmp(s, "protocol responses") || !strcmp(s, "protocol chat")) {
        responses = !strcmp(s + 9, "responses");
        settings_changed();
        status(settings_status());
    } else {
        char b[320] = "";
        console_line(settings_status());
        append(b, sizeof b, responses ? "Responses  " : "Chat Completions  ");
        append(b, sizeof b, *endpoint ? endpoint : "endpoint unset");
        append(b, sizeof b,
               remember_model_key ? "  [key persistence on]"
               : *api_key         ? "  [key in memory]"
                                  : "  [no key]");
        status(b);
    }
}
static void cmd_mem(const char *s) {
    (void)s;
    char b[128] = "Heap free ";
    format_uint(b, sizeof b, heap_available() / 1024);
    append(b, sizeof b, " KiB | EFI free at handoff ");
    format_uint(b, sizeof b, conventional_bytes / 1024);
    append(b, sizeof b, " KiB");
    if (first_frame_ms) {
        append(b, sizeof b, " | EFI to UI ");
        format_uint(b, sizeof b, first_frame_ms);
        append(b, sizeof b, " ms");
    }
    status(b);
}
static void cmd_net(const char *s) {
    (void)s;
    status(network_info());
}
static void cmd_version(const char *args) {
    status(*args ? "Usage: version" : bios_boot ? HALO_RELEASE " (x86_64, BIOS)"
                                                : HALO_RELEASE " (x86_64, UEFI)");
}
static void cmd_help(const char *s) {
    (void)s;
    console_line("edit PATH | ping [-6] [-c COUNT] HOST | ping stop");
    console_line("ifconfig eth0 inet6 add|del ADDRESS/64");
    console_line("ifconfig [eth0] | ifconfig eth0 static IP MASK [GW [DNS]] | ifconfig eth0 dhcp");
    console_line("clear (clear console) | shutdown | reboot | power (firmware and button status)");
    console_line("Model settings autosave to /data. config save | config key-save (plaintext) | "
                 "config key-clear");
    console_line("disk list | disk init ID | pwd | cd | ls | mkdir | touch | write | append | cat");
    console_line("cp [-r] SRC DST | mv SRC DST | rm [-r] PATH | rmdir | run PATH [args] [&] "
                 "| ps | kill/wait PID");
    status("chat <text> | model <name> | config endpoint <url> | config protocol responses/chat | "
           "config key <key> | net | mem | version");
}
static void cmd_clear(const char *args) {
    if (*args) {
        status("Usage: clear");
        return;
    }
    console_clear();
    scroll_rows = 0;
    status(busy ? "生成中…" : "Ready");
}
static const struct {
    const char *name;
    CommandFn run;
} commands[] = {{"chat", cmd_chat},
                {"config", cmd_config},
                {"model", cmd_model},
                {"net", cmd_net},
                {"mem", cmd_mem},
                {"help", cmd_help},
                {"ifconfig", ifconfig_command},
                {"ping", ping_command},
                {"clear", cmd_clear},
                {"version", cmd_version}};
static const char *skip_spaces(const char *s) {
    while (*s == ' ')
        s++;
    return s;
}
const char *command_display(const char *s) {
    const char *cmd = skip_spaces(s);
    if (!strncmp(cmd, "config ", 7)) {
        const char *args = skip_spaces(cmd + 7);
        if (!strncmp(args, "key ", 4))
            return "config key ********";
        if (!strncmp(args, "key-save ", 9))
            return "config key-save ********";
    }
    return s;
}
static bool session_command(const char *s) {
    if (*s == '/')
        return slash(s);
    for (unsigned i = 0; i < sizeof commands / sizeof commands[0]; i++) {
        size_t n = strlen(commands[i].name);
        if (!strncmp(s, commands[i].name, n) && (!s[n] || s[n] == ' ')) {
            if (commands[i].run == cmd_config || commands[i].run == cmd_model) {
                if (!settings_ready()) {
                    status("Loading model settings; try again shortly");
                    return false;
                }
                if (busy) {
                    status("Cancel generation before changing settings");
                    return true;
                }
            }
            commands[i].run(skip_spaces(s + n));
            return true;
        }
    }
    const char *error = "Unknown command. Type help";
    if (terminal)
        console_line(error);
    else
        status(error);
    return true;
}
bool command(const char *line) {
    const char *s = skip_spaces(line);
    if (!*s)
        return true;
    if (terminal) {
        char echoed[INPUT_SIZE + 2] = "> ";
        append(echoed, sizeof echoed, command_display(line));
        console_line(echoed);
        scroll_rows = 0;
    }
    if (os_command(s))
        return true;
    cli_command = terminal ? CLI_RUNNING : CLI_IDLE;
    bool accepted = session_command(s);
    if (cli_command == CLI_HAS_STATUS && console_count)
        console_line(info);
    cli_command = CLI_IDLE;
    return accepted;
}
static void reset_comp(void) {
    composition[0] = 0;
    candidate_page = 0;
}
static void add_input(unsigned code) {
    if (editor.active) {
        editor_insert(code);
        return;
    }
    char b[5] = {0};
    size_t n = utf8_put(b, code);
    if (strlen(input) + n < sizeof input)
        strcat(input, b);
}
static void pick(unsigned i) {
    const char *p = candidate_list();
    unsigned skip = candidate_page * 5 + i;
    while (*p && skip--)
        utf8_next(&p);
    if (*p) {
        add_input(utf8_next(&p));
        reset_comp();
    }
}
static bool ime_key(int key) {
    if (*composition) {
        if (key == KEY_RIGHT || key == '=') {
            const char *p = candidate_list();
            unsigned n = 0;
            while (*p) {
                utf8_next(&p);
                n++;
            }
            if ((candidate_page + 1) * 5 < n)
                candidate_page++;
            return true;
        }
        if (key == KEY_LEFT || key == '-') {
            if (candidate_page)
                candidate_page--;
            return true;
        }
        if (key == ' ' || key == '\r') {
            pick(0);
            return true;
        }
        if (key >= '1' && key <= '5') {
            pick(key - '1');
            return true;
        }
    }
    if (pinyin_on && (editor.active || !shortcut_typing()) && key >= 'a' && key <= 'z') {
        size_t n = strlen(composition);
        if (n + 1 < sizeof composition) {
            composition[n] = (char)key;
            composition[n + 1] = 0;
            candidate_page = 0;
        }
        return true;
    }
    return false;
}
void app_key(int key) {
    revision++;
    if (editor.active) {
        if (editor.saving)
            return;
        if (key == KEY_LANG) {
            pinyin_on = !pinyin_on;
            reset_comp();
        } else if (*composition && key == 27)
            reset_comp();
        else if (*composition && key == 8) {
            composition[strlen(composition) - 1] = 0;
            candidate_page = 0;
        } else if (editor.mode != EDIT_INSERT || !ime_key(key))
            editor_key(key);
        return;
    }
    if (key == KEY_MODE) {
        view = VIEW_CHAT;
        shortcut_index = 0;
        selected_by_arrow = false;
        strcpy(terminal ? saved_cli : saved_chat, input);
        terminal = !terminal;
        strcpy(input, terminal ? saved_cli : saved_chat);
        reset_comp();
        return;
    }
    if (key == KEY_LANG) {
        pinyin_on = !pinyin_on;
        reset_comp();
        return;
    }
    if (key == 27) {
        if (*composition)
            reset_comp();
        else if (view != VIEW_CHAT) {
            view = VIEW_CHAT;
            status(busy ? "生成中…" : "Ready");
        } else if (shortcut_typing()) {
            input[0] = 0;
            shortcut_index = 0;
            selected_by_arrow = false;
        } else
            model_backend.cancel();
        return;
    }
    if (view != VIEW_CHAT && (key == KEY_PGUP || key == KEY_PGDN)) {
        if (key == KEY_PGDN)
            panel_scroll += 6;
        else
            panel_scroll = panel_scroll > 6 ? panel_scroll - 6 : 0;
        return;
    }
    if (shortcut_typing() && (key == KEY_UP || key == KEY_DOWN || key == '\t')) {
        const Shortcut *item = shortcut_option(shortcut_index);
        if (!item)
            return;
        if (key == '\t')
            complete_shortcut(item);
        else {
            if (key == KEY_UP && shortcut_index)
                shortcut_index--;
            if (key == KEY_DOWN && shortcut_option(shortcut_index + 1))
                shortcut_index++;
            selected_by_arrow = true;
        }
        return;
    }
    if (key == '\r' && selected_by_arrow && shortcut_typing()) {
        const Shortcut *item = shortcut_option(shortcut_index);
        if (item) {
            complete_shortcut(item);
            if (*item->argument)
                return;
        }
    } else if (key == '\r' && input[1] && shortcut_typing()) {
        const Shortcut *item = shortcut_option(0);
        if (item && (strcmp(input + 1, item->name) || *item->argument)) {
            complete_shortcut(item);
            return;
        }
    }
    if (key == 8 || (key >= 32 && key < 127)) {
        view = VIEW_CHAT;
        shortcut_index = 0;
        selected_by_arrow = false;
    }
    if (key == KEY_PGUP) {
        if (scroll_rows < 65536)
            scroll_rows += 6;
        return;
    }
    if (key == KEY_PGDN) {
        scroll_rows = scroll_rows > 6 ? scroll_rows - 6 : 0;
        return;
    }
    if (key == 8) {
        char *s = *composition ? composition : input;
        size_t n = strlen(s);
        if (n) {
            do {
                n--;
            } while (n && ((u8)s[n] & 192) == 128);
            s[n] = 0;
        }
        candidate_page = 0;
        return;
    }
    if (ime_key(key))
        return;
    if (key == '\r') {
        if (terminal) {
            if (!command(input))
                return;
            memset(saved_cli, 0, sizeof saved_cli);
        } else if (*input == '/') {
            if (!slash(input))
                return;
            memset(saved_chat, 0, sizeof saved_chat);
        } else if (!submit(input))
            return;
        shortcut_index = 0;
        selected_by_arrow = false;
        memset(input, 0, sizeof input);
        return;
    }
    if (key >= 32 && key < 127)
        add_input(key);
}
