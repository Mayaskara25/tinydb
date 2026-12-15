#ifndef TINYDB_PLATFORM_H
#define TINYDB_PLATFORM_H

/*
 * Thin portability layer for the file I/O tinydb needs.
 *
 * Files are referred to by a C runtime file descriptor (int) on every
 * platform. On POSIX these map 1:1 onto the system calls. On Windows the
 * descriptor comes from the CRT's _sopen_s(), and positional I/O and syncing go
 * through the underlying HANDLE obtained with _get_osfhandle().
 *
 * All functions return -1 on failure, like their POSIX counterparts.
 */

#include <stddef.h>
#include <stdint.h>
#include <string.h>

typedef int64_t tdb_off_t;

#ifdef _WIN32

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <fcntl.h>
#include <io.h>
#include <share.h>
#include <sys/stat.h>
#include <sys/types.h>

/* Open read/write, create if missing. _O_BINARY is essential: without it the
 * CRT translates \n <-> \r\n and corrupts every page. */
static inline int tdb_open_rw(const char *path) {
    int fd = -1;
    if (_sopen_s(&fd, path, _O_RDWR | _O_CREAT | _O_BINARY, _SH_DENYNO,
                 _S_IREAD | _S_IWRITE) != 0) {
        return -1;
    }
    return fd;
}

static inline int tdb_close(int fd) { return _close(fd); }

static inline HANDLE tdb_handle_(int fd) { return (HANDLE)_get_osfhandle(fd); }

static inline int64_t tdb_pread(int fd, void *buf, size_t len, tdb_off_t offset) {
    HANDLE h = tdb_handle_(fd);
    if (h == INVALID_HANDLE_VALUE || len > 0xFFFFFFFFu) return -1;
    OVERLAPPED ov;
    memset(&ov, 0, sizeof(ov));
    ov.Offset = (DWORD)((uint64_t)offset & 0xFFFFFFFFu);
    ov.OffsetHigh = (DWORD)((uint64_t)offset >> 32);
    DWORD got = 0;
    if (!ReadFile(h, buf, (DWORD)len, &got, &ov)) {
        return GetLastError() == ERROR_HANDLE_EOF ? 0 : -1;
    }
    return (int64_t)got;
}

static inline int64_t tdb_pwrite(int fd, const void *buf, size_t len, tdb_off_t offset) {
    HANDLE h = tdb_handle_(fd);
    if (h == INVALID_HANDLE_VALUE || len > 0xFFFFFFFFu) return -1;
    OVERLAPPED ov;
    memset(&ov, 0, sizeof(ov));
    ov.Offset = (DWORD)((uint64_t)offset & 0xFFFFFFFFu);
    ov.OffsetHigh = (DWORD)((uint64_t)offset >> 32);
    DWORD put = 0;
    if (!WriteFile(h, buf, (DWORD)len, &put, &ov)) return -1;
    return (int64_t)put;
}

static inline int tdb_fsync(int fd) {
    HANDLE h = tdb_handle_(fd);
    if (h == INVALID_HANDLE_VALUE) return -1;
    return FlushFileBuffers(h) ? 0 : -1;
}

static inline int tdb_truncate(int fd, tdb_off_t size) {
    return _chsize_s(fd, size) == 0 ? 0 : -1;
}

static inline tdb_off_t tdb_file_size(int fd) {
    LARGE_INTEGER sz;
    HANDLE h = tdb_handle_(fd);
    if (h == INVALID_HANDLE_VALUE || !GetFileSizeEx(h, &sz)) return -1;
    return (tdb_off_t)sz.QuadPart;
}

static inline double tdb_now_ms(void) {
    LARGE_INTEGER freq, now;
    QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&now);
    return (double)now.QuadPart * 1000.0 / (double)freq.QuadPart;
}

#else /* POSIX */

#include <fcntl.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

static inline int tdb_open_rw(const char *path) {
    return open(path, O_RDWR | O_CREAT, 0644);
}

static inline int tdb_close(int fd) { return close(fd); }

static inline int64_t tdb_pread(int fd, void *buf, size_t len, tdb_off_t offset) {
    return (int64_t)pread(fd, buf, len, (off_t)offset);
}

static inline int64_t tdb_pwrite(int fd, const void *buf, size_t len, tdb_off_t offset) {
    return (int64_t)pwrite(fd, buf, len, (off_t)offset);
}

static inline int tdb_fsync(int fd) { return fsync(fd); }

static inline int tdb_truncate(int fd, tdb_off_t size) {
    return ftruncate(fd, (off_t)size);
}

static inline tdb_off_t tdb_file_size(int fd) {
    struct stat st;
    if (fstat(fd, &st) < 0) return -1;
    return (tdb_off_t)st.st_size;
}

static inline double tdb_now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec * 1000.0 + (double)ts.tv_nsec / 1e6;
}

#endif /* _WIN32 */

#endif /* TINYDB_PLATFORM_H */
