/* Included after the pinned decoder in OpenNeverhood's movie adapter.
 * The game calls SmackWait for the NEXT frame just before it flips the
 * current picture. Keep its time base, including on silent clips. */
#ifndef ONH_MOVIE_CLOCK_H
#define ONH_MOVIE_CLOCK_H

uint64_t onh_movie_sample_ns(void);
uint32_t onh_screen_last_ms(void);
uint64_t onh_audio_played_ns(int id);

typedef struct {
    uint64_t played_ns;
    uint32_t last_due;
    int sought;
} onh_movie_clock_t;

static onh_movie_clock_t onh_clocks[MAX_SMK];

/* A seek replays deltas silently. Short animations may loop behind the
 * menus and resume with an intentional backlog. In both cases leave the
 * game's own scheduling and audio position alone. */
static onh_movie_clock_t *onh_linear_clock(smk_state_t *s, smk_guest_t *g) {
    if (!s || !s->started || s->loop_base_frames || onh_clocks[g->slot].sought)
        return NULL;
    return &onh_clocks[g->slot];
}

static void onh_movie_decoded(uint32_t handle) {
    smk_guest_t *g = NULL;
    smk_state_t *s = smk_from_guest(handle, &g);
    onh_movie_clock_t *clock = onh_linear_clock(s, g);
    if (!clock || s->astream[0] < 0) return;
    uint64_t played = onh_audio_played_ns(s->astream[0]);
    if (played <= clock->played_ns) return;
    clock->played_ns = played;

    /* After a disk stall the mixer can run out of PCM. Its silence must
     * not turn into seconds of fast-forward. Sample once per decode, only
     * while the audio advances, allowing two 1024/44100 callback periods
     * of jitter. Never wait for a stalled or missing device. */
    uint64_t now = onh_movie_sample_ns();
    const uint64_t slack = 50000000;
    /* When callbacks resume late, an abrupt reset to their old position
     * would freeze the picture. Let sound regain at most half a frame
     * per picture, while still removing elapsed silence from a long read. */
    uint64_t position = (uint64_t)g->FrameNum * s->ns_per_frame;
    uint64_t earliest = position - (g->FrameNum ? s->ns_per_frame / 2 : 0);
    uint64_t target = played + slack;
    if (target < earliest) target = earliest;
    if (now - s->start_ns > target)
        s->start_ns = now - target;
}

static void onh_movie_wait(void) {
    smk_guest_t *g = NULL;
    smk_state_t *s = smk_from_guest(A32(0), &g);
    smk_Wait();
    if (g_eax) return;
    /* The game can poll the same due frame again while closing a clip.
     * Only a new frame needs another display interval. */
    onh_movie_clock_t *clock = onh_linear_clock(s, g);
    if (!clock || g->FrameNum <= clock->last_due) return;

    /* A late SmackWait can otherwise release several frames between two
     * screen pumps. Give each flip a display opportunity during catch-up.
     * Keep the 15 ms host gate and allow up to double speed at 15 fps. */
    uint64_t interval_ms = s->ns_per_frame / 2000000;
    if (interval_ms < 15) interval_ms = 15;
    if (interval_ms > 33) interval_ms = 33;
    uint32_t now_ms = (uint32_t)(onh_movie_sample_ns() / 1000000u);
    if (now_ms - onh_screen_last_ms() < interval_ms) {
        hle_block_begin();
        usleep(1000);
        hle_block_end();
        g_eax = 1;
    } else {
        clock->last_due = g->FrameNum;
    }
}

#endif
