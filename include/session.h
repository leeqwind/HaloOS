#pragma once
#include "halo.h"
typedef struct {
    bool assistant, complete;
    char text[ANSWER_SIZE];
} Message;
extern Message history[];
extern unsigned message_count;
extern bool busy, terminal, pinyin_on;
extern char input[INPUT_SIZE], composition[16], info[320];
extern unsigned candidate_page, scroll_rows;
const char *candidate_list(void);
bool command(const char *);
const char *command_display(const char *s);
typedef struct {
    const char *name, *argument, *description, *detail;
} Shortcut;
bool shortcut_typing(void);
const Shortcut *shortcut_option(unsigned index);
const Shortcut *shortcut_at(unsigned index);
extern unsigned shortcut_index, panel_scroll;
const char *session_panel(void);

int session_request(unsigned action, const char *args);
