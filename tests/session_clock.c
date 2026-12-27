/* Accelerated presentation tests only. The real player never links this file.
 * Use one synthetic monotonic clock for game timers, decoder waits and the
 * mixer. Pump audio synchronously so a stopped test cannot drain the buffers.
 * This is a scheduling model, not a test of wall time or physical devices. */
#include <SDL.h>
#include <stdlib.h>
#include <time.h>
#include <unistd.h>

static uint64_t now = 1000000000000ULL;
static uint64_t last_mix, suspended_until;
static SDL_AudioSpec mixer;
static int active;
static uint64_t mixed, audible;
static uint64_t energy;
static unsigned peak;

void onh_test_levels(unsigned *maximum, uint64_t *sum_squares) {
    *maximum = peak;
    *sum_squares = energy;
    peak = 0;
    energy = 0;
}

/* Reading the movie position is an observation. Only the underlying
 * timer polls and explicit waits should advance this test clock. */
uint64_t __wrap_onh_movie_sample_ns(void) { return now; }

int __real_clock_gettime(clockid_t, struct timespec *);
int __wrap_clock_gettime(clockid_t id, struct timespec *ts) {
    if (id != CLOCK_MONOTONIC) return __real_clock_gettime(id, ts);
    now += 100000; /* progress even in loops polling the timer */
    ts->tv_sec = (time_t)(now / 1000000000);
    ts->tv_nsec = (long)(now % 1000000000);
    return 0;
}
int __wrap_usleep(useconds_t micros) {
    now += (uint64_t)micros * 1000;
    return 0;
}
int __wrap_nanosleep(const struct timespec *req, struct timespec *remaining) {
    now += (uint64_t)req->tv_sec * 1000000000 + req->tv_nsec;
    if (remaining) remaining->tv_nsec = remaining->tv_sec = 0;
    return 0;
}
#ifdef _WIN32
/* MinGW's 64-bit time import names vary with the installed runtime. */
int __wrap_clock_gettime64(clockid_t id, struct timespec *ts) {
    return __wrap_clock_gettime(id, ts);
}
int __wrap_nanosleep64(const struct timespec *req, struct timespec *remaining) {
    return __wrap_nanosleep(req, remaining);
}
#endif
Uint64 __wrap_SDL_GetPerformanceCounter(void) { return now; }
Uint64 __wrap_SDL_GetPerformanceFrequency(void) { return 1000000000; }

SDL_AudioDeviceID __wrap_SDL_OpenAudioDevice(const char *name, int capture,
                const SDL_AudioSpec *want, SDL_AudioSpec *have, int changes) {
    (void)name; (void)changes;
    if (capture || !want || !want->callback || want->channels != 2 ||
        want->format != AUDIO_S16SYS || want->freq != 44100 || want->samples != 1024) return 0;
    mixer = *want;
    mixer.size = mixer.samples * 4;
    if (have) *have = mixer;
    return 2;
}
void __wrap_SDL_PauseAudioDevice(SDL_AudioDeviceID id, int paused) {
    if (id == 2) { active = !paused; last_mix = now; }
}
void onh_test_audio(uint64_t *millis, uint64_t *frames, uint64_t *nonzero) {
    if (active && last_mix < suspended_until)
        last_mix = now < suspended_until ? now : suspended_until;
    if (active) {
        int16_t pcm[2048];
        const uint64_t step = (uint64_t)mixer.samples * 1000000000 / mixer.freq;
        while (now - last_mix >= step) {
            last_mix += step;
            mixer.callback(mixer.userdata, (Uint8 *)pcm, (int)sizeof pcm);
            mixed += mixer.samples;
            for (int i = 0; i < 2048; ++i) {
                unsigned level = (unsigned)abs((int)pcm[i]);
                energy += (uint64_t)level * level;
                if (level > peak) peak = level;
            }
            for (int i = 0; i < 2048; i += 2) audible += pcm[i] != 0 || pcm[i + 1] != 0;
        }
    }
    *millis = now / 1000000;
    *frames = mixed;
    *nonzero = audible;
}

/* Simulate the opposite case, a device which misses callbacks temporarily. */
void onh_test_suspend(unsigned milliseconds) {
    suspended_until = now + (uint64_t)milliseconds * 1000000;
}

/* Simulate work in the foreground while the audio device keeps playing. */
void onh_test_stall(unsigned milliseconds) {
    uint64_t ms, frames, nonzero;
    now += (uint64_t)milliseconds * 1000000;
    onh_test_audio(&ms, &frames, &nonzero);
}
