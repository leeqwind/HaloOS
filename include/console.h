#pragma once
#include "halo.h"

enum { CONSOLE_LINES = 32, CONSOLE_LINE_SIZE = 256 };
extern char console_lines[CONSOLE_LINES][CONSOLE_LINE_SIZE];
extern unsigned console_count;
// Before the first command, a restored profile can skip the setup guide.
typedef enum { SETUP_AUTO, SETUP_OPEN, SETUP_CLOSED } SetupGuide;
extern SetupGuide console_setup;
void console_line(const char *s);
void console_delta(const char *s);
void console_finish_reply(void);
void console_discard_reply(void);
void console_clear(void);

#include "../sdk/halo.h"
extern HaloFrame tty_frame;
extern unsigned tty_owner;
bool cancel_foreground(void);
void tty_input(unsigned key);
