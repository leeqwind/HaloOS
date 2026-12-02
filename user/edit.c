// Usage: edit PATH
// Help: 打开 UTF-8 文本文件。文件不存在时在首次保存时创建，正文最多 64 KiB。
// Help: 按 i 插入，Esc 返回普通模式。:w 保存，:wq 保存并退出，:q! 放弃修改退出。
// Help: 按 F2 切换拼音。保存冲突时保留修改。示例：edit "/data/meeting notes.txt"
#include "edit/model.h"
static char original[EDIT_LIMIT + 4], output[EDIT_LIMIT + 4];
static unsigned original_size, bom;
static bool existed;
static HaloFrame frame;
static HaloTermSize size;
static bool text_file(const char *s, unsigned length) {
    const char *end = s + length;
    while (s < end) {
        const char *start = s;
        unsigned ch = utf8_next(&s);
        if (ch == 0 || ch == 127 || (ch < 32 && ch != '\r' && ch != '\n' && ch != '\t') ||
            (ch == '\r' && *s != '\n'))
            return false;
        if (ch == 0xfffd && (s - start != 3 || memcmp(start, "\xef\xbf\xbd", 3)))
            return false;
    }
    return true;
}

static int open_file(const char *name) {
    int rc = (int)call3(H_REALPATH, name, editor.path, 1);
    if (rc < 0)
        return rc;
    HaloEntry e;
    rc = (int)call2(H_STAT, editor.path, &e);
    existed = rc == 0;
    if (existed) {
        if (e.directory || e.size > sizeof original - 1)
            return e.directory ? H_DENIED : H_LIMIT;
        int fd = (int)call2(H_OPEN, editor.path, H_RDONLY);
        if (fd < 0)
            return fd;
        while (original_size < e.size) {
            unsigned n = e.size - original_size;
            if (n > HALO_IO)
                n = HALO_IO;
            rc = (int)call3(H_READ, fd, original + original_size, n);
            if (rc != (int)n) {
                call1(H_CLOSE, fd);
                return rc < 0 ? rc : H_IOERR;
            }
            original_size += n;
        }
        rc = (int)call1(H_CLOSE, fd);
        if (rc < 0)
            return rc;
    } else if (rc != H_NOENT)
        return rc;
    bom = original_size >= 3 && !memcmp(original, "\xef\xbb\xbf", 3) ? 3 : 0;
    if (original_size - bom > EDIT_LIMIT || !text_file(original + bom, original_size - bom))
        return H_INVALID;
    editor.length = original_size - bom;
    memcpy(editor.text, original + bom, editor.length);
    const char *lf = strchr(editor.text, '\n');
    editor.crlf = lf && lf > editor.text && lf[-1] == '\r';
    editor.active = true;
    if (!existed)
        strcpy(editor.notice, "New file");
    return 0;
}
static void save_file(void) {
    memcpy(output, original, bom);
    memcpy(output + bom, editor.text, editor.length);
    HaloReplace r = {existed, original_size, bom + editor.length, HARG(original), HARG(output)};
    int rc = (int)call2(H_REPLACE, editor.path, &r);
    editor.saving = false;
    if (rc < 0) {
        strcpy(editor.notice, "Save failed: ");
        append(editor.notice, sizeof editor.notice, os_error(rc));
        return;
    }
    memcpy(original, output, r.after_size);
    original_size = r.after_size;
    existed = true;
    editor.dirty = false;
    editor_mark_written();
    strcpy(editor.notice, "Written");
    if (editor.quit_after_save) {
        editor.active = false;
        print("edit: written");
    }
}
static void render(void) {
    unsigned cols = size.columns > 9 ? size.columns - 8 : 2, pos, row, column;
    editor_viewport(size.rows, cols, &pos, &row, &column);
    strcpy(frame.title, editor.path);
    if (editor.dirty)
        strcat(frame.title, " *");
    frame.cursor_row = row - editor.top;
    frame.cursor_col = 8 + column - editor.left;
    frame.insert = editor.mode == EDIT_INSERT;
    frame.rows = 0;
    for (unsigned i = 0; i < size.rows; i++) {
        char *out = frame.lines[i];
        out[0] = 0;
        char number[16] = "";
        format_uint(number, sizeof number, editor.top + i + 1);
        for (unsigned j = (unsigned)strlen(number); j < 7; j++)
            strcat(out, " ");
        strcat(out, number);
        strcat(out, " ");
        unsigned end = editor_line_end(pos), col = 0;
        const char *p = editor.text + pos;
        while (p < editor.text + end && col < editor.left + cols) {
            const char *start = p;
            unsigned code = utf8_next(&p), width = editor_cell_width(code, col);
            if (col >= editor.left && col + width <= editor.left + cols) {
                if (code == '\t')
                    for (unsigned k = 0; k < width; k++)
                        strcat(out, " ");
                else {
                    size_t used = strlen(out);
                    if (used + (p - start) >= HALO_LINE_BYTES)
                        break;
                    memcpy(out + used, start, p - start);
                    out[used + (p - start)] = 0;
                }
            }
            col += width;
        }
        frame.rows++;
        if (end == editor.length)
            break;
        pos = editor_next(end);
    }
    if (editor.mode == EDIT_COMMAND) {
        strcpy(frame.status, ":");
        strcat(frame.status, editor.command);
    } else {
        strcpy(frame.status, frame.insert ? "INSERT    Ln " : "NORMAL    Ln ");
        format_uint(frame.status, sizeof frame.status, row + 1);
        strcat(frame.status, "  Col ");
        format_uint(frame.status, sizeof frame.status, column + 1);
        strcat(frame.status, "   ");
        append(frame.status, sizeof frame.status, editor.notice);
    }
    strcpy(frame.hint, frame.insert ? "F2 EN / 拼音    Esc 普通模式"
                                    : "i 插入    hjkl 移动    :w 保存    :q 退出");
}
int program(unsigned n, const char **v) {
    if (n != 2)
        return H_INVALID;
    int rc = open_file(v[1]);
    if (rc < 0)
        return rc;
    rc = (int)call1(H_TTY_OPEN, &size);
    while (rc >= 0 && editor.active) {
        render();
        rc = (int)call1(H_TTY_FRAME, &frame);
        if (rc < 0)
            break;
        int key = (int)call0(H_TTY_KEY);
        if (key < 0)
            return key;
        if (key >= HALO_TEXT_KEY)
            editor_insert((unsigned)(key - HALO_TEXT_KEY));
        else
            editor_key(key);
        if (editor.saving)
            save_file();
    }
    return rc;
}
