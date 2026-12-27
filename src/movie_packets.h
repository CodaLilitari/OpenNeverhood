/* Original compressed frames in one BLB movie. Included by the private
 * decoder adapter. Movie state and its byte budget live on the game thread. */
#ifndef ONH_MOVIE_PACKETS_H
#define ONH_MOVIE_PACKETS_H

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

/* Provided by the decoder. Its platform-specific read preserves the cursor. */
static int read_exact_at(int fd, int64_t off, void *dst, size_t n);

typedef struct {
    uint8_t *data;
    int64_t start;
    size_t length;
} onh_packets_t;

/* The largest movie on the supported disc is under 28 MiB. Keep a single
 * process-wide limit, even if the game opens several movies at once. */
enum { ONH_PACKET_BUDGET = 32 * 1024 * 1024 };
static size_t onh_packet_bytes;

static void onh_prepare_packets(onh_packets_t *p, int fd, const int64_t *offsets,
                                const uint32_t *sizes, uint32_t count) {
    if (p->data || !count || offsets[0] < 0) return;
    size_t room = ONH_PACKET_BUDGET - onh_packet_bytes;
    size_t total = 0;
    for (uint32_t i = 0; i < count; ++i) {
        size_t n = sizes[i] & ~3u;
        if (n > room - total || offsets[i] < offsets[0] ||
            (uint64_t)(offsets[i] - offsets[0]) != total) return;
        total += n;
    }
    if (!total || offsets[0] > INT64_MAX - (int64_t)total) return;
    uint8_t *data = malloc(total);
    if (!data) return;
    if (!read_exact_at(fd, offsets[0], data, total)) {
        free(data);
        return;
    }
    p->data = data;
    p->start = offsets[0];
    p->length = total;
    onh_packet_bytes += total;
}

/* Keep the decoder's ordinary reads for seeks into unbuffered clips, short
 * reads, oversized clips and allocation failures. Never serve a partial hit. */
static int onh_read_packet(const onh_packets_t *p, int fd, int64_t off, void *dst, size_t n) {
    if (p->data && off >= p->start) {
        uint64_t at = (uint64_t)(off - p->start);
        if (at <= p->length && n <= p->length - (size_t)at) {
            memcpy(dst, p->data + (size_t)at, n);
            return 1;
        }
    }
    return read_exact_at(fd, off, dst, n);
}

static void onh_discard_packets(onh_packets_t *p) {
    onh_packet_bytes -= p->length;
    free(p->data);
    *p = (onh_packets_t){0};
}

#endif
