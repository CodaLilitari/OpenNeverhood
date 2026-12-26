/* Owner-local game saves. A single mid-game slot can occupy several
 * kilobytes of hexadecimal text. Never register a partial record. */
#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#endif
#include "savefile.h"
#include <errno.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <io.h>
#include <sys/stat.h>
#else
#include <unistd.h>
#endif

static int digit(unsigned char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static int record(char *s, OnhRecord accept, void *context) {
    char *eq = strchr(s, '=');
    if (!eq) return 0;
    *eq++ = 0;
    char *name = strrchr(s, '\\');
    if (!name || name == s) return 0;
    *name++ = 0;
    if (strlen(name) >= 128 || strlen(s) >= 1024) return 0;
    for (char *key = s; *key; ) {
        size_t len = strcspn(key, "\\");
        if (!len || len >= 128) return 0;
        key += len;
        if (*key) ++key;
    }
    if (!strncmp(eq, "hex:", 4)) {
        char *data = eq + 4;
        size_t n = strlen(data);
        if (n % 2) return 0;
        for (size_t i = 0; i < n; i += 2) {
            int hi = digit(data[i]), lo = digit(data[i+1]);
            if (hi < 0 || lo < 0) return 0;
            data[i/2] = (char)(hi * 16 + lo);
        }
        return accept(s, name, 3, data, (uint32_t)(n/2), context);
    }
    if (!strncmp(eq, "sz:", 3))
        return accept(s, name, 1, eq + 3, (uint32_t)strlen(eq + 3) + 1, context);
    if (!strncmp(eq, "dword:", 6)) {
        char *end = NULL;
        errno = 0;
        unsigned long v = strtoul(eq + 6, &end, 0);
        if (end == eq + 6 || *end || errno || v > UINT32_MAX || eq[6] == '-') return 0;
        uint32_t value = (uint32_t)v;
        return accept(s, name, 4, &value, 4, context);
    }
    return 0;
}

int onh_load_saves(const char *file, OnhRecord accept, void *context) {
    FILE *f = fopen(file, "rb");
    if (!f) return errno == ENOENT;
    /* Read before invoking the callbacks. PCRecomp prepends keys, so
     * replay the records in reverse to keep the visible slot order. */
    int ok = 0;
    if (fseek(f, 0, SEEK_END)) goto done;
    long size = ftell(f);
    if (size < 0 || size > 64 * 1024 * 1024 || fseek(f, 0, SEEK_SET)) goto done;
    char *data = (char *)malloc((size_t)size + 1);
    if (!data) goto done;
    if (fread(data, 1, (size_t)size, f) == (size_t)size && fgetc(f) == EOF &&
        !ferror(f) && !memchr(data, 0, (size_t)size)) {
        data[size] = 0;
        ok = 1;
        char *p = data + size;
        while (p > data) {
            while (p > data && (p[-1] == '\n' || p[-1] == '\r')) *--p = 0;
            if (p == data) break;
            while (p > data && p[-1] != '\n' && p[-1] != '\r') --p;
            if (!record(p, accept, context)) ok = 0;
        }
    }
    free(data);
done:
    if (fclose(f)) ok = 0;
    return ok;
}

/* Create a unique sibling and replace the destination only after the
 * entire write has succeeded. No existing temp file is ever truncated. */
int onh_replace_saves(const char *file, OnhWrite write_all, void *context) {
    size_t size = strlen(file) + 48;
    char *tmp = (char *)malloc(size);
    if (!tmp) return 0;
    int ok = 0;
#ifdef _WIN32
    int fd = -1;
    for (unsigned i = 0; i < 100; ++i) {
        snprintf(tmp, size, "%s.%lu.%u.tmp", file, (unsigned long)GetCurrentProcessId(), i);
        fd = _open(tmp, _O_CREAT | _O_EXCL | _O_BINARY | _O_WRONLY, _S_IREAD | _S_IWRITE);
        if (fd >= 0 || errno != EEXIST) break;
    }
    if (fd < 0) goto done;
    FILE *out = _fdopen(fd, "wb");
    if (!out) _close(fd);
#else
    snprintf(tmp, size, "%s.XXXXXX", file);
    int fd = mkstemp(tmp);
    if (fd < 0) goto done;
    FILE *out = fdopen(fd, "wb");
    if (!out) close(fd);
#endif
    if (out) {
        ok = write_all(out, context) && !ferror(out) && !fflush(out);
#ifdef _WIN32
        if (ok && _commit(fd)) ok = 0;
#else
        if (ok && fsync(fd)) ok = 0;
#endif
        if (fclose(out)) ok = 0;
#ifdef _WIN32
        if (ok) ok = MoveFileExA(tmp, file, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
#else
        if (ok) ok = rename(tmp, file) == 0;
#endif
    }
    if (!ok) remove(tmp);
done:
    free(tmp);
    return ok;
}
