#ifndef PAGER_H
#define PAGER_H

#include <stdint.h>

#define PAGE_SIZE 4096

/* Optional page I/O interception hooks (used by TransactionManager in M7) */
typedef int (*PagerReadHook)(void *ctx, uint32_t page_id, uint8_t buffer[PAGE_SIZE]);
typedef int (*PagerWriteHook)(void *ctx, uint32_t page_id, const uint8_t buffer[PAGE_SIZE]);
typedef int (*PagerAllocHook)(void *ctx, uint32_t *new_page_id);

typedef struct {
    int fd;
    uint32_t page_count;

    /* NULL by default; attached by TransactionManager when transactions are enabled */
    void *hook_ctx;
    PagerReadHook read_hook;
    PagerWriteHook write_hook;
    PagerAllocHook alloc_hook;
} Pager;

int pager_open(Pager *p, const char *filename);
void pager_close(Pager *p);
int pager_read(Pager *p, uint32_t page_id, uint8_t buffer[PAGE_SIZE]);
int pager_write(Pager *p, uint32_t page_id, const uint8_t buffer[PAGE_SIZE]);
int pager_alloc(Pager *p, uint32_t *new_page_id);

/* Direct disk I/O bypassing transaction hooks (used by TransactionManager checkpoint/recovery) */
int pager_raw_read(Pager *p, uint32_t page_id, uint8_t buffer[PAGE_SIZE]);
int pager_raw_write(Pager *p, uint32_t page_id, const uint8_t buffer[PAGE_SIZE]);
int pager_sync(Pager *p);

#endif
