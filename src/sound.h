#pragma once
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct OnhSound OnhSound;

/* Use the original DirectSound and Smacker frame numbers everywhere.
 * The player opens one immutable map before starting the mixer. */
int onh_sound_open(const char *path);
void onh_sound_close(void);
OnhSound *onh_sound_create(uint32_t capacity, int rate, int channels, int bits, int movie);
void onh_sound_free(OnhSound *buffer);
void onh_sound_select_movie(OnhSound *buffer, uint32_t id);
void onh_sound_invalidate(OnhSound *buffer, uint32_t first, uint32_t frames);
void onh_sound_write(OnhSound *buffer, uint32_t first, const int16_t *pcm, uint32_t frames);
OnhSound *onh_sound_prepare(const OnhSound *buffer, const int16_t *pcm, uint32_t frames);
void onh_sound_publish(OnhSound *buffer, uint32_t first, uint32_t frames, const OnhSound *prepared);
uint64_t onh_sound_mixed(void);
void onh_sound_guard(float *stereo, int frames, float master, float *gain);
int16_t onh_sound_sample(OnhSound *buffer, uint32_t frame, double fraction, int16_t fallback);
typedef struct {
    uint64_t supplied, matched, active, missed, bad, mixed, changed;
} OnhSoundCounts;
typedef struct {
    uint32_t tracks, effects, music, movies;
    OnhSoundCounts channels[2];
} OnhSoundMeter;
void onh_sound_meter(OnhSoundMeter *out);
void onh_sound_report(void);

#ifdef __cplusplus
}
#endif
