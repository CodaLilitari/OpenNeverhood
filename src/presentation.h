#ifndef ONH_PRESENTATION_H
#define ONH_PRESENTATION_H
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Counts are cumulative. The last three fields describe only the latest
 * composition. A scene can have placements without a full backdrop. */
enum { ONH_SOURCE = 0, ONH_SCENE = 1, ONH_MOVIE = 2 };
typedef struct {
    unsigned presented, movies, scenes, placements, errors, reused, composites;
    unsigned kind, movie_frame;
    char resource[65];
} OnhPresentation;

const OnhPresentation *onh_presentation(void);
void onh_prepare_movie(uint32_t handle, int64_t offset, uint32_t count, int width, int height);

#ifdef __cplusplus
}
#endif
#endif
