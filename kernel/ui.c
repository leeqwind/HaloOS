#include "session.h"
#include "editor.h"
#include "context.h"
#include "console.h"
#include "halo_version.h"
extern const u8 font_bits[];

// At the preferred GOP mode each RAM buffer holds a complete frame. Larger modes
// reuse the same workspace in tiles, keeping display memory independent of the heap.
enum { FRAME_PIXELS = 1024 * 768 };
static u32 frame_a[FRAME_PIXELS], frame_b[FRAME_PIXELS];
static u32 *canvas = frame_a, *previous = frame_b;
static Display last_display;
static int tile_x, tile_y, tile_width, tile_height;

static u32 ink(u32 rgb) {
    return screen.format ? rgb : ((rgb & 255) << 16) | (rgb & 0xff00) | (rgb >> 16);
}
static void rect(int x, int y, int w, int h, u32 rgb) {
    if (x < 0 || y < 0 || w <= 0 || h <= 0)
        return;
    int right = x + w, bottom = y + h;
    if (x < tile_x)
        x = tile_x;
    if (y < tile_y)
        y = tile_y;
    if (right > tile_x + tile_width)
        right = tile_x + tile_width;
    if (bottom > tile_y + tile_height)
        bottom = tile_y + tile_height;
    if (x >= right || y >= bottom)
        return;
    u32 color = ink(rgb);
    for (int row = y; row < bottom; row++) {
        u32 *p = canvas + (size_t)(row - tile_y) * tile_width + (x - tile_x);
        for (int i = x; i < right; i++)
            *p++ = color;
    }
}
static int advance(unsigned c) {
    return c < 128 ? 8 : 16;
}
static void glyph(int x, int y, unsigned c, u32 rgb) {
    int width = advance(c);
    if (x < 0 || y < 0 || x + width > (int)screen.width || y + 16 > (int)screen.height ||
        x >= tile_x + tile_width || x + width <= tile_x || y >= tile_y + tile_height ||
        y + 16 <= tile_y)
        return;
    if (c > 65535)
        c = 0xfffd;
    const u8 *g = font_bits + c * 32;
    u32 color = ink(rgb);
    int first_bit = x < tile_x ? tile_x - x : 0;
    int last_bit = x + width > tile_x + tile_width ? tile_x + tile_width - x : width;
    int first_row = y < tile_y ? tile_y - y : 0;
    for (int row = first_row; row < 16 && y + row < tile_y + tile_height; row++) {
        unsigned mask = (g[row * 2] << 8) | g[row * 2 + 1];
        u32 *p = canvas + (size_t)(y + row - tile_y) * tile_width + (x + first_bit - tile_x);
        for (int bit = first_bit; bit < last_bit; bit++)
            if (mask & (0x8000u >> bit))
                p[bit - first_bit] = color;
    }
}
static int label(int x, int y, const char *s, u32 color, int limit) {
    while (*s) {
        unsigned c = utf8_next(&s);
        if (c == '\n' || x + advance(c) > limit)
            break;
        glyph(x, y, c, color);
        x += advance(c);
    }
    return x;
}
static int text_rows(const char *p, bool draw, int row, int skip, int rows, int left, int width) {
    int col = 0;
    while (*p) {
        unsigned c = utf8_next(&p);
        if (c == '\r')
            continue;
        if (c == '\n') {
            row++;
            col = 0;
            continue;
        }
        if (col + advance(c) > width) {
            row++;
            col = 0;
        }
        if (draw && row >= skip && row < skip + rows)
            glyph(left + col, 86 + (row - skip) * 20, c, 0xd9dfea);
        col += advance(c);
    }
    return row + 1;
}
static int transcript(bool draw, int skip, int rows, int left, int width) {
    int row = 0;
    for (unsigned i = 0; i < message_count; i++) {
        const Message *m = &history[i];
        if (draw && row >= skip && row < skip + rows)
            label(left, 86 + (row - skip) * 20, m->assistant ? "HALO" : "YOU",
                  m->assistant ? 0x86d4b4 : 0x99baff, left + width);
        row++;
        row = text_rows(m->text, draw, row, skip, rows, left, width) + 1;
    }
    return row;
}
static int console_text(bool draw, int skip, int rows, int left, int width) {
    unsigned kept = console_count < CONSOLE_LINES ? console_count : CONSOLE_LINES;
    int row = 0;
    for (unsigned i = 0; i < kept; i++) {
        const char *s = console_lines[(console_count - kept + i) % CONSOLE_LINES];
        int x = 0;
        while (*s) {
            unsigned ch = utf8_next(&s);
            int step = advance(ch);
            if (x + step > width) {
                row++;
                x = 0;
            }
            if (draw && row >= skip && row < skip + rows)
                glyph(left + x, 86 + (row - skip) * 20, ch, 0xd9dfea);
            x += step;
        }
        row++;
    }
    return row;
}
static void draw_candidates(int pad, int w, int h) {
    int x = label(pad, h - 29, composition, 0x87dcb8, w - pad) + 14;
    const char *q = candidate_list();
    for (unsigned i = 0; *q && i < candidate_page * 5; i++)
        utf8_next(&q);
    for (unsigned i = 0; *q && i < 5; i++) {
        glyph(x, h - 29, '1' + i, 0x9ba9bc);
        glyph(x + 12, h - 29, utf8_next(&q), 0xe5ebf4);
        x += 45;
    }
}
static void draw_editor(int w, int h, int pad) {
    int left = pad + 60;
    unsigned rows = h > 155 ? (unsigned)(h - 155) / 20 + 1 : 1;
    unsigned columns = w > left + pad + 16 ? (w - left - pad) / 8 : 2;
    unsigned pos, cursor_line, cursor_col;
    editor_viewport(rows, columns, &pos, &cursor_line, &cursor_col);
    int x = label(pad, 21, "EDIT", 0x91cbb4, w - pad);
    x = label(x + 14, 21, editor.path, 0xf0f3f7, w - pad - 20);
    if (editor.dirty)
        label(x + 8, 21, "*", 0x87dcb8, w - pad);
    for (unsigned i = 0; i < rows; i++) {
        int y = 67 + 20 * (int)i;
        unsigned line = editor.top + i;
        char num[12] = "";
        format_uint(num, sizeof num, line + 1);
        label(left - 12 - (int)strlen(num) * 8, y, num, line == cursor_line ? 0x87dcb8 : 0x9ba9bc,
              left);
        unsigned end = editor_line_end(pos), col = 0;
        const char *s = editor.text + pos;
        while (s < editor.text + end && col < editor.left + columns) {
            unsigned ch = utf8_next(&s);
            unsigned width = editor_cell_width(ch, col);
            if (ch != '\t' && col >= editor.left && col + width <= editor.left + columns)
                glyph(left + (int)(col - editor.left) * 8, y, ch, 0xd9dfea);
            col += width;
        }
        if (line == cursor_line) {
            bool insert = editor.mode == EDIT_INSERT;
            rect(left + (int)(cursor_col - editor.left) * 8, insert ? y + 1 : y + 15,
                 insert ? 2 : 8, insert ? 14 : 2, 0x87dcb8);
        }
        if (end == editor.length)
            break;
        pos = editor_next(end);
    }
    rect(pad, h - 68, w - 2 * pad, 1, 0x3d5063);
    if (editor.mode == EDIT_COMMAND) {
        x = label(pad, h - 56, ":", 0x91cbb4, w - pad);
        x = label(x, h - 56, editor.command, 0xf0f3f7, w - pad);
        rect(x + 1, h - 55, 2, 14, 0x87dcb8);
    } else {
        x = label(pad, h - 56, editor.mode == EDIT_INSERT ? "INSERT" : "NORMAL", 0x91cbb4, w - pad);
        char location[48] = "Ln ";
        format_uint(location, sizeof location, cursor_line + 1);
        append(location, sizeof location, "  Col ");
        format_uint(location, sizeof location, cursor_col + 1);
        x = label(x + 16, h - 56, location, 0x9ba9bc, w - pad);
        label(x + 16, h - 56, editor.notice, 0xf0f3f7, w - pad);
    }
    if (*composition)
        draw_candidates(pad, w, h);
    else
        label(pad, h - 29,
              editor.mode == EDIT_INSERT
                  ? (pinyin_on ? "拼音    F2 EN    Esc 普通模式" : "EN    F2 拼音    Esc 普通模式")
                  : "i 插入    hjkl 移动    :w 保存    :q 退出",
              0x9ba9bc, w - pad);
}
static void paint_scene(void) {
    const int w = screen.width, h = screen.height, pad = 28;
    int rows = (h - 224) / 20;
    rect(0, 0, w, h, 0x101620);
    rect(0, 0, w, 59, 0x17212e);
    if (editor.active) {
        draw_editor(w, h, pad);
        return;
    }
    int title_end = label(pad, 21, HALO_RELEASE, 0xf0f3f7, w - 400);
    int mode_end =
        label(title_end + 24, 21, terminal ? "命令行 / Console" : "对话 / Chat", 0x91cbb4, w - 248);
    label(w - 240, 21, "F1 Chat / CLI    F2 EN / 拼音", 0x9ba9bc, w - 8);
    const char *panel = session_panel();
    if (busy && context_is_compacting())
        label(mode_end + 24, 21, "正在压缩历史…", 0x91cbb4, w - 248);
    if (shortcut_typing()) {
        label(pad, 86, "对话指令", 0x91cbb4, w - pad);
        for (unsigned i = 0; i + 1 < (unsigned)rows; i++) {
            const Shortcut *item = shortcut_option(i);
            if (!item) {
                if (!i)
                    label(pad, 114, "未找到匹配的指令", 0x9ba9bc, w - pad);
                break;
            }
            int y = 114 + (int)i * 23;
            if (i == shortcut_index)
                rect(pad - 4, y - 3, w - 2 * pad + 8, 22, 0x202d3d);
            int x = label(pad, y, "/", 0x91cbb4, w - pad);
            x = label(x, y, item->name, 0xf0f3f7, w - pad);
            label(x + 8, y, item->argument, 0x9ba9bc, w - pad);
            label(pad + 200, y, item->description, 0xd9dfea, w - pad);
        }
    } else if (panel) {
        int total = text_rows(panel, false, 0, 0, rows, pad, w - 2 * pad);
        unsigned limit = total > rows ? (unsigned)(total - rows) : 0;
        if (panel_scroll > limit)
            panel_scroll = limit;
        text_rows(panel, true, 0, (int)panel_scroll, rows, pad, w - 2 * pad);
    } else if (terminal && console_started) {
        int total = console_text(false, 0, rows, pad, w - 2 * pad);
        int maxskip = total > rows ? total - rows : 0;
        if (scroll_rows > (unsigned)maxskip)
            scroll_rows = maxskip;
        console_text(true, maxskip - scroll_rows, rows, pad, w - 2 * pad);
    } else if (!message_count) {
        label(pad, 101, terminal ? "配置模型服务" : "开始对话", 0xf0f3f7, w - pad);
        label(pad, 136, "config endpoint https://your-server/v1", 0xb4c0d1, w - pad);
        label(pad, 161, "config protocol responses", 0xb4c0d1, w - pad);
        label(pad, 186, "model <model-name>", 0xb4c0d1, w - pad);
        label(pad, 211, terminal ? "config key <key>" : "按 F1 配置模型，F2 切换全拼输入。",
              0x94a6bb, w - pad);
    } else {
        int total = transcript(false, 0, rows, pad, w - 2 * pad);
        int maxskip = total > rows ? total - rows : 0;
        if (scroll_rows > (unsigned)maxskip)
            scroll_rows = maxskip;
        transcript(true, maxskip - scroll_rows, rows, pad, w - 2 * pad);
    }
    rect(pad, h - 126, w - 2 * pad, 1, 0x3d5063);
    label(pad, h - 115, info, 0x91cbb4, w - pad);
    rect(pad, h - 87, w - pad * 2, 45, 0x202d3d);
    label(pad + 10, h - 73, terminal ? ">" : "+", 0x91cbb4, w - pad);
    const char *p = terminal ? command_display(input) : input;
    unsigned pixels = 0;
    for (const char *q = p; *q;)
        pixels += advance(utf8_next(&q));
    while (*p && pixels > (unsigned)(w - 2 * pad - 60))
        pixels -= advance(utf8_next(&p));
    int x = label(pad + 34, h - 73, p, 0xf0f3f7, w - pad - 12);
    rect(x + 1, h - 71, 2, 14, 0x87dcb8);
    if (*composition) {
        draw_candidates(pad, w, h);
    } else if (shortcut_typing()) {
        label(pad, h - 29, "↑↓ 选择    Tab 补全    Enter 执行    Esc 收起", 0x9ba9bc, w - pad);
    } else
        label(pad, h - 29,
              pinyin_on ? "拼音   1-5 选字   左右翻页   Esc 取消"
                        : "EN    Enter 发送   Esc 停止   PgUp/PgDn 滚动    / 指令",
              0x9ba9bc, w - pad);
}

static void present_tile(bool first_frame, bool cached) {
    for (int row = 0; row < tile_height; row++) {
        const u32 *src = canvas + (size_t)row * tile_width;
        u32 *dst = screen.pixels + (size_t)(tile_y + row) * screen.stride + tile_x;
        int left = 0, right = tile_width;
        if (!first_frame) {
            const u32 *old = cached ? previous + (size_t)row * tile_width : dst;
            while (left < right && src[left] == old[left])
                left++;
            if (left == right)
                continue;
            while (src[right - 1] == old[right - 1])
                right--;
        }
        memcpy(dst + left, src + left, (size_t)(right - left) * sizeof *dst);
    }
}

void app_draw(void) {
    const int w = (int)screen.width, h = (int)screen.height;
    if (!screen.pixels || w <= 0 || h <= 0)
        return;
    bool first_frame = screen.pixels != last_display.pixels || screen.width != last_display.width ||
                       screen.height != last_display.height ||
                       screen.stride != last_display.stride || screen.format != last_display.format;
    bool cached = (size_t)w * h <= FRAME_PIXELS;
    int columns = w < FRAME_PIXELS ? w : FRAME_PIXELS;
    int rows = FRAME_PIXELS / columns;
    for (tile_y = 0; tile_y < h; tile_y += tile_height) {
        tile_height = h - tile_y < rows ? h - tile_y : rows;
        for (tile_x = 0; tile_x < w; tile_x += tile_width) {
            tile_width = w - tile_x < columns ? w - tile_x : columns;
            paint_scene();
            present_tile(first_frame, cached);
        }
    }
    if (cached) {
        u32 *swap = previous;
        previous = canvas;
        canvas = swap;
    }
    last_display = screen;
}
