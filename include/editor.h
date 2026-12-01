#pragma once
#include "halo.h"
#include "../sdk/halo.h"

enum { EDIT_LIMIT = 65536 };
typedef enum { EDIT_NORMAL, EDIT_INSERT, EDIT_COMMAND } EditMode;
typedef struct {
    bool active, dirty, saving, quit_after_save, crlf;
    char prefix;
    EditMode mode;
    char path[HALO_PATH], text[EDIT_LIMIT + 1], command[24], notice[128];
    unsigned length, cursor, top, left;
} Editor;
extern Editor editor;
void editor_key(int key);
void editor_insert(unsigned code);
void editor_reset_undo(void);
void editor_mark_written(void);
unsigned editor_line_start(unsigned pos);
unsigned editor_line_end(unsigned pos);
unsigned editor_next(unsigned pos);
unsigned editor_cell_width(unsigned code, unsigned column);
void editor_viewport(unsigned rows, unsigned columns, unsigned *first, unsigned *row,
                     unsigned *column);
