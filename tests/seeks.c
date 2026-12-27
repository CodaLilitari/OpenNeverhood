#include "seek.h"
#include <stdio.h>
#include <string.h>
#define CHECK(expr) do { if (!(expr)) { \
    fprintf(stderr, "failed on line %d: %s\n", __LINE__, #expr); return 1; \
} } while (0)
/* A small stand-in for the decoder's positional read. Count every call,
 * including a failed attempt to preload a complete run of packets. */
static int reads, reject_bulk;
static uint8_t bank[96];

static int read_exact_at(int fd, int64_t offset, void *dst, size_t n) {
    ++reads;
    if (fd != 7 || offset < 0 || (uint64_t)offset > sizeof bank ||
        n > sizeof bank - (size_t)offset || (reject_bulk && n > 16))
        return 0;
    memcpy(dst, bank + offset, n);
    return 1;
}

#include "movie_packets.h"

static int packets(void) {
    /* Low bits are flags. The palette may read one byte of a frame first. */
    const int64_t offsets[] = { 12, 20, 20, 36 };
    const uint32_t lengths[] = { 9, 0, 18, 15 };
    uint8_t dst[16];
    onh_packets_t one = {0}, two = {0};
    for (unsigned i = 0; i < sizeof bank; ++i) bank[i] = (uint8_t)(i ^ 93);
    onh_prepare_packets(&one, 7, offsets, lengths, 4);
    CHECK(reads == 1 && one.length == 36 && onh_packet_bytes == 36);
    CHECK(onh_read_packet(&one, 7, 20, dst, 1) && dst[0] == bank[20]);
    CHECK(onh_read_packet(&one, 7, 36, dst, 12) && !memcmp(dst, bank + 36, 12));
    CHECK(onh_read_packet(&one, 7, 20, dst, 16) && !memcmp(dst, bank + 20, 16));
    CHECK(onh_read_packet(&one, 7, 12, dst, 8) && !memcmp(dst, bank + 12, 8));
    CHECK(reads == 1);
    CHECK(onh_read_packet(&one, 7, 8, dst, 8) && !memcmp(dst, bank + 8, 8));
    CHECK(onh_read_packet(&one, 7, 44, dst, 8) && !memcmp(dst, bank + 44, 8));
    CHECK(!onh_read_packet(&one, 7, 91, dst, 8) && reads == 4);

    /* The budget is shared. A failed bulk read keeps individual reads usable. */
    const int64_t base = 0;
    const uint32_t limit = ONH_PACKET_BUDGET;
    onh_prepare_packets(&two, 7, &base, &limit, 1);
    CHECK(reads == 4 && !two.data);
    reject_bulk = 1;
    onh_prepare_packets(&two, 7, offsets, lengths, 4);
    CHECK(reads == 5 && !two.data && onh_packet_bytes == 36);
    CHECK(onh_read_packet(&two, 7, 20, dst, 16) && !memcmp(dst, bank + 20, 16));
    CHECK(reads == 6);
    reject_bulk = 0;
    onh_prepare_packets(&two, 7, offsets, lengths, 4);
    CHECK(reads == 7 && onh_packet_bytes == 72);
    onh_discard_packets(&one);
    CHECK(onh_packet_bytes == 36 && !one.data && !one.length);
    CHECK(onh_read_packet(&one, 7, 12, dst, 8) && reads == 8);
    CHECK(onh_read_packet(&two, 7, 12, dst, 8) && reads == 8);
    onh_discard_packets(&two);
    onh_discard_packets(&one);
    const int64_t discontinuous[] = { 12, 21 };
    onh_prepare_packets(&one, 7, discontinuous, lengths, 2);
    onh_prepare_packets(&one, 7, offsets, lengths, 0);
    CHECK(reads == 8 && !one.data && !onh_packet_bytes);
    return 0;
}

int main(void) {
    CHECK(!packets());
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
