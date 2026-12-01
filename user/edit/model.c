#include "model.h"

Editor editor;
// One undo step groups the edits between entering and leaving insert mode.
static struct {
    bool valid, dirty, inserting;
    unsigned length, cursor;
    char text[EDIT_LIMIT + 1];
} undo;
void editor_reset_undo(void) {
    undo.valid = undo.inserting = false;
}
void editor_mark_written(void) {
    if (undo.valid)
        undo.dirty = undo.length != editor.length || memcmp(undo.text, editor.text, editor.length);
}
static void remember(void) {
    if (undo.inserting)
        return;
    undo.valid = true;
    undo.inserting = editor.mode == EDIT_INSERT;
    undo.length = editor.length;
    undo.cursor = editor.cursor;
    undo.dirty = editor.dirty;
    memcpy(undo.text, editor.text, editor.length + 1);
}
static bool newline(unsigned pos) {
    return editor.text[pos] == '\r' || editor.text[pos] == '\n';
}
unsigned editor_line_start(unsigned pos) {
    while (pos && editor.text[pos - 1] != '\n')
        pos--;
    return pos;
}
unsigned editor_line_end(unsigned pos) {
    while (pos < editor.length && !newline(pos))
        pos++;
    return pos;
}
unsigned editor_next(unsigned pos) {
    if (editor.text[pos] == '\r')
        return pos + 2;
    const char *s = editor.text + pos;
    utf8_next(&s);
    return (unsigned)(s - editor.text);
}
static unsigned previous(unsigned pos) {
    if (!pos)
        return 0;
    pos--;
    if (pos && editor.text[pos] == '\n' && editor.text[pos - 1] == '\r')
        return pos - 1;
    while (pos && ((u8)editor.text[pos] & 192) == 128)
        pos--;
    return pos;
}
unsigned editor_cell_width(unsigned code, unsigned column) {
    return code == '\t' ? 4 - column % 4 : code < 128 ? 1 : 2;
}
static unsigned cell_column(unsigned start, unsigned end) {
    unsigned col = 0;
    const char *s = editor.text + start;
    while (s < editor.text + end)
        col += editor_cell_width(utf8_next(&s), col);
    return col;
}
void editor_viewport(unsigned rows, unsigned columns, unsigned *first, unsigned *row,
                     unsigned *column) {
    unsigned line = 0, start = editor_line_start(editor.cursor);
    for (unsigned i = 0; i < start; i++)
        if (editor.text[i] == '\n')
            line++;
    *row = line;
    *column = cell_column(start, editor.cursor);
    if (line < editor.top)
        editor.top = line;
    else if (line - editor.top >= rows)
        editor.top = line - rows + 1;
    if (*column < editor.left)
        editor.left = *column;
    else if (*column - editor.left + 2 > columns)
        editor.left = *column + 2 - columns;
    while (line > editor.top) {
        start = editor_line_start(previous(start));
        line--;
    }
    *first = start;
}
static void normal_cursor(void) {
    if (editor.mode == EDIT_NORMAL && editor.cursor > editor_line_start(editor.cursor) &&
        (!editor.text[editor.cursor] || newline(editor.cursor)))
        editor.cursor = previous(editor.cursor);
}
static void vertical(bool down) {
    unsigned start = editor_line_start(editor.cursor), col = cell_column(start, editor.cursor);
    if (down) {
        unsigned end = editor_line_end(editor.cursor);
        if (end == editor.length)
            return;
        start = editor_next(end);
    } else {
        if (!start)
            return;
        start = editor_line_start(previous(start));
    }
    const char *s = editor.text + start;
    editor.cursor = start;
    for (unsigned visual = 0; *s && !newline(editor.cursor);) {
        visual += editor_cell_width(utf8_next(&s), visual);
        if (visual > col)
            break;
        editor.cursor = (unsigned)(s - editor.text);
    }
    normal_cursor();
}
static bool insert(const char *s, unsigned size) {
    if (size > EDIT_LIMIT - editor.length) {
        strcpy(editor.notice, "File size limit: 64 KiB");
        return false;
    }
    char *at = editor.text + editor.cursor;
    remember();
    memmove(at + size, at, editor.length - editor.cursor + 1);
    memcpy(at, s, size);
    editor.length += size;
    editor.cursor += size;
    editor.dirty = true;
    return true;
}
void editor_insert(unsigned code) {
    char bytes[4];
    unsigned size = (unsigned)utf8_put(bytes, code);
    insert(bytes, size);
}
static void erase(unsigned start, unsigned end) {
    if (start == end)
        return;
    remember();
    memmove(editor.text + start, editor.text + end, editor.length - end + 1);
    editor.length -= end - start;
    editor.cursor = start;
    editor.dirty = true;
    normal_cursor();
}
static void ex_command(void) {
    const char *cmd = editor.command;
    editor.mode = EDIT_NORMAL;
    if (!strcmp(cmd, "q!") || (!strcmp(cmd, "q") && !editor.dirty))
        editor.active = false;
    else if (!strcmp(cmd, "q"))
        strcpy(editor.notice, "Unsaved changes. Use :wq to save or :q! to discard.");
    else if (!strcmp(cmd, "w") || !strcmp(cmd, "wq")) {
        editor.saving = true;
        editor.quit_after_save = cmd[1] == 'q';
        strcpy(editor.notice, "Saving...");
    } else
        strcpy(editor.notice, "Use :w, :q, :wq or :q!");
}
void editor_key(int key) {
    if (editor.saving)
        return;
    editor.notice[0] = 0;
    if (editor.mode == EDIT_COMMAND) {
        size_t n = strlen(editor.command);
        if (key == '\r')
            ex_command();
        else if (key == 27 || (key == 8 && !n))
            editor.mode = EDIT_NORMAL;
        else if (key == 8)
            editor.command[n - 1] = 0;
        else if (key >= 32 && key < 127 && n + 1 < sizeof editor.command) {
            editor.command[n] = (char)key;
            editor.command[n + 1] = 0;
        }
        return;
    }
    bool normal = editor.mode == EDIT_NORMAL;
    unsigned at = editor.cursor;
    char prefix = editor.prefix;
    editor.prefix = 0;
    if (normal && prefix == 'g' && key == 'g') {
        editor.cursor = 0;
        return;
    }
    if (normal && prefix == 'd' && key == 'd') {
        unsigned start = editor_line_start(at), end = editor_line_end(at);
        if (end < editor.length)
            end = editor_next(end);
        else
            start = previous(start);
        erase(start, end);
        editor.cursor = editor_line_start(editor.cursor);
        return;
    }
    if (key == HALO_UP || (normal && key == 'k'))
        vertical(false);
    else if (key == HALO_DOWN || (normal && key == 'j'))
        vertical(true);
    else if (key == HALO_LEFT || (normal && key == 'h')) {
        if (at > editor_line_start(at))
            editor.cursor = previous(at);
    } else if (key == HALO_RIGHT || (normal && key == 'l')) {
        if (at < editor.length && !newline(at))
            editor.cursor = editor_next(at);
        normal_cursor();
    } else if (normal) {
        switch (key) {
        case 'g':
        case 'd':
            editor.prefix = (char)key;
            editor.notice[0] = (char)key;
            editor.notice[1] = 0;
            break;
        case 'G':
            editor.cursor = editor_line_start(editor.length);
            break;
        case 'u':
            if (undo.valid) {
                memcpy(editor.text, undo.text, undo.length + 1);
                editor.cursor = undo.cursor;
                editor.length = undo.length;
                editor.dirty = undo.dirty;
                editor_reset_undo();
                normal_cursor();
            } else
                strcpy(editor.notice, "Nothing to undo");
            break;
        case '0':
            editor.cursor = editor_line_start(at);
            break;
        case '$':
            editor.cursor = editor_line_end(at);
            normal_cursor();
            break;
        case 'a':
            if (at < editor.length && !newline(at))
                editor.cursor = editor_next(at);
            // Fall through to insert mode.
        case 'i':
            editor.mode = EDIT_INSERT;
            break;
        case 'o':
            editor.cursor = editor_line_end(at);
            editor.mode = EDIT_INSERT;
            if (insert(editor.crlf ? "\r\n" : "\n", editor.crlf ? 2 : 1))
                undo.cursor = at;
            else {
                editor.cursor = at;
                editor.mode = EDIT_NORMAL;
            }
            break;
        case 'x':
            if (at < editor.length && !newline(at))
                erase(at, editor_next(at));
            break;
        case ':':
            editor.command[0] = 0;
            editor.mode = EDIT_COMMAND;
            break;
        }
    } else if (key == 27) {
        editor.mode = EDIT_NORMAL;
        undo.inserting = false;
        if (at > editor_line_start(at))
            editor.cursor = previous(at);
    } else if (key == 8)
        erase(previous(at), at);
    else if (key == '\r')
        insert(editor.crlf ? "\r\n" : "\n", editor.crlf ? 2 : 1);
    else if (key == '\t' || (key >= 32 && key < 127))
        editor_insert(key);
}
