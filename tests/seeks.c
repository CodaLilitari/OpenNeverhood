#include "seek.h"
#include <stdio.h>
#include <string.h>
#define CHECK(expr) do { if (!(expr)) { \
    fprintf(stderr, "failed on line %d: %s\n", __LINE__, #expr); return 1; \
} } while (0)
int main(void) {
    uint8_t pixels[173], pal[768];
    CHECK(!onh_restore_prefix(7, 0, pixels, sizeof pixels, pal));
    for (unsigned i = 1; i <= 66; ++i) {
        memset(pixels, i, sizeof pixels);
        memset(pal, i / 2, sizeof pal);
        onh_store_prefix(7, i, 66, pixels, sizeof pixels, pal);
    }
    memset(pixels, 0, sizeof pixels);
    memset(pal, 0, sizeof pal);
    CHECK(!onh_restore_prefix(8, 66, pixels, sizeof pixels, pal));
    CHECK(!onh_restore_prefix(7, 66, pixels, 17, pal));
    CHECK(!onh_restore_prefix(7, 7, pixels, sizeof pixels, pal));
    CHECK(pixels[172] == 0 && pal[767] == 0);
    CHECK(onh_restore_prefix(7, 66, pixels, sizeof pixels, pal) == 66);
    CHECK(pixels[172] == 66 && pal[767] == 33);
    CHECK(onh_restore_prefix(7, 79, pixels, sizeof pixels, pal) == 66);
    CHECK(onh_restore_prefix(7, 65, pixels, sizeof pixels, pal) == 64);
    CHECK(pixels[0] == 64 && pal[0] == 32);
    onh_close_prefix(8);
    CHECK(onh_restore_prefix(7, 23, pixels, sizeof pixels, pal) == 16);
    onh_close_prefix(7);
    CHECK(!onh_restore_prefix(7, 66, pixels, sizeof pixels, pal));
    onh_store_prefix(5, 8, 8, pixels, sizeof pixels, pal);
    onh_store_prefix(6, 9, 9, pixels, sizeof pixels, pal);
    CHECK(!onh_restore_prefix(5, 8, pixels, sizeof pixels, pal));
    CHECK(onh_restore_prefix(6, 9, pixels, sizeof pixels, pal) == 9);
    onh_close_prefix(6);
    return 0;
}
