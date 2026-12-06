#define _POSIX_C_SOURCE 200809L
#include "wal.h"
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

/*
 * On-disk layout of <db>-wal:
 *
 *   File Header (16 bytes):
 *     0..3   "WAL1"
 *     4..7   version (uint32_t LE = 1)
 *     8..11  page_size (uint32_t LE = 4096)
 *     12..15 reserved (0)
 *
 *   Followed by a sequence of records:
 *     Record Header (16 bytes):
 *       0      record_type (WAL_REC_PAGE=1 or WAL_REC_COMMIT=2)
 *       1..3   zero padding
 *       4..7   tx_id (uint32_t LE)
 *       8..11  page_id (for PAGE) or final_page_count (for COMMIT)
 *       12..15 checksum (FNV-1a over header bytes 0..11 + optional 4096B payload)
 *
 *     Record Payload:
 *       - If WAL_REC_PAGE:   4096 bytes of page data
 *       - If WAL_REC_COMMIT: 0 bytes
 */

static void write_u32_le(uint8_t *dest, uint32_t value) {
    dest[0] = (uint8_t)(value & 0xFFu);
    dest[1] = (uint8_t)((value >> 8) & 0xFFu);
    dest[2] = (uint8_t)((value >> 16) & 0xFFu);
    dest[3] = (uint8_t)((value >> 24) & 0xFFu);
}

static uint32_t read_u32_le(const uint8_t *src) {
    return (uint32_t)src[0] |
           ((uint32_t)src[1] << 8) |
           ((uint32_t)src[2] << 16) |
           ((uint32_t)src[3] << 24);
}

/* Simple 32-bit FNV-1a checksum to detect partial/corrupt WAL records */
static uint32_t fnv1a_update(uint32_t hash, const uint8_t *data, size_t len) {
    for (size_t i = 0; i < len; i++) {
        hash ^= (uint32_t)data[i];
        hash *= 16777619u;
    }
    return hash;
}

static uint32_t compute_record_checksum(const uint8_t hdr[12],
                                        const uint8_t *payload,
                                        size_t payload_len) {
    uint32_t hash = 2166136261u;
    hash = fnv1a_update(hash, hdr, 12);
    if (payload != NULL && payload_len > 0) {
        hash = fnv1a_update(hash, payload, payload_len);
    }
    return hash;
}

static int write_wal_header(int fd) {
    uint8_t hdr[WAL_HEADER_SIZE] = {0};
    memcpy(hdr, WAL_MAGIC, 4);
    write_u32_le(hdr + 4, WAL_VERSION);
    write_u32_le(hdr + 8, PAGE_SIZE);
    if (pwrite(fd, hdr, WAL_HEADER_SIZE, 0) != WAL_HEADER_SIZE) {
        return -1;
    }
    return 0;
}

int wal_open(Wal *wal, const char *db_path) {
    if (wal == NULL || db_path == NULL) return -1;

    memset(wal, 0, sizeof(*wal));
    snprintf(wal->path, sizeof(wal->path), "%s-wal", db_path);

    wal->fd = open(wal->path, O_RDWR | O_CREAT, 0644);
    if (wal->fd < 0) return -1;

    struct stat st;
    if (fstat(wal->fd, &st) < 0) {
        close(wal->fd);
        wal->fd = -1;
        return -1;
    }

    if (st.st_size == 0) {
        if (write_wal_header(wal->fd) != 0) {
            close(wal->fd);
            wal->fd = -1;
            return -1;
        }
        return 0;
    }

    if (st.st_size < WAL_HEADER_SIZE) {
        /* Truncated header from a crash before first write: reinitialize */
        if (wal_reset(wal) != 0) {
            close(wal->fd);
            wal->fd = -1;
            return -1;
        }
        return 0;
    }

    uint8_t hdr[WAL_HEADER_SIZE];
    if (pread(wal->fd, hdr, WAL_HEADER_SIZE, 0) != WAL_HEADER_SIZE ||
        memcmp(hdr, WAL_MAGIC, 4) != 0 ||
        read_u32_le(hdr + 4) != WAL_VERSION ||
        read_u32_le(hdr + 8) != PAGE_SIZE) {
        close(wal->fd);
        wal->fd = -1;
        return -1;
    }

    return 0;
}

void wal_close(Wal *wal) {
    if (wal != NULL && wal->fd >= 0) {
        close(wal->fd);
        wal->fd = -1;
    }
}

int wal_append_page(Wal *wal, uint32_t tx_id, uint32_t page_id, const uint8_t page[PAGE_SIZE]) {
    if (wal == NULL || wal->fd < 0 || page == NULL) return -1;

    uint8_t rec_hdr[WAL_REC_HEADER_SIZE] = {0};
    rec_hdr[0] = WAL_REC_PAGE;
    write_u32_le(rec_hdr + 4, tx_id);
    write_u32_le(rec_hdr + 8, page_id);

    uint32_t checksum = compute_record_checksum(rec_hdr, page, PAGE_SIZE);
    write_u32_le(rec_hdr + 12, checksum);

    off_t end = lseek(wal->fd, 0, SEEK_END);
    if (end < 0) return -1;

    if (pwrite(wal->fd, rec_hdr, WAL_REC_HEADER_SIZE, end) != WAL_REC_HEADER_SIZE) {
        return -1;
    }
    if (pwrite(wal->fd, page, PAGE_SIZE, end + WAL_REC_HEADER_SIZE) != PAGE_SIZE) {
        return -1;
    }
    return 0;
}

int wal_append_commit(Wal *wal, uint32_t tx_id, uint32_t final_page_count) {
    if (wal == NULL || wal->fd < 0) return -1;

    uint8_t rec_hdr[WAL_REC_HEADER_SIZE] = {0};
    rec_hdr[0] = WAL_REC_COMMIT;
    write_u32_le(rec_hdr + 4, tx_id);
    write_u32_le(rec_hdr + 8, final_page_count);

    uint32_t checksum = compute_record_checksum(rec_hdr, NULL, 0);
    write_u32_le(rec_hdr + 12, checksum);

    off_t end = lseek(wal->fd, 0, SEEK_END);
    if (end < 0) return -1;

    if (pwrite(wal->fd, rec_hdr, WAL_REC_HEADER_SIZE, end) != WAL_REC_HEADER_SIZE) {
        return -1;
    }
    return wal_sync(wal);
}

int wal_sync(Wal *wal) {
    if (wal == NULL || wal->fd < 0) return -1;
    return fsync(wal->fd);
}

int wal_reset(Wal *wal) {
    if (wal == NULL || wal->fd < 0) return -1;
    if (ftruncate(wal->fd, 0) != 0) return -1;
    if (write_wal_header(wal->fd) != 0) return -1;
    return wal_sync(wal);
}

/* Buffered page frame read during WAL recovery */
typedef struct {
    uint32_t tx_id;
    uint32_t page_id;
    uint8_t data[PAGE_SIZE];
} PendingFrame;

int wal_recover(Wal *wal, Pager *pager, int *out_recovered_tx) {
    if (wal == NULL || wal->fd < 0 || pager == NULL) return -1;
    if (out_recovered_tx != NULL) *out_recovered_tx = 0;

    struct stat st;
    if (fstat(wal->fd, &st) < 0) return -1;
    if (st.st_size <= WAL_HEADER_SIZE) {
        return 0; /* Empty WAL, nothing to recover */
    }

    /* Dynamically grow a list of pending frames until we see a matching COMMIT */
    PendingFrame *frames = NULL;
    size_t frame_count = 0;
    size_t frame_cap = 0;
    int recovered_tx = 0;

    off_t offset = WAL_HEADER_SIZE;
    while (offset + WAL_REC_HEADER_SIZE <= st.st_size) {
        uint8_t rec_hdr[WAL_REC_HEADER_SIZE];
        if (pread(wal->fd, rec_hdr, WAL_REC_HEADER_SIZE, offset) != WAL_REC_HEADER_SIZE) {
            break;
        }

        uint8_t rec_type = rec_hdr[0];
        uint32_t tx_id = read_u32_le(rec_hdr + 4);
        uint32_t arg = read_u32_le(rec_hdr + 8);
        uint32_t stored_crc = read_u32_le(rec_hdr + 12);

        if (rec_type == WAL_REC_PAGE) {
            if (offset + WAL_REC_HEADER_SIZE + PAGE_SIZE > st.st_size) {
                break; /* Torn/incomplete page write at tail -> stop */
            }

            if (frame_count == frame_cap) {
                size_t new_cap = (frame_cap == 0) ? 16 : frame_cap * 2;
                PendingFrame *grown = realloc(frames, new_cap * sizeof(PendingFrame));
                if (grown == NULL) {
                    free(frames);
                    return -1;
                }
                frames = grown;
                frame_cap = new_cap;
            }

            PendingFrame *f = &frames[frame_count];
            f->tx_id = tx_id;
            f->page_id = arg;
            if (pread(wal->fd, f->data, PAGE_SIZE, offset + WAL_REC_HEADER_SIZE) != PAGE_SIZE) {
                break;
            }

            uint32_t expected_crc = compute_record_checksum(rec_hdr, f->data, PAGE_SIZE);
            if (expected_crc != stored_crc) {
                break; /* Corrupt record -> stop replay here */
            }

            frame_count++;
            offset += WAL_REC_HEADER_SIZE + PAGE_SIZE;
        } else if (rec_type == WAL_REC_COMMIT) {
            uint32_t expected_crc = compute_record_checksum(rec_hdr, NULL, 0);
            if (expected_crc != stored_crc) {
                break;
            }

            /* Replay all frames belonging to this committed tx_id */
            for (size_t i = 0; i < frame_count; i++) {
                if (frames[i].tx_id == tx_id) {
                    if (pager_raw_write(pager, frames[i].page_id, frames[i].data) != 0) {
                        free(frames);
                        return -1;
                    }
                }
            }
            if (arg > pager->page_count) {
                pager->page_count = arg;
            }

            recovered_tx++;
            frame_count = 0; /* Ready for any subsequent transaction in the WAL */
            offset += WAL_REC_HEADER_SIZE;
        } else {
            break; /* Unknown record type */
        }
    }

    free(frames);

    if (recovered_tx > 0) {
        if (pager_sync(pager) != 0) {
            return -1;
        }
    }

    /* Checkpoint complete (and any uncommitted tail frames discarded): reset WAL */
    if (wal_reset(wal) != 0) {
        return -1;
    }

    if (out_recovered_tx != NULL) {
        *out_recovered_tx = recovered_tx;
    }
    return 0;
}
