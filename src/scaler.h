#pragma once
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif
typedef struct OnhScale OnhScale;
struct SDL_Renderer;
struct SDL_Rect;

/* Filter the final 32-bit frame, never the guest's paletted back buffer.
 * Zero asks the caller to use the regular renderer. */
int onh_scale_draw(OnhScale **state, struct SDL_Renderer *renderer,
                   const uint32_t *pixels, int width, int height,
                   const struct SDL_Rect *destination);
void onh_scale_destroy(OnhScale *state);
#ifdef __cplusplus
}
#endif
