# Interpose only in the private copy used by OpenNeverhood. Changes to the
# toolkit mixer need a fresh check of the write, lifetime and mix boundaries.
function(onh_audio_replace old new)
  string(FIND "${source}" "${old}" pos)
  if(pos LESS 0)
    message(FATAL_ERROR "Unexpected PCRecomp audio source near ${old}")
  endif()
  string(REPLACE "${old}" "${new}" result "${source}")
  set(source "${result}" PARENT_SCOPE)
endfunction()

function(onh_audio)
  set(original "${PCRECOMP}/runtime/win32hle/dsound.c")
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${original}")
  file(READ "${original}" source)
  string(PREPEND source "#include \"${CMAKE_CURRENT_SOURCE_DIR}/src/sound.h\"\n")

  # A producer may take onh_writer and then g_mix. The callback only takes
  # g_mix, so disk reads and validation cannot block the output thread.
  onh_audio_replace("static pthread_mutex_t g_mix =" [=[static pthread_mutex_t onh_writer = PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t g_mix =]=])
  onh_audio_replace("int *data_refs;" "OnhSound *sound;\n    int *data_refs;")
  onh_audio_replace("*b->data_refs = 1;" [=[*b->data_refs = 1;
    b->sound = b->primary || b->block != 2 ? NULL : onh_sound_create(bytes / 2, b->rate, b->channels, b->bits, 0);]=])
  onh_audio_replace("hle_free(b->data); free(b->data_refs);"
                    "pthread_mutex_lock(&onh_writer); onh_sound_free(b->sound); pthread_mutex_unlock(&onh_writer); hle_free(b->data); free(b->data_refs);")
  onh_audio_replace("if (A32(3)) MEM32(A32(3)) = hle_va(b->data + off);" [=[if (b->sound) {
        pthread_mutex_lock(&onh_writer);
        pthread_mutex_lock(&g_mix);
        onh_sound_invalidate(b->sound, off / 2, (n + (off & 1) + 1) / 2);
        pthread_mutex_unlock(&g_mix);
        pthread_mutex_unlock(&onh_writer);
    }
    if (A32(3)) MEM32(A32(3)) = hle_va(b->data + off);]=])
  onh_audio_replace("static void b_Unlock(void) { RET(DS_OK, 5); }" [=[
static void onh_fill(dsbuf *b, uint32_t ptr, uint32_t n) {
    uint32_t off = ptr - hle_va(b->data);
    if (!n || off >= b->bytes || n > b->bytes - off || ((off | n) & 1)) return;
    OnhSound *s = onh_sound_prepare(b->sound, (const int16_t *)(b->data + off), n / 2);
    pthread_mutex_lock(&g_mix);
    onh_sound_publish(b->sound, off / 2, n / 2, s);
    pthread_mutex_unlock(&g_mix);
    onh_sound_free(s);
}
static void b_Unlock(void) {
    dsbuf *b = buf_of(A32(0));
    if (b && b->sound) {
        pthread_mutex_lock(&onh_writer);
        onh_fill(b, A32(1), A32(2));
        onh_fill(b, A32(3), A32(4));
        pthread_mutex_unlock(&onh_writer);
    }
    RET(DS_OK, 5);
}]=])
  onh_audio_replace("float l = sample(b, at, 0)," [=[float l = b->sound
                ? onh_sound_sample(b->sound, at, b->pos - at, ((const int16_t *)b->data)[at]) / 32768.0f
                : sample(b, at, 0),]=])

  onh_audio_replace("int16_t *ring; uint32_t rd, wr;" "int16_t *ring; OnhSound *sound; uint32_t rd, wr;")
  onh_audio_replace("g_stream[i].used = 1," [=[g_stream[i].sound = onh_sound_create(STREAM_FRAMES, rate, channels, 16, 1);
            g_stream[i].used = 1,]=])
  onh_audio_replace([=[void hle_audio_stream_push(int id, const int16_t *pcm, int frames) {
    if (id < 0 || id >= MAX_STREAMS) return;
    pthread_mutex_lock(&g_mix);]=] [=[void hle_audio_stream_push(int id, const int16_t *pcm, int frames) {
    if (id < 0 || id >= MAX_STREAMS || frames <= 0) return;
    pthread_mutex_lock(&onh_writer);
    pthread_mutex_lock(&g_mix);
    OnhSound *s = NULL;
    if (!g_stream[id].used) frames = 0;
    if (g_stream[id].sound && frames > 0) {
        uint32_t room = STREAM_FRAMES - 1 - (g_stream[id].wr - g_stream[id].rd);
        if ((uint32_t)frames > room) frames = (int)room;
        /* The reader may consume more while we prepare. Only publish up
         * to the space reserved here, in the same step as the PCM write. */
        pthread_mutex_unlock(&g_mix);
        s = onh_sound_prepare(g_stream[id].sound, pcm, (uint32_t)frames);
        pthread_mutex_lock(&g_mix);
        onh_sound_publish(g_stream[id].sound, g_stream[id].wr % STREAM_FRAMES, (uint32_t)frames, s);
    }]=])
  onh_audio_replace([=[    pthread_mutex_unlock(&g_mix);
}
int hle_audio_stream_queued]=] [=[    pthread_mutex_unlock(&g_mix);
    onh_sound_free(s);
    pthread_mutex_unlock(&onh_writer);
}
int hle_audio_stream_queued]=])
  onh_audio_replace([=[    pthread_mutex_lock(&g_mix);
    free(g_stream[id].ring);]=] [=[    pthread_mutex_lock(&onh_writer);
    pthread_mutex_lock(&g_mix);
    onh_sound_free(g_stream[id].sound);
    free(g_stream[id].ring);]=])
  onh_audio_replace([=[    memset(&g_stream[id], 0, sizeof g_stream[id]);
    pthread_mutex_unlock(&g_mix);]=] [=[    memset(&g_stream[id], 0, sizeof g_stream[id]);
    pthread_mutex_unlock(&g_mix);
    pthread_mutex_unlock(&onh_writer);]=])
  onh_audio_replace("static float acc[2 * 8192];" [=[static float acc[2 * 8192];
    static float onh_gain = 1.0f;
    uint64_t before_hd = onh_sound_mixed();]=])
  onh_audio_replace("int16_t *out = (int16_t *)stream;" [=[if (onh_sound_mixed() != before_hd)
        onh_sound_guard(acc, frames, g_master, &onh_gain);
    else onh_gain = 1.0f;
    int16_t *out = (int16_t *)stream;]=])
  onh_audio_replace([=[acc[2 * f] += g_stream[i].ring[2 * k] / 32768.0f * g_stream[i].gain;
            acc[2 * f + 1] += g_stream[i].ring[2 * k + 1] / 32768.0f * g_stream[i].gain;]=]
    [=[int16_t left = g_stream[i].ring[2 * k], right = g_stream[i].ring[2 * k + 1];
            if (g_stream[i].sound)
                left = right = onh_sound_sample(g_stream[i].sound, k, g_stream[i].pos, left);
            acc[2 * f] += left / 32768.0f * g_stream[i].gain;
            acc[2 * f + 1] += right / 32768.0f * g_stream[i].gain;]=])
  string(APPEND source [=[
/* Source samples actually removed from the stream, excluding silence. */
uint64_t onh_audio_played_ns(int id) {
    if (id < 0 || id >= MAX_STREAMS) return 0;
    pthread_mutex_lock(&g_mix);
    uint32_t frames = g_stream[id].rd;
    int rate = g_stream[id].used ? g_stream[id].rate : 0;
    pthread_mutex_unlock(&g_mix);
    return rate > 0 ? (uint64_t)frames * 1000000000u / (unsigned)rate : 0;
}
static uint32_t (*movie_at)(int64_t);
void onh_audio_catalog(uint32_t (*lookup)(int64_t)) { movie_at = lookup; }
void onh_audio_stream_source(int id, int64_t offset) {
    if (!movie_at || id < 0 || id >= MAX_STREAMS) return;
    uint32_t key = movie_at(offset);
    pthread_mutex_lock(&onh_writer);
    pthread_mutex_lock(&g_mix);
    OnhSound *sound = g_stream[id].used ? g_stream[id].sound : NULL;
    pthread_mutex_unlock(&g_mix);
    /* The writer lock keeps the stream alive. Selection and prefetch touch
     * only producer state, so a cold pack cannot block the mix callback. */
    onh_sound_select_movie(sound, key);
    pthread_mutex_unlock(&onh_writer);
}
void onh_audio_summary(void) {
    pthread_mutex_lock(&onh_writer);
    pthread_mutex_lock(&g_mix);
    onh_sound_report();
    pthread_mutex_unlock(&g_mix);
    pthread_mutex_unlock(&onh_writer);
}
]=])
  set(out "${CMAKE_CURRENT_BINARY_DIR}/private-onh/dsound.c")
  file(CONFIGURE OUTPUT "${out}" CONTENT "${source}" @ONLY)
  get_target_property(units hle SOURCES)
  if(NOT original IN_LIST units)
    message(FATAL_ERROR "Missing PCRecomp mixer source")
  endif()
  list(REMOVE_ITEM units "${original}")
  set_property(TARGET hle PROPERTY SOURCES "${units};${out};${CMAKE_CURRENT_SOURCE_DIR}/src/sound.c")
endfunction()
onh_audio()
