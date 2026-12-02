#pragma once
#include "extensions.h"

void agent_command_skill(char out[EXT_SKILL_TEXT]);
bool agent_command_start(const char *input, bool automatic, char result[EXT_RESULT]);
bool agent_command_result(char result[EXT_RESULT]);
void agent_command_cancel(void);
void agent_command_worker(void);
bool agent_command_capture(u32 pid, const u8 *data, size_t n);
