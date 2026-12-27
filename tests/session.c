/* Interactive test target. All events go through the regular window queue.
 * The driver may inspect a frame, advance, inject an input or exit. */
#include "nh_lab.h"
#include "presentation.h"
#include "sound.h"
#include "win32hle.h"
#include <inttypes.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <SDL.h>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

extern int __real_nh_main(int, char **, const NhPresenter *);
extern void onh_test_audio(uint64_t *, uint64_t *, uint64_t *);
extern void onh_test_levels(unsigned *, uint64_t *);
extern void onh_test_stall(unsigned milliseconds);
extern void onh_test_suspend(unsigned milliseconds);
static NhPresenter base;
static unsigned frame, next = 1;
static uint32_t last_frame, length, last_handle;
static int64_t clip;

/* Observe the compatibility host's kernel-object table on the guest
 * thread. Host operations here are serialized by the machine. These
 * counters do not include the OS process's own file or audio handles. */
extern uint32_t __real_hle_handle_alloc(int, void *);
extern int __real_hle_handle_close(uint32_t);
static uint64_t allocated, released, peak_live, failed_allocations;

uint32_t __wrap_hle_handle_alloc(int type, void *object) {
    uint32_t h = __real_hle_handle_alloc(type, object);
    if (h) {
        ++allocated;
        uint64_t live = allocated - released;
        if (live > peak_live) peak_live = live;
    } else {
        ++failed_allocations;
    }
    return h;
}

int __wrap_hle_handle_close(uint32_t handle) {
    int ok = __real_hle_handle_close(handle);
    if (ok) ++released;
    return ok;
}

static void movie(uint32_t handle, int64_t offset, uint32_t index, uint32_t count,
                  int w, int h, const uint8_t *data) {
    clip = offset; last_frame = index; length = count; last_handle = handle;
    if (base.movie) base.movie(handle, offset, index, count, w, h, data);
}
static void closed(uint32_t handle) {
    if (handle == last_handle) { clip = 0; last_frame = length = last_handle = 0; }
    if (base.closed) base.closed(handle);
}
static void emit(const uint8_t *px, int pitch, int w, int h,
                 const uint32_t *rgb, const uint32_t *pal) {
    if (rgb) w *= 2, h *= 2;
    printf("RGB %d %d\n", w, h);
    for (int y = 0; y < h; ++y) {
        uint8_t row[1280 * 3];
        for (int x = 0; x < w; ++x) {
            uint32_t c = rgb ? rgb[y*w+x] : pal[px[y*pitch+x]];
            row[3*x]   = rgb ? (c >> 16) : c;
            row[3*x+1] = c >> 8;
            row[3*x+2] = rgb ? c : (c >> 16);
        }
        if (fwrite(row, 3, w, stdout) != (size_t)w) _Exit(74);
    }
    fflush(stdout);
}
static void done(int rc) {
    if (base.finish) base.finish();
    fflush(NULL); _Exit(rc);
}
static int frame_ready(const uint8_t *px, int pitch, int w, int h,
                       uint32_t *out, const uint32_t *pal) {
    uint64_t ms, samples, sounds;
    if (w != 640 || h != 480 || pitch < w || !pal || !px || !out) done(74);
    int hd = base.compose && base.compose(px, pitch, w, h, out, pal);
    onh_test_audio(&ms, &samples, &sounds);
    if (++frame < next) return hd;
    printf("FRAME %u %" PRIu64 " %" PRId64 " %u %u %" PRIu64 " %" PRIu64 "\n",
           frame, ms, clip, last_frame, length, samples, sounds);
    fflush(stdout);
    char line[128], op[16], extra;
    while (fgets(line, sizeof line, stdin)) {
        unsigned a = 0, b = 0;
        if (!strchr(line, '\n')) done(64);
        int n = sscanf(line, "%15s %u %u %c", op, &a, &b, &extra);
        if (n == 1 && !strcmp(op, "stop")) done(0);
        if (n == 1 && !strcmp(op, "video")) {
            const OnhPresentation *v = onh_presentation();
            printf("VIDEO %u %u %u %u %u %u %u %u %u %s\n",
                   v->presented, v->movies, v->scenes, v->placements, v->errors,
                   v->reused, v->composites, v->kind, v->movie_frame, *v->resource ? v->resource : "-");
            fflush(stdout);
        } else if (n == 1 && !strcmp(op, "sound")) {
            // In this target the player and mixer are both paused here.
            OnhSoundMeter meter;
            onh_sound_meter(&meter);
            printf("SOUND %u %u %u %u\n", meter.tracks, meter.effects, meter.music, meter.movies);
            for (int i=0; i<2; ++i) {
                const OnhSoundCounts *c = &meter.channels[i];
                printf("%s %" PRIu64 " %" PRIu64 " %" PRIu64 " %" PRIu64 " %" PRIu64
                       " %" PRIu64 " %" PRIu64 "\n", i ? "STREAM" : "BUFFER",
                       c->supplied, c->matched, c->active, c->missed, c->bad, c->mixed, c->changed);
            }
            fflush(stdout);
        } else if (n == 1 && !strcmp(op, "handles")) {
            printf("HANDLES %" PRIu64 " %" PRIu64 " %" PRIu64 " %" PRIu64 "\n",
                   allocated, released, peak_live, failed_allocations);
            fflush(stdout);
        } else if (n == 1 && !strcmp(op, "levels")) {
            unsigned peak;
            uint64_t energy;
            onh_test_levels(&peak, &energy);
            printf("LEVELS %u %" PRIu64 "\n", peak, energy);
            fflush(stdout);
        } else if (n == 1 && (!strcmp(op, "grab") || !strcmp(op, "original"))) {
            emit(px,pitch,w,h,hd && op[0] == 'g' ? out : NULL,pal);
        } else if (n == 2 && !strcmp(op, "stall") && a && a <= 5000) {
            onh_test_stall(a);
        } else if (n == 2 && !strcmp(op, "suspend") && a && a <= 5000) {
            onh_test_suspend(a);
        } else if (n == 2 && !strcmp(op, "step") && a && a <= 1000000 && a <= UINT32_MAX-frame) {
            next = frame + a;
            return hd;
        } else if (n == 3 && a <= 255 && b <= 255 &&
                  (!strcmp(op,"down") || !strcmp(op,"up"))) {
            hle_input_key(op[0] == 'd',a,b);
        } else if (n == 3 && a < 640 && b < 480) {
            if (!strcmp(op,"move")) hle_input_mouse(0x200,a,b);
            else if (!strcmp(op,"press")) hle_input_mouse(0x201,a,b);
            else if (!strcmp(op,"release")) hle_input_mouse(0x202,a,b);
            else done(64);
        } else done(64);
    }
    done(0);
    return 0;
}
int __wrap_nh_main(int argc, char **argv, const NhPresenter *presenter) {
    static NhPresenter callbacks;
#ifdef _WIN32
    /* SDL2 and this executable can use different CRT environments. */
    if (_putenv_s("NH_HEADLESS", "1")) return 64;
#else
    if (setenv("NH_HEADLESS", "1", 1)) return 64;
#endif
    SDL_setenv("SDL_VIDEODRIVER", "dummy", 1);
    SDL_setenv("SDL_AUDIODRIVER", "dummy", 1);
    if (getenv("NH_FRAMES") || getenv("NH_INPUT") || !presenter) return 64;
#ifdef _WIN32
    _setmode(_fileno(stdout), _O_BINARY);
#endif
    base = callbacks = *presenter;
    callbacks.compose = frame_ready;
    callbacks.movie = movie;
    callbacks.closed = closed;
    return __real_nh_main(argc, argv, &callbacks);
}
