#pragma once
#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>
#include <string.h>
#include <stdlib.h>
typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef uint64_t u64;
typedef struct {
    u32 *pixels;
    unsigned width, height, stride, format;
} Display;
extern Display screen;
extern bool bios_boot;
extern volatile u64 ticks;
extern size_t conventional_bytes;
extern u64 entry_tsc, first_frame_ms;
void *heap_alloc(size_t);
void heap_init(void *, size_t);
void *heap_calloc(size_t, size_t);
void heap_free(void *);
size_t heap_available(void);
void platform_start(void *pool, size_t bytes);
void serial(const char *);
int key_poll(void);
int decode_scancode(unsigned code);
unsigned pci_read(unsigned bus, unsigned dev, unsigned fn, unsigned reg);
void pci_write(unsigned bus, unsigned dev, unsigned fn, unsigned reg, unsigned value);
void cpu_idle(void);
void app_start(void);
void app_key(int);
void app_draw(void);
enum { KEY_MODE = 128, KEY_LANG, KEY_UP, KEY_DOWN, KEY_LEFT, KEY_RIGHT, KEY_PGUP, KEY_PGDN, KEY_POWER };
void network_start(void);
void network_poll(void);
const char *network_info(void);
typedef struct {
    bool (*begin)(void);
    void (*poll)(void);
    void (*cancel)(void);
} ModelBackend;
extern const ModelBackend model_backend;
extern char endpoint[320], model_name[120], api_key[260];
extern bool responses;
extern unsigned revision;
void status(const char *);
void reply_delta(const char *);
void reply_restart(void);
typedef enum { REPLY_FAILED, REPLY_COMPLETE, REPLY_RETRIES_EXHAUSTED } ReplyResult;
void reply_end(ReplyResult result, const char *detail);
char *make_request(void);
int json_event(const char *data, bool response_mode, bool tools, char *out, size_t cap);
void append(char *dst, size_t cap, const char *s);
void format_uint(char *dst, size_t cap, u64 n);
unsigned utf8_next(const char **p);
size_t utf8_put(char *out, unsigned code);
enum { INPUT_SIZE = 2048, ANSWER_SIZE = 16384, MAX_MESSAGES = 48 };
