#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "session.h"
#include "console.h"
#include "editor.h"

extern const u8 font_bits[];
static bool gutter_digit(int x, int y, char digit) {
    const u8 *bits = font_bits + (unsigned)digit * 32;
    u32 bg = screen.pixels[(size_t)y * screen.stride]; // Unpainted left margin.
    for (int row = 0; row < 16; row++)
        for (int col = 0; col < 8; col++) {
            bool painted = screen.pixels[(size_t)(y + row) * screen.stride + x + col] != bg;
            if (painted != !!(bits[2 * row] & (128u >> col)))
                return false;
        }
    return true;
}

// Check writes, not just the final screenshot: clearing and restoring a page still dirties it.
static bool writes_in_rows(unsigned first, unsigned end) {
    void *pages[1024];
    ULONG_PTR count = sizeof pages / sizeof pages[0];
    DWORD granularity;
    size_t pitch = screen.stride * sizeof(u32);
    uintptr_t base = (uintptr_t)screen.pixels;
    if (GetWriteWatch(WRITE_WATCH_FLAG_RESET, screen.pixels, pitch * screen.height, pages, &count,
                      &granularity))
        return false;
    if (first == end)
        return count == 0;
    for (ULONG_PTR i = 0; i < count; i++) {
        uintptr_t page = (uintptr_t)pages[i];
        if (page >= base + end * pitch || page + granularity <= base + first * pitch)
            return false;
    }
    return count != 0;
}

static bool key_updates(int key, unsigned first, unsigned end) {
    app_key(key);
    app_draw();
    return writes_in_rows(first, end);
}

static int check_mode(unsigned w, unsigned h, unsigned pitch, unsigned format, u32 *sample) {
    size_t bytes = (size_t)pitch * h * sizeof(u32);
    u32 *pixels =
        VirtualAlloc(NULL, bytes, MEM_RESERVE | MEM_COMMIT | MEM_WRITE_WATCH, PAGE_READWRITE);
    if (!pixels)
        return __LINE__;
    Display original = screen;
    screen = (Display){pixels, w, h, pitch, format};
    memset(pixels, 0x5a, bytes);
    app_draw();
    int error = 0;
#define CHECK_DRAW(expr)                                                                           \
    do {                                                                                           \
        if (!(expr)) {                                                                             \
            error = __LINE__;                                                                      \
            goto done;                                                                             \
        }                                                                                          \
    } while (0)
    CHECK_DRAW(!ResetWriteWatch(pixels, bytes));
    CHECK_DRAW(key_updates('m', h - 73, h - 57));
    // The large mode places the text across two rendering tiles. Compare every glyph pixel.
    for (unsigned y = 0; y < 16; y++) {
        const u32 *row = pixels + (size_t)(h - 73 + y) * pitch + 62;
        for (unsigned x = 0; x < 8; x++) {
            u32 color = row[x];
            if (format)
                sample[y * 8 + x] = color;
            else
                CHECK_DRAW(sample[y * 8 + x] ==
                           ((color >> 16) | (color & 0xff00) | ((color & 255) << 16)));
        }
    }
    CHECK_DRAW(key_updates('e', h - 73, h - 57));
    CHECK_DRAW(key_updates(8, h - 73, h - 57));
    CHECK_DRAW(key_updates(8, h - 73, h - 57));
    CHECK_DRAW(key_updates(KEY_LANG, h - 29, h - 13));
    CHECK_DRAW(key_updates('n', h - 29, h - 13));
    CHECK_DRAW(key_updates('i', h - 29, h - 13));
    CHECK_DRAW(key_updates(' ', h - 73, h - 13));
    CHECK_DRAW(key_updates(8, h - 73, h - 57));
    CHECK_DRAW(key_updates(KEY_LANG, h - 29, h - 13));
    app_draw();
    CHECK_DRAW(writes_in_rows(0, 0));
    editor.active = true;
    strcpy(editor.path, "/data/test.txt");
    for (int i = 0; i < 50; i++)
        memcpy(editor.text + 2 * i, "a\n", 2);
    editor.length = 100;
    app_draw();
    CHECK_DRAW(gutter_digit(68, 67, '1') && gutter_digit(68, 87, '2'));
    app_key('G');
    app_draw();
    unsigned rows = (h - 155) / 20 + 1;
    int last_y = 67 + 20 * (int)(rows - 1);
    CHECK_DRAW(editor.top + rows == 51 && gutter_digit(60, last_y, '5') &&
               gutter_digit(68, last_y, '1'));
    app_key('i');
    for (unsigned i = 0; i < w / 8 + 5; i++)
        app_key('m');
    app_draw();
    CHECK_DRAW(editor.left > 0);
    app_key(27);
    app_key('g');
    app_key('g');
    app_draw();
    CHECK_DRAW(!editor.left && !editor.top && gutter_digit(68, 67, '1'));
    memset(&editor, 0, sizeof editor);
    editor_reset_undo();
    for (unsigned y = 0; y < h; y++)
        for (unsigned x = w; x < pitch; x++)
            CHECK_DRAW(pixels[(size_t)y * pitch + x] == 0x5a5a5a5a);
done:
    screen = original;
    VirtualFree(pixels, 0, MEM_RELEASE);
    return error;
}

__declspec(dllexport) int host_display_test(void) {
    u32 sample[16 * 8];
    app_key(KEY_MODE);
    console_line("HaloOS console");
    int error = check_mode(1024, 768, 1024, 1, sample);
    if (!error)
        error = check_mode(1280, 684, 1296, 0, sample);
    console_clear();
    app_key(KEY_MODE);
    return error;
}
