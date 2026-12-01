#pragma once
#include "halo.h"

enum { CONTEXT_NOTE_SIZE = 2048, SUMMARY_SIZE = 3072, CONTEXT_BUDGET = 32768 };
bool context_plan(const char *prompt, bool manual);
bool context_is_compacting(void);
void context_delta(const char *delta);
void context_reset_draft(void);
// Success commits the summary. All other outcomes leave the original turns available.
const char *context_finish(bool success);
void context_record(const char *question, const char *answer);
void context_clear(void);
bool context_remember(const char *text);
void context_forget(void);
void context_describe(char *out, size_t cap);
