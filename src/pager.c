#define _POSIX_C_SOURCE 200809L
#include "pager.h"
#include "platform.h"
#include <stdio.h>
#include <string.h>

#define FORMAT_VERSION 1
#define MAGIC "TINYDB01"

int pager_open(Pager *p, const char *filename) {
    memset(p, 0, sizeof(*p));
    p->fd = tdb_open_rw(filename);
    p->page_count = 0;
    if (p->fd < 0) return -1;

    tdb_off_t size = tdb_file_size(p->fd);
    if (size < 0) goto fail;

    if (size == 0) {
        uint8_t header[PAGE_SIZE] = {0};
        memcpy(header, MAGIC, 8);
        header[8] = FORMAT_VERSION;
        if (tdb_pwrite(p->fd, header, PAGE_SIZE, 0) != PAGE_SIZE) goto fail;
        p->page_count = 1;
        return 0;
    }

    if (size < PAGE_SIZE || size % PAGE_SIZE != 0) {
        fprintf(stderr, "invalid file size\n");
        goto fail;
    }

    uint8_t header[9];
    if (tdb_pread(p->fd, header, sizeof(header), 0) != (int64_t)sizeof(header) ||
        memcmp(header, MAGIC, 8) != 0 ||
        header[8] != FORMAT_VERSION) {
        fprintf(stderr, "invalid tinydb header\n");
        goto fail;
    }

    p->page_count = (uint32_t)(size / PAGE_SIZE);
    return 0;

fail:
    tdb_close(p->fd);
    p->fd = -1;
    return -1;
}

void pager_close(Pager *p) {
    if (p->fd >= 0) tdb_close(p->fd);
    p->fd = -1;
}

int pager_raw_read(Pager *p, uint32_t page_id, uint8_t buffer[PAGE_SIZE]) {
    if (page_id >= p->page_count) return -1;
    tdb_off_t offset = (tdb_off_t)page_id * PAGE_SIZE;
    if (tdb_pread(p->fd, buffer, PAGE_SIZE, offset) != PAGE_SIZE) return -1;
    return 0;
}

int pager_raw_write(Pager *p, uint32_t page_id, const uint8_t buffer[PAGE_SIZE]) {
    tdb_off_t offset = (tdb_off_t)page_id * PAGE_SIZE;
    if (tdb_pwrite(p->fd, buffer, PAGE_SIZE, offset) != PAGE_SIZE) return -1;
    if (page_id >= p->page_count) {
        p->page_count = page_id + 1;
    }
    return 0;
}

int pager_sync(Pager *p) {
    if (p == NULL || p->fd < 0) return -1;
    return tdb_fsync(p->fd);
}

int pager_read(Pager *p, uint32_t page_id, uint8_t buffer[PAGE_SIZE]) {
    if (p->read_hook != NULL) {
        return p->read_hook(p->hook_ctx, page_id, buffer);
    }
    return pager_raw_read(p, page_id, buffer);
}

int pager_write(Pager *p, uint32_t page_id, const uint8_t buffer[PAGE_SIZE]) {
    if (p->write_hook != NULL) {
        return p->write_hook(p->hook_ctx, page_id, buffer);
    }
    if (page_id >= p->page_count) return -1;
    return pager_raw_write(p, page_id, buffer);
}

int pager_alloc(Pager *p, uint32_t *new_page_id) {
    if (p->alloc_hook != NULL) {
        return p->alloc_hook(p->hook_ctx, new_page_id);
    }
    uint32_t page_id = p->page_count;
    uint8_t new_page[PAGE_SIZE] = {0};

    tdb_off_t offset = (tdb_off_t)page_id * PAGE_SIZE;
    if (tdb_pwrite(p->fd, new_page, PAGE_SIZE, offset) != PAGE_SIZE) return -1;
    p->page_count++;
    *new_page_id = page_id;
    return 0;
}
