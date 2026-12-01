#include "console.h"

char console_lines[CONSOLE_LINES][CONSOLE_LINE_SIZE];
unsigned console_count;
bool console_started;
static bool partial;

static void write_text(const char *s, bool stream) {
    if (!stream)
        partial = false;
    do {
        if (!partial)
            console_lines[console_count++ % CONSOLE_LINES][0] = 0;
        char *line = console_lines[(console_count - 1) % CONSOLE_LINES];
        size_t n = strlen(line);
        while (*s && *s != '\n') {
            const char *next = s;
            utf8_next(&next);
            size_t bytes = next - s;
            if (n + bytes >= CONSOLE_LINE_SIZE)
                break;
            memcpy(line + n, s, bytes);
            n += bytes;
            s = next;
        }
        line[n] = 0;
        partial = stream && !*s;
        if (*s == '\n')
            s++;
    } while (*s);
    console_started = true;
    revision++;
}

void console_line(const char *s) {
    write_text(s, false);
}

void console_delta(const char *s) {
    if (*s)
        write_text(s, true);
}

void console_clear(void) {
    memset(console_lines, 0, sizeof console_lines);
    console_count = 0;
    partial = false;
    console_started = true;
    revision++;
}
