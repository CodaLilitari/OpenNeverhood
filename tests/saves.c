#include "savefile.h"
#include <stdio.h>
#include <string.h>
#ifdef _WIN32
#include <direct.h>
#include <process.h>
#define create_dir(d) _mkdir(d)
#define drop_dir(d) _rmdir(d)
#define getpid _getpid
#else
#include <sys/stat.h>
#include <unistd.h>
#define create_dir(d) mkdir(d, 0700)
#define drop_dir(d) rmdir(d)
#endif

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "line %d failed: %s\n", __LINE__, #x); return 1; } } while (0)

static int fixture(FILE *out, void *ctx) {
    (void)ctx;
    fputs("HKEY_LOCAL_MACHINE\\Example\\late\\late=hex:", out);
    for (unsigned i = 0; i < 65537; ++i) fprintf(out, "%02X", i % 256);
    fputs("\r\nHKCU\\Example\\string=sz:text=one\nHKCU\\Example\\number=dword:0xb1", out);
    return !ferror(out);
}

static int inspect(const char *key, const char *name, unsigned type,
                   const void *bytes, uint32_t size, void *ctx) {
    unsigned *seen = ctx;
    switch ((*seen)++) {
    case 0:
        return type == 4 && size == 4 && !strcmp(name, "number") &&
               *(const uint32_t *)bytes == 177;
    case 1:
        return type == 1 && size == 9 && !strcmp(name, "string") &&
               !strcmp(bytes, "text=one");
    case 2:
        if (type != 3 || size != 65537 || strcmp(key, "HKEY_LOCAL_MACHINE\\Example\\late")
            || strcmp(name, "late")) return 0;
        for (unsigned i = 0; i < size; ++i)
            if (((const unsigned char *)bytes)[i] != i % 256) return 0;
        return 1;
    default: return 0;
    }
}

static int partial(FILE *out, void *ctx) {
    fputs("HKCU\\Example\\broken=hex:", out);
    fputs(ctx ? (const char *)ctx : "00", out);
    return ctx != NULL;
}

int main(void) {
    char dir[64], path[96];
    snprintf(dir, sizeof dir, "slots-%lu", (unsigned long)getpid());
    CHECK(create_dir(dir) == 0);
    snprintf(path, sizeof path, "%s/slots.ini", dir);
    unsigned seen = 0;
    CHECK(onh_load_saves(path, inspect, &seen) && !seen);
    CHECK(onh_replace_saves(path, fixture, NULL));
    CHECK(!onh_replace_saves(path, partial, NULL));
    CHECK(onh_load_saves(path, inspect, &seen) && seen == 3);
    seen = 0;
    CHECK(onh_replace_saves(path, partial, "001"));
    CHECK(!onh_load_saves(path, inspect, &seen) && !seen);
    CHECK(onh_replace_saves(path, partial, "00gg"));
    CHECK(!onh_load_saves(path, inspect, &seen) && !seen);
    CHECK(remove(path) == 0 && drop_dir(dir) == 0);
    return 0;
}
