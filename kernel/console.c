#include "console.h"

char console_lines[CONSOLE_LINES][CONSOLE_LINE_SIZE];
unsigned console_count;
SetupGuide console_setup = SETUP_AUTO;
static bool partial;
static bool reply_line[CONSOLE_LINES];

static void write_text(const char *s, bool stream) {
    if (!stream)
        partial = false;
    do {
        if (!partial) {
            unsigned slot = console_count++ % CONSOLE_LINES;
            console_lines[slot][0] = 0;
            reply_line[slot] = stream;
        }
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
    revision++;
}

void console_line(const char *s) {
    write_text(s, false);
}

void console_delta(const char *s) {
    if (*s)
        write_text(s, true);
}
void console_finish_reply(void) {
    memset(reply_line, 0, sizeof reply_line);
    partial = false;
}
void console_discard_reply(void) {
    // Preserve shell output interleaved with the interrupted stream, including after wraparound.
    static char kept[CONSOLE_LINES][CONSOLE_LINE_SIZE];
    unsigned count = 0;
    unsigned first = console_count > CONSOLE_LINES ? console_count - CONSOLE_LINES : 0;
    for (unsigned i = first; i < console_count; i++) {
        unsigned slot = i % CONSOLE_LINES;
        if (!reply_line[slot])
            strcpy(kept[count++], console_lines[slot]);
    }
    memcpy(console_lines, kept, count * sizeof kept[0]);
    console_count = count;
    console_finish_reply();
    revision++;
}

void console_clear(void) {
    memset(console_lines, 0, sizeof console_lines);
    console_count = 0;
    console_finish_reply();
    console_setup = SETUP_CLOSED;
    revision++;
}
