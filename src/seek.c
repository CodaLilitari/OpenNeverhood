#include "seek.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <inttypes.h>

/* A dial or slider can ask for the same frame on every tick. Keep the
 * last position and sparse restart points for dragging backwards. Limit
 * the footprint to one active movie and less than four MiB at 640x480. */
enum { INTERVAL = 8, SLOTS = 12, COLORS = 3 * 256 };
typedef struct {
    uint32_t frame;
    uint8_t *pixels;
    uint8_t palette[COLORS];
} Prefix;

static Prefix cache[SLOTS + 1];
static uint32_t owner;
static size_t bytes;
static uint64_t seeks, reused, skipped;

void onh_close_prefix(uint32_t handle) {
    if (owner != handle) return;
    for (unsigned i = 0; i <= SLOTS; ++i) free(cache[i].pixels);
    memset(cache, 0, sizeof cache);
    bytes = owner = 0;
}

uint32_t onh_restore_prefix(uint32_t handle, uint32_t target, uint8_t *pixels,
                            size_t size, uint8_t *palette) {
    ++seeks;
    if (!handle || owner != handle || bytes != size || !target) return 0;
    const Prefix *best = NULL;
    for (unsigned i = 0; i <= SLOTS; ++i) {
        const Prefix *p = cache + i;
        if (p->frame && p->frame <= target && (!best || p->frame > best->frame)) best = p;
    }
    if (!best) return 0;
    ++reused;
    skipped += best->frame;
    memcpy(pixels, best->pixels, bytes);
    memcpy(palette, best->palette, COLORS);
    return best->frame;
}

void onh_store_prefix(uint32_t handle, uint32_t frame, uint32_t target,
                      const uint8_t *pixels, size_t size, const uint8_t *palette) {
    if (!handle || !frame || !size || size > 640 * 480) return;
    if (frame % INTERVAL && frame != target) return;
    if (owner != handle || bytes != size) {
        onh_close_prefix(owner);
        owner = handle;
        bytes = size;
    }
    Prefix *p = cache + (frame % INTERVAL ? SLOTS : (frame / INTERVAL) % SLOTS);
    if (!p->pixels) p->pixels = malloc(bytes);
    if (!p->pixels) return; /* the full prefix can always be decoded again */
    memcpy(p->pixels, pixels, bytes);
    memcpy(p->palette, palette, COLORS);
    p->frame = frame;
}

void onh_report_seeks(void) {
    fprintf(stderr, "[OpenNeverhood] movie seeks=%" PRIu64 " reused=%" PRIu64
            " skipped deltas=%" PRIu64 "\n", seeks, reused, skipped);
}
