#include "halo.h"

typedef struct Block {
    size_t size;
    struct Block *next;
    bool free;
} Block;
static Block *first;
void *heap_calloc(size_t n, size_t size) {
    if (n && size > SIZE_MAX / n)
        return NULL;
    void *p = heap_alloc(n * size);
    if (p)
        memset(p, 0, n * size);
    return p;
}
void *heap_alloc(size_t n) {
    if (!n || n > 0x40000000)
        return NULL;
    n = (n + 15) & ~(size_t)15;
    for (Block *b = first; b; b = b->next)
        if (b->free && b->size >= n) {
            size_t header = (sizeof(Block) + 15) & ~(size_t)15;
            if (b->size >= n + header + 16) {
                Block *split = (Block *)((u8 *)b + header + n);
                *split = (Block){b->size - n - header, b->next, true};
                b->next = split;
                b->size = n;
            }
            b->free = false;
            return (u8 *)b + header;
        }
    return NULL;
}
void heap_free(void *ptr) {
    if (!ptr)
        return;
    size_t header = (sizeof(Block) + 15) & ~(size_t)15;
    ((Block *)((u8 *)ptr - header))->free = true;
    for (Block *b = first; b && b->next;) {
        if (b->free && b->next->free) {
            b->size += header + b->next->size;
            b->next = b->next->next;
        } else
            b = b->next;
    }
}
size_t heap_available(void) {
    size_t n = 0;
    for (Block *b = first; b; b = b->next)
        if (b->free)
            n += b->size;
    return n;
}

void heap_init(void *pool, size_t bytes) {
    first = pool;
    *first = (Block){bytes - ((sizeof(Block) + 15) & ~(size_t)15), NULL, true};
}
