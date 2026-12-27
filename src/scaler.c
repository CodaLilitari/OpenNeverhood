/* A four-row separable filter for the final HD image. The 640x480 mouse
 * space, palettes, movie clock and the existing F12 modes do not change. */
#include "scaler.h"
#include <SDL.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#if defined(__SSE2__) && !defined(ONH_SCALAR)
#include <emmintrin.h>
#define VECTOR_SCALE 1
#endif

enum { PRECISION = 6, ONE = 1 << PRECISION };
typedef struct {
    int start;
    int16_t w[4];
} Tap;

struct OnhScale {
    SDL_Renderer *renderer;
    SDL_Texture *texture;
    int w, h, dw, dh;
    Tap *x, *y;
    uint32_t *rows;
};

/* Texel centers coincide when the scale is one. For smaller windows,
 * integrate pixel coverage instead of skipping texels. For enlargement,
 * interpolate with a cardinal cubic then limit the result to the two
 * samples on either side of the output point. */
static void coefficients(Tap *axis, int src, int dst) {
    const double step = (double)src / dst;
    for (int i=0; i<dst; ++i) {
        double center = (i + .5)*step - .5;
        int pixel = (int)floor(center);
        double x = center - pixel, y = 1-x;
        double weights[4] = {-.5*x*y*y, 1-2.5*x*x+1.5*x*x*x,
                             1-2.5*y*y+1.5*y*y*y, -.5*y*x*x};
        Tap *t = &axis[i];
        t->start = pixel - 1;
        int total = 0;
        for (int j=0; j<4; ++j) {
            if (step > 1) {
                double p = t->start + j;
                double a = fmax(p-.5, center-step*.5);
                double b = fmin(p+.5, center+step*.5);
                weights[j] = fmax(b-a, 0) / step;
            }
            t->w[j] = (int16_t)lround(weights[j] * ONE);
            total += t->w[j];
        }
        t->w[x >= .5 ? 2 : 1] += (int16_t)(ONE-total);
    }
}

static int clip(int i, int count) {
    return i < 0 ? 0 : i < count ? i : count-1;
}

static uint32_t blend(uint32_t a, uint32_t b, uint32_t c, uint32_t d, const Tap *t, int limit) {
    uint32_t pixel = 0;
    for (int k=0; k<32; k+=8) {
        int v0 = (a>>k)&255, v1 = (b>>k)&255, v2 = (c>>k)&255, v3 = (d>>k)&255;
        int v = (v0*t->w[0]+v1*t->w[1]+v2*t->w[2]+v3*t->w[3]+ONE/2) >> PRECISION;
        if (limit) {
            int lo = v1 < v2 ? v1 : v2, hi = v1 < v2 ? v2 : v1;
            v = v < lo ? lo : v > hi ? hi : v;
        }
        pixel |= (uint32_t)clip(v,256) << k;
    }
    return pixel;
}

#ifdef VECTOR_SCALE
static inline __m128i interpolate(__m128i a, __m128i b, __m128i c, __m128i d, const Tap *t, int limit) {
    __m128i zero = _mm_setzero_si128(), half = _mm_set1_epi16(ONE/2);
    __m128i wa = _mm_set1_epi16(t->w[0]), wb = _mm_set1_epi16(t->w[1]);
    __m128i wc = _mm_set1_epi16(t->w[2]), wd = _mm_set1_epi16(t->w[3]);
#define CHANNELS(unpack) _mm_srai_epi16(_mm_add_epi16(half, _mm_add_epi16( \
    _mm_add_epi16(_mm_mullo_epi16(unpack(a,zero),wa), _mm_mullo_epi16(unpack(b,zero),wb)), \
    _mm_add_epi16(_mm_mullo_epi16(unpack(c,zero),wc), _mm_mullo_epi16(unpack(d,zero),wd)))), PRECISION)
    __m128i v = _mm_packus_epi16(CHANNELS(_mm_unpacklo_epi8), CHANNELS(_mm_unpackhi_epi8));
#undef CHANNELS
    if (limit) v = _mm_min_epu8(_mm_max_epu8(v,_mm_min_epu8(b,c)),_mm_max_epu8(b,c));
    return v;
}
#endif

static void horizontal(const OnhScale *s, const uint32_t *src, uint32_t *out) {
    const int limit = s->dw > s->w;
    for (int i=0; i<s->dw; ++i) {
        const Tap *t = s->x + i;
        int x = t->start;
#ifdef VECTOR_SCALE
        if (x >= 0 && x+3 < s->w) {
            __m128i p = _mm_loadu_si128((const __m128i *)(src+x)), zero = _mm_setzero_si128();
            __m128i weights = _mm_loadl_epi64((const __m128i *)t->w);
            weights = _mm_unpacklo_epi16(weights, weights);
            __m128i left = _mm_mullo_epi16(_mm_unpacklo_epi8(p,zero), _mm_unpacklo_epi32(weights,weights));
            __m128i right = _mm_mullo_epi16(_mm_unpackhi_epi8(p,zero), _mm_unpackhi_epi32(weights,weights));
            __m128i sum = _mm_add_epi16(left,right);
            sum = _mm_add_epi16(sum, _mm_srli_si128(sum,8));
            sum = _mm_srai_epi16(_mm_add_epi16(sum,_mm_set1_epi16(ONE/2)),PRECISION);
            __m128i v = _mm_packus_epi16(sum,zero);
            if (limit) {
                __m128i b = _mm_srli_si128(p,4), c = _mm_srli_si128(p,8);
                v = _mm_min_epu8(_mm_max_epu8(v,_mm_min_epu8(b,c)),_mm_max_epu8(b,c));
            }
            out[i] = (uint32_t)_mm_cvtsi128_si32(v);
            continue;
        }
#endif
        out[i] = blend(src[clip(x,s->w)], src[clip(x+1,s->w)], src[clip(x+2,s->w)],
                       src[clip(x+3,s->w)], t, limit);
    }
}

static void scale(const OnhScale *s, const uint32_t *image, uint32_t *out, int stride) {
    int cache[] = {-1,-1,-1,-1};
    int limit = s->dh > s->h;
    for (int y=0; y<s->dh; ++y) {
        const Tap *t = &s->y[y];
        uint32_t *row[4];
        for (int k=0; k<4; ++k) {
            int source = clip(t->start+k, s->h);
            int slot = source & 3;
            row[k] = s->rows+slot*s->dw;
            if (cache[slot] != source) {
                horizontal(s, image+(size_t)source*s->w, row[k]);
                cache[slot] = source;
            }
        }
        int x=0;
#ifdef VECTOR_SCALE
        for (; x+3<s->dw; x+=4) {
            __m128i a = _mm_loadu_si128((const __m128i *)(row[0]+x));
            __m128i b = _mm_loadu_si128((const __m128i *)(row[1]+x));
            __m128i c = _mm_loadu_si128((const __m128i *)(row[2]+x));
            __m128i d = _mm_loadu_si128((const __m128i *)(row[3]+x));
            _mm_storeu_si128((__m128i *)(out+x),interpolate(a,b,c,d,t,limit));
        }
#endif
        for (; x<s->dw; ++x) out[x] = blend(row[0][x], row[1][x], row[2][x], row[3][x], t, limit);
        out += stride;
    }
}

void onh_scale_destroy(OnhScale *s) {
    if (!s) return;
    if (s->texture) SDL_DestroyTexture(s->texture);
    free(s->x);
    free(s->y);
    free(s->rows);
    free(s);
}

static OnhScale *create(SDL_Renderer *renderer, int w, int h, int dw, int dh) {
    OnhScale *s = calloc(1, sizeof *s);
    if (!s) return NULL;
    s->renderer = renderer;
    s->w = w;
    s->h = h;
    s->dw = dw;
    s->dh = dh;
    s->x = malloc((size_t)dw * sizeof(Tap));
    s->y = malloc((size_t)dh * sizeof(Tap));
    s->rows = malloc(4u * (size_t)dw * sizeof(uint32_t));
    s->texture = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGB888, SDL_TEXTUREACCESS_STREAMING, dw, dh);
    if (!s->x || !s->y || !s->rows || !s->texture) {
        onh_scale_destroy(s);
        return NULL;
    }
    coefficients(s->x, w, dw);
    coefficients(s->y, h, dh);
    return s;
}

int onh_scale_draw(OnhScale **state, SDL_Renderer *renderer, const uint32_t *pixels, int w, int h,
                   const SDL_Rect *dst) {
    if (!state || !renderer || !pixels || w < 1 || h < 1 || !dst) return 0;
    int dw = dst->w, dh = dst->h;
    if (dw <= 0 || dw > 4096 || dh <= 0 || dh > 3072 || dw*3 < w || dh*3 < h ||
        (dw == w && dh == h)) return 0;
    OnhScale *s = *state;
    if (!s || s->renderer != renderer || dw != s->dw || dh != s->dh || w != s->w || h != s->h) {
        onh_scale_destroy(s);
        *state = s = create(renderer, w, h, dw, dh);
        if (!s) return 0;
    }
    void *target;
    int pitch;
    if (SDL_LockTexture(s->texture, NULL, &target, &pitch) != 0) return 0;
    if (pitch < 4 * dw || pitch % 4) {
        SDL_UnlockTexture(s->texture);
        return 0;
    }
    scale(s, pixels, target, pitch / 4);
    SDL_UnlockTexture(s->texture);
    return SDL_RenderCopy(renderer, s->texture, NULL, dst) == 0;
}
