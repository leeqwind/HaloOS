#pragma once
#include "halo.h"

typedef enum { EXT_SKILL, EXT_TOOL } ExtensionKind;
typedef enum { EXT_CALL_INVALID, EXT_CALL_READY, EXT_CALL_PENDING } ExtensionCall;
enum {
    EXT_NAME = 48,
    EXT_DESCRIPTION = 240,
    EXT_SKILL_TEXT = 4096,
    EXT_INPUT = 1024,
    EXT_RESULT = 4096,
    EXT_ARGUMENTS = 4096,
    EXT_REASONING = 65536
};
typedef struct {
    char name[EXT_NAME], description[EXT_DESCRIPTION];
    bool takes_input;
} AgentTool;
typedef struct {
    char id[128], name[EXT_NAME], arguments[EXT_ARGUMENTS], reasoning[EXT_REASONING];
} ToolCall;
typedef struct {
    ToolCall call;
    char result[EXT_RESULT];
    char assistant_text[ANSWER_SIZE];
} ToolExchange;

bool extensions_request(ExtensionKind kind, const char *args);
void extensions_worker(void);
bool extensions_pending(void);
void extensions_clear(void);
const char *extensions_panel(void);
const char *extensions_skill(void);
const AgentTool *extensions_tool(void);
bool extensions_execute(const ToolCall *call, char result[EXT_RESULT]);
const ToolExchange *extensions_exchange(void);
ExtensionCall extensions_record_exchange(const ToolCall *call, const char *assistant_text);
bool extensions_complete_exchange(void);
void extensions_clear_exchange(void);

void json_tool_reset(void);
const ToolCall *json_tool_call(void);
bool json_tool_input(const char *arguments, bool takes_input, char out[EXT_INPUT]);
