#include "session.h"
#include "../sdk/halo.h"
#include "netdiag.h"
#include "context.h"
#include "extensions.h"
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
static bool oversized, has_prompt, console_reply, retry_manual_summary;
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
    status("Ready");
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
void reply_restart(void) {
    if (context_is_compacting()) {
        context_reset_draft();
        return;
    }
    if (has_prompt) {
        Message *answer = &history[message_count - 1];
        if (*answer->text && console_reply)
            console_discard_reply();
        answer->text[0] = 0;
        oversized = false;
        revision++;
    }
}
void reply_end(ReplyResult result, const char *detail) {
    if (!busy)
        return;
    bool ok = result == REPLY_COMPLETE;
    if (context_is_compacting()) {
        const char *error = context_finish(ok);
        retry_manual_summary = !has_prompt && (!ok || error);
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
            if (!error) {
                append(message, sizeof message, " · ");
                append(message, sizeof message, detail);
            }
            append(message, sizeof message, "。用 /retry 重试");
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
        if (u->complete) {
            context_record(u[0].text, u[1].text);
            console_setup = SETUP_CLOSED;
        }
    }
    has_prompt = false;
    if (oversized)
        status("Reply exceeded 16 KiB; omitted from future context");
    else if (detail != info) {
        status(detail);
        if (result == REPLY_RETRIES_EXHAUSTED)
            append(info, sizeof info, "。用 /retry 重试");
    }
    if (console_reply) {
        console_finish_reply();
        if ((!ok || oversized) && cli_command == CLI_IDLE)
            console_line(info);
    }
    console_reply = false;
}
static bool submit(const char *s, bool reuse_turn) {
    if (!*s || busy)
        return false;
    if (extensions_pending()) {
        status("正在读取扩展，请稍候");
        return false;
    }
    if (!settings_ready()) {
        status("Loading model settings; try again shortly");
        return false;
    }
    if (strlen(s) >= INPUT_SIZE) {
        status("Prompt exceeds input limit");
        return false;
    }
    if (!reuse_turn) {
        Message *u = &history[message_count++];
        u->assistant = false;
        u->complete = false;
        strcpy(u->text, s);
        Message *a = &history[message_count++];
        a->assistant = true;
        a->complete = false;
        a->text[0] = 0;
    }
    busy = true;
    has_prompt = true;
    oversized = false;
    context_plan(s, false);
    scroll_rows = 0;
    if (!model_backend.begin()) {
        context_finish(false);
        busy = has_prompt = false;
        if (!reuse_turn)
            message_count -= 2;
        return false;
    }
    console_reply = terminal;
    retry_manual_summary = false;
    history[message_count - 1].text[0] = 0;
    if (message_count > MAX_MESSAGES) {
        memmove(history, history + 2, MAX_MESSAGES * sizeof(Message));
        message_count -= 2;
    }
    if (context_is_compacting())
        status("正在整理历史摘要，完成后将发送问题");
    return true;
}
enum { VIEW_CHAT, VIEW_HELP, VIEW_CONTEXT, VIEW_EXTENSIONS };
static int view;
unsigned shortcut_index, panel_scroll;
static bool selected_by_arrow;
static const Shortcut shortcuts[] = {
    {"help", "[指令]", "查看对话指令",
     "省略参数时列出全部指令。可带或省略名称前的斜杠。\n示例：/help /retry"},
    {"context", "", "查看固定信息、历史摘要和上下文用量",
     "同时显示保留的原文轮数和 UTF-8 字节用量。用 PgUp/PgDn 翻页，Esc 返回。"},
    {"remember", "内容", "将信息原样保留在本次对话",
     "把整段内容追加到固定信息，总计最多 2047 个 UTF-8 字节。\n示例：/remember 项目名称是 HaloOS"},
    {"forget", "", "清除固定信息",
     "清空 /remember 添加的内容。先前出现在对话原文或摘要中的文字仍保留。"},
    {"compact", "", "请当前模型压缩较早的对话",
     "成功时更新内部摘要并保留近期原文。失败或取消时保留原有上下文。"},
    {"new", "", "开始新对话，清空记录、固定信息和摘要",
     "也会清除当前技能和工具选择。模型配置继续使用。"},
    {"stop", "", "停止正在生成的回答或摘要",
     "取消当前请求，包括等待重连的请求。之后可用 /retry 重试。"},
    {"retry", "", "重试最近一次失败或取消的问题或摘要",
     "问题在原位置重试，不新增一轮。成功的请求无需重试。"},
    {"skill", "来源 名称", "启用技能，或用 /skill off 关闭",
     "来源用 builtin 或 custom。用 /skill auto 恢复默认内置指导。\n示例：/skill builtin commands"},
    {"skills", "", "查看内置和自定义技能",
     "列出当前选择以及 ISO 和主数据盘可用的技能，用 PgUp/PgDn 翻页，Esc 返回。"},
    {"tool", "来源 名称", "启用模型工具，或用 /tool off 关闭",
     "来源用 builtin 或 custom。用 /tool auto 恢复默认只读工具。\n示例：/tool builtin halo_command"},
    {"tools", "", "查看内置和自定义模型工具",
     "列出当前选择以及 ISO 和主数据盘可用的模型工具，用 PgUp/PgDn 翻页，Esc 返回。"},
};
static const Shortcut *help_item;
#define SHORTCUT_COUNT (sizeof shortcuts / sizeof shortcuts[0])
const Shortcut *shortcut_at(unsigned index) {
    return index < SHORTCUT_COUNT ? &shortcuts[index] : NULL;
}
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
    if (view == VIEW_EXTENSIONS)
        return extensions_panel();
    if (view == VIEW_CONTEXT) {
        context_describe(text, sizeof text);
        return text;
    }
    if (help_item) {
        strcpy(text, "/");
        append(text, sizeof text, help_item->name);
        if (*help_item->argument) {
            append(text, sizeof text, " ");
            append(text, sizeof text, help_item->argument);
        }
        append(text, sizeof text, "\n\n");
        append(text, sizeof text, help_item->description);
        append(text, sizeof text, "\n");
        append(text, sizeof text, help_item->detail);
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
    append(text, sizeof text, "\n输入 /help 指令 查看详细说明。发送以 / 开头的原文时，请输入 //。");
    return text;
}
static bool shortcut_needs_argument(const Shortcut *item) {
    return *item->argument && *item->argument != '[';
}
static void complete_shortcut(const Shortcut *item) {
    strcpy(input, "/");
    strcat(input, item->name);
    if (shortcut_needs_argument(item))
        strcat(input, " ");
    shortcut_index = 0;
    selected_by_arrow = false;
}
static bool slash(const char *s) {
    if (s[1] == '/') {
        if (!submit(s + 1, false))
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
    if (strcmp(item->name, "help") && !!*args != !!*item->argument) {
        if (!strcmp(item->name, "skill"))
            status("用法 /skill builtin|custom NAME 或 /skill auto|off");
        else if (!strcmp(item->name, "tool"))
            status("用法 /tool builtin|custom NAME 或 /tool auto|off");
        else
            status(*item->argument ? "请输入 /remember 内容" : "这条指令没有参数");
        return false;
    }
    const char *name = item->name;
    panel_scroll = 0;
    if (!strcmp(name, "help")) {
        help_item = NULL;
        if (*args) {
            if (*args == '/')
                args++;
            for (unsigned i = 0; i < SHORTCUT_COUNT; i++)
                if (!strcmp(args, shortcuts[i].name)) {
                    help_item = shortcuts + i;
                    break;
                }
            if (!help_item) {
                status("找不到该指令。输入 /help 查看全部指令");
                return false;
            }
        }
        view = VIEW_HELP;
        status("PgUp/PgDn 滚动    Esc 返回对话");
        return true;
    }
    if (!strcmp(name, "context")) {
        view = VIEW_CONTEXT;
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
    if (!strcmp(name, "skills") || !strcmp(name, "tools")) {
        ExtensionKind kind = *name == 's' ? EXT_SKILL : EXT_TOOL;
        if (!extensions_request(kind, NULL))
            return false;
        view = VIEW_EXTENSIONS;
        return true;
    }
    if (!strcmp(name, "skill") || !strcmp(name, "tool"))
        return extensions_request(*name == 's' ? EXT_SKILL : EXT_TOOL, args);
    if (extensions_pending()) {
        status("正在读取扩展，请稍候");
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
        extensions_clear();
        memset(history, 0, sizeof history);
        message_count = scroll_rows = 0;
        retry_manual_summary = false;
        memset(saved_chat, 0, sizeof saved_chat);
        memset(saved_cli, 0, sizeof saved_cli);
        status("新对话已就绪");
        return true;
    }
    if (!strcmp(name, "retry") && !retry_manual_summary) {
        if (message_count < 2 || history[message_count - 1].complete) {
            status("没有需要重试的问题");
            return true;
        }
        return submit(history[message_count - 2].text, true);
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
static void cmd_chat(const char *s) {
    if (!*s) {
        terminal = false;
        revision++;
    } else if (busy)
        status("Generation in progress");
    else
        submit(s, false);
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
static void cmd_config(unsigned action, const char *s) {
    if (action == SESSION_ENDPOINT) {
        Url previous, parsed;
        if (!parse_endpoint(s, responses, &parsed)) {
            status("Invalid HTTP(S) base URL");
            return;
        }
        bool changed = *endpoint && parse_endpoint(endpoint, responses, &previous) &&
                       (previous.tls != parsed.tls || strcmp(previous.authority, parsed.authority));
        if (!setting(endpoint, sizeof endpoint, s))
            return;
        settings_changed();
        if (changed && *api_key) {
            memset(api_key, 0, sizeof api_key);
            status("Endpoint changed; set its API key");
        } else
            status(settings_status());
    } else if (action == SESSION_KEY || action == SESSION_KEY_SAVE) {
        if (action == SESSION_KEY && !setting(api_key, sizeof api_key, s))
            return;
        if (action == SESSION_KEY_SAVE && !*api_key) {
            status("Set an API key with config key <key> first");
            return;
        }
        settings_changed();
        status(*api_key && settings_has_disk() ? MODEL_KEY_SAVE_NOTICE : settings_status());
    } else if (action == SESSION_KEY_CLEAR) {
        memset(api_key, 0, sizeof api_key);
        settings_changed();
        status("API key cleared");
    } else if (action == SESSION_SAVE) {
        settings_changed();
        status(settings_status());
    } else if (action == SESSION_PROTOCOL) {
        if (strcmp(s, "chat") && strcmp(s, "responses"))
            return;
        responses = !strcmp(s, "responses");
        settings_changed();
        status(settings_status());
    } else {
        char url[sizeof endpoint + 10] = "Endpoint: ";
        char model[sizeof model_name + 7] = "Model: ";
        strcat(url, *endpoint ? endpoint : "(unset)");
        strcat(model, *model_name ? model_name : "(unset)");
        console_line(url);
        console_line(responses ? "Protocol: responses" : "Protocol: chat");
        console_line(model);
        console_line(*api_key ? "API key: set" : "API key: unset");
        status(settings_status());
    }
}
int session_request(unsigned action, const char *s) {
    if (action == SESSION_SLASH && *s != '/')
        return H_INVALID;
    if (action != SESSION_CHAT && action != SESSION_SLASH) {
        console_setup = SETUP_OPEN;
        revision++;
        if (action != SESSION_CONFIG && (!settings_ready() || busy)) {
            status(busy ? "Cancel generation before changing settings" : "Loading model settings");
            return H_BUSY;
        }
    }
    cli_command = terminal ? CLI_RUNNING : CLI_IDLE;
    switch (action) {
    case SESSION_CHAT:
        cmd_chat(s);
        break;
    case SESSION_MODEL:
        cmd_model(s);
        break;
    case SESSION_ENDPOINT:
    case SESSION_KEY:
    case SESSION_KEY_SAVE:
    case SESSION_KEY_CLEAR:
    case SESSION_SAVE:
    case SESSION_PROTOCOL:
    case SESSION_CONFIG:
        cmd_config(action, s);
        break;
    case SESSION_SLASH:
        slash(s);
        break;
    default:
        cli_command = CLI_IDLE;
        return H_INVALID;
    }
    if (cli_command == CLI_HAS_STATUS)
        console_line(info);
    cli_command = CLI_IDLE;
    return 0;
}
bool command(const char *line) {
    while (*line == ' ')
        line++;
    if (!*line)
        return true;
    if (!os_command(line))
        return false;
    if (terminal) {
        char echoed[INPUT_SIZE + 2] = "> ";
        append(echoed, sizeof echoed, command_display(line));
        console_line(echoed);
        scroll_rows = 0;
    }
    return true;
}
static void reset_comp(void) {
    composition[0] = 0;
    candidate_page = 0;
}
static bool add_text(const char *text) {
    if (tty_owner && terminal) {
        while (*text)
            tty_input(HALO_TEXT_KEY + utf8_next(&text));
        return true;
    }
    if (strlen(input) + strlen(text) >= sizeof input)
        return false;
    strcat(input, text);
    return true;
}
static void add_input(unsigned code) {
    char b[5] = {0};
    utf8_put(b, code);
    add_text(b);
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
static bool punctuation(unsigned key) {
    return (key >= '!' && key <= '/') || (key >= ':' && key <= '@') ||
           (key >= '[' && key <= '`') || (key >= '{' && key <= '~');
}
static bool fullwidth_punctuation(int key) {
    if (tty_owner && terminal)
        return true;
    if ((key == '/' && !*input) || shortcut_typing())
        return false;
    if (!terminal)
        return true;
    const char *line = input;
    while (*line == ' ')
        line++;
    // Shell paths, option flags, URLs and key values use their literal spelling.
    return !strncmp(line, "chat ", 5) || !strncmp(line, "/remember ", 10) ||
           !strncmp(line, "//", 2);
}
static unsigned chinese_quote(int key) {
    unsigned opening = key == '"' ? 0x201c : 0x2018;
    unsigned closing = opening + 1;
    bool close = false;
    if (tty_owner && terminal) {
        static unsigned editor;
        static unsigned quotes;
        if (editor != tty_owner) {
            editor = tty_owner;
            quotes = 0;
        }
        unsigned bit = key == '"' ? 1 : 2;
        close = (quotes & bit) != 0;
        quotes ^= bit;
    } else {
        // Derive the quote direction from the current draft after a deletion or F1.
        for (const char *p = input; *p;) {
            unsigned c = utf8_next(&p);
            if (c == opening || c == closing)
                close = c == opening;
        }
    }
    return close ? closing : opening;
}
static void add_chinese_punctuation(int key) {
    switch (key) {
    case '.': add_text("。"); break;
    case '\\': add_text("、"); break;
    case '[': add_text("【"); break;
    case ']': add_text("】"); break;
    case '<': add_text("《"); break;
    case '>': add_text("》"); break;
    case '$': add_text("￥"); break;
    case '`': add_text("·"); break;
    case '^': add_text("……"); break;
    case '_': add_text("——"); break;
    case '"':
    case '\'': add_input(chinese_quote(key)); break;
    default: add_input(key + 0xfee0); break;
    }
}
static bool ime_key(int key) {
    if (*composition) {
        if (key == KEY_RIGHT) {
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
        if (key == KEY_LEFT) {
            if (candidate_page)
                candidate_page--;
            return true;
        }
        if (key == '\r') {
            if (add_text(composition))
                reset_comp();
            else
                status("输入框已满");
            return true;
        }
        if (key == ' ') {
            pick(0);
            return true;
        }
        if (key >= '1' && key <= '5') {
            pick(key - '1');
            return true;
        }
    }
    if (pinyin_on && punctuation(key)) {
        if (*composition) {
            if (*candidate_list())
                pick(0);
            else
                add_text(composition);
            reset_comp();
        }
        if (fullwidth_punctuation(key))
            add_chinese_punctuation(key);
        else
            add_input(key);
        return true;
    }
    if (pinyin_on && (tty_owner || !shortcut_typing()) && key >= 'a' && key <= 'z') {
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
    if (tty_owner && terminal && key != KEY_MODE) {
        if (key == KEY_LANG) {
            pinyin_on = !pinyin_on;
            reset_comp();
        } else if (*composition && key == 27)
            reset_comp();
        else if (*composition && key == 8) {
            composition[strlen(composition) - 1] = 0;
            candidate_page = 0;
        } else if (!tty_frame.insert || !ime_key(key))
            tty_input(key);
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
        } else if (!terminal || !cancel_foreground())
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
            if (shortcut_needs_argument(item))
                return;
        }
    } else if (key == '\r' && input[1] && shortcut_typing()) {
        const Shortcut *item = shortcut_option(0);
        if (item && (strcmp(input + 1, item->name) || shortcut_needs_argument(item))) {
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
        } else if (!submit(input, false))
            return;
        shortcut_index = 0;
        selected_by_arrow = false;
        memset(input, 0, sizeof input);
        return;
    }
    if (key >= 32 && key < 127)
        add_input(key);
}
