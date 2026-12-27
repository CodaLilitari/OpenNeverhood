/* Private sound pack. DirectSound duplicates share the same shadow data.
 * All game-facing PCM, lengths, loops, cursors and writes are untouched.
 * Mapping, lookup and verification happen outside the audio callback. */
#include "sound.h"
#include <inttypes.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

enum { BLOCK = 4096, STRIDE = 128, MARK = 8, MIN_SPAN = 32, MAX_BYTES = 1536 * 1024 * 1024 };
typedef struct {
    uint32_t id, kind, rate, frames, offset;
} Track;
typedef struct {
    uint32_t hash, track, frame;
} Marker;
_Static_assert(sizeof(Track) == 20 && sizeof(Marker) == 12, "unexpected audio layout");

static const uint8_t *data;
static size_t length;
static const Track *tracks;
static const Marker *markers;
static uint32_t ntracks, nmarkers, crc_table[256];
static int trace;
static OnhSoundCounts totals[2];
static uint8_t used[4096];

typedef struct {
    int16_t original, valid, high[4];
} Cell;

struct OnhSound {
    uint32_t capacity, rate, ratio;
    int movie, identified;
    const Track *expected, *last;
    uint32_t next;
    Cell cells[];
};

static const uint8_t *map_pack(const char *path) {
    const uint8_t *view = NULL;
#ifdef _WIN32
    int count = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, path, -1, NULL, 0);
    if (count <= 0) return NULL;
    wchar_t *wide = calloc((size_t)count, sizeof(*wide));
    if (!wide) return NULL;
    MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, path, -1, wide, count);
    HANDLE file = CreateFileW(wide, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING,
                              FILE_ATTRIBUTE_NORMAL, NULL);
    free(wide);
    if (file == INVALID_HANDLE_VALUE) return NULL;
    LARGE_INTEGER size;
    if (GetFileSizeEx(file, &size) && size.QuadPart >= 32 && size.QuadPart <= MAX_BYTES) {
        length = (size_t)size.QuadPart;
        HANDLE mapping = CreateFileMappingW(file, NULL, PAGE_READONLY, 0, 0, NULL);
        if (mapping) {
            view = MapViewOfFile(mapping, FILE_MAP_READ, 0, 0, 0);
            CloseHandle(mapping);
        }
    }
    CloseHandle(file);
#else
    int file = open(path, O_RDONLY);
    if (file < 0) return NULL;
    struct stat info;
    if (fstat(file, &info) == 0 && S_ISREG(info.st_mode) &&
        info.st_size >= 32 && info.st_size <= MAX_BYTES) {
        length = (size_t)info.st_size;
        view = mmap(NULL, length, PROT_READ, MAP_PRIVATE, file, 0);
        if (view == MAP_FAILED) view = NULL;
    }
    close(file);
#endif
    return view;
}

void onh_sound_close(void) {
    if (!data) return;
#ifdef _WIN32
    UnmapViewOfFile(data);
#else
    munmap((void *)data, length);
#endif
    data = NULL;
    tracks = NULL;
    markers = NULL;
    nmarkers = ntracks = 0;
}

static uint32_t checksum(uint32_t crc, const void *bytes, size_t count) {
    const uint8_t *p = bytes;
    crc = ~crc;
    for (size_t i = 0; i < count; ++i) crc = crc_table[(crc ^ p[i]) & 255u] ^ (crc >> 8);
    return ~crc;
}

static uint32_t blocks(const Track *t) { return (t->frames + BLOCK - 1) / BLOCK; }
static const uint32_t *crcs(const Track *t) { return (const uint32_t *)(data + t->offset); }
static const int16_t *raw(const Track *t) { return (const int16_t *)(crcs(t) + blocks(t)); }
static const int16_t *high(const Track *t) { return raw(t) + t->frames; }

static int layout(void) {
    const uint32_t *head = (const uint32_t *)data;
    if (memcmp(data, "ONHAUD1\0", 8) || head[4] != length || head[6] != BLOCK || head[7] != STRIDE ||
        !head[2] || head[2] > 4096 || head[3] > 2000000) return 0;
    ntracks = head[2];
    nmarkers = head[3];
    size_t offset = 32 + sizeof(Track) * ntracks + sizeof(Marker) * nmarkers;
    if (offset > length || checksum(0, data + 32, offset - 32) != head[5]) return 0;
    tracks = (const Track *)(data + 32);
    markers = (const Marker *)(tracks + ntracks);
    for (uint32_t i = 0; i < ntracks; ++i) {
        const Track *t = &tracks[i];
        if (t->offset != offset || (t->kind != 'S' && t->kind != 'M' && t->kind != 'V') ||
            (t->rate != 11025 && t->rate != 22050) || t->frames < MARK || t->frames > 16777216)
            return 0;
        offset += blocks(t) * 4 + 2 * t->frames * (1 + 44100 / t->rate);
        offset = (offset + 3) & ~(size_t)3;
        if (offset > length) return 0;
    }
    for (uint32_t i = 0; i < nmarkers; ++i) {
        const Marker *m = &markers[i];
        if (m->track >= ntracks || m->frame > tracks[m->track].frames - MARK ||
            (i && m->hash < markers[i-1].hash)) return 0;
    }
    return offset == length;
}

int onh_sound_open(const char *path) {
    if (data || !path || !*path) return 0;
    data = map_pack(path);
    if (!data) return 0;
    for (uint32_t i = 0; i != 256; ++i) {
        uint32_t v = i;
        for (int j = 0; j != 8; ++j) v = (v >> 1) ^ ((v & 1) ? 0xedb88320u : 0);
        crc_table[i] = v;
    }
    if (!layout()) {
        onh_sound_close();
        fprintf(stderr, "[sound] invalid pack, using original audio\n");
        return 0;
    }
    memset(totals, 0, sizeof totals);
    memset(used, 0, sizeof used);
    trace = getenv("ONH_TRACE_SOUND") != NULL;
    fprintf(stderr, "[sound] %u tracks, %u markers\n", ntracks, nmarkers);
    return 1;
}

OnhSound *onh_sound_create(uint32_t capacity, int rate, int channels, int bits, int movie) {
    if (!data || !capacity || capacity > 16777216 || channels != 1 || bits != 16 ||
        (rate != 11025 && rate != 22050)) return NULL;
    OnhSound *b = calloc(1, sizeof(*b) + capacity * sizeof(Cell));
    if (b) {
        b->capacity = capacity;
        b->rate = (uint32_t)rate;
        b->ratio = 44100 / b->rate;
        b->movie = movie != 0;
    }
    return b;
}

void onh_sound_free(OnhSound *b) { free(b); }

/* The pack is mapped, so even a matching stream can otherwise block the
 * movie loop whenever verification reaches another page. Hint only the
 * selected track (CRC table, reference PCM and restored samples) before
 * playback starts. The checked layout bounds these offsets. No copy, pin
 * or dependency on the hint succeeding. */
static void prefetch_movie(const Track *t) {
    size_t end = t + 1 == tracks + ntracks ? length : t[1].offset;
    size_t bytes = end - t->offset;
    if (bytes > 32u * 1024 * 1024) return;
#ifdef _WIN32
    /* Older MinGW headers target Windows 7. Keep the optimization optional. */
    typedef struct { void *address; SIZE_T bytes; } Range;
    typedef BOOL (WINAPI *Prefetch)(HANDLE, ULONG_PTR, Range *, ULONG);
    Prefetch hint = (Prefetch)(void *)GetProcAddress(GetModuleHandleW(L"kernel32.dll"),
                                                      "PrefetchVirtualMemory");
    Range range = {(void *)(data + t->offset), bytes};
    if (hint) hint(GetCurrentProcess(), 1, &range, 0);
#elif defined(MADV_WILLNEED)
    long page = sysconf(_SC_PAGESIZE);
    if (page > 0) {
        size_t start = t->offset - t->offset % (size_t)page;
        madvise((void *)(data + start), end - start, MADV_WILLNEED);
    }
#endif
}

/* Different films can share the same first seconds of audio. Resolve the
 * original movie at open time. Keep checking every sample and block. */
void onh_sound_select_movie(OnhSound *b, uint32_t id) {
    if (!b || !b->movie) return;
    b->identified = 1;
    b->expected = b->last = NULL;
    b->next = 0;
    if (!id) return;
    for (uint32_t i = 0; i < ntracks; ++i) {
        const Track *t = &tracks[i];
        if (t->kind == 'V' && t->id == id && t->rate == b->rate) {
            b->expected = b->last = t;
            prefetch_movie(t);
            return;
        }
    }
}

void onh_sound_invalidate(OnhSound *b, uint32_t first, uint32_t n) {
    if (!b || first >= b->capacity || n > b->capacity) return;
    uint32_t part = n > b->capacity - first ? b->capacity - first : n;
    memset(b->cells + first, 0, part * sizeof(Cell));
    if (n > part) memset(b->cells, 0, (n - part) * sizeof(Cell));
}

static int intact(const Track *t, uint32_t start, uint32_t n) {
    uint32_t ratio = 44100 / t->rate;
    for (uint32_t i = start / BLOCK; i * BLOCK < start + n; ++i) {
        uint32_t first = i * BLOCK, count = t->frames - first;
        if (count > BLOCK) count = BLOCK;
        uint32_t crc = checksum(0, raw(t) + first, count * 2);
        crc = checksum(crc, high(t) + first * ratio, count * ratio * 2);
        if (crc != crcs(t)[i]) return 0;
    }
    return 1;
}

typedef struct {
    const Track *track;
    uint32_t skip, start, count;
} Match;

static uint32_t common(const int16_t *a, const int16_t *b, uint32_t n) {
    if (!memcmp(a, b, n * 2)) return n;
    uint32_t i = 0;
    while (i < n && a[i] == b[i]) ++i;
    return i;
}

static Match locate(const OnhSound *b, const int16_t *pcm, uint32_t n) {
    Match best = {0};
    if (b->identified && !b->expected) return best;
    /* Most stream writes continue the preceding packet. Short tails must
     * still match byte for byte, including across a loop restart. */
    if (b->last) {
        const Track *t = b->last;
        uint32_t max = t->frames - b->next;
        uint32_t count = common(raw(t) + b->next, pcm, n < max ? n : max);
        if (count == n || count == max || count >= MIN_SPAN)
            return (Match){t, 0, b->next, count};
    }
    for (uint32_t j = 0; j + MARK <= n; ++j) {
        uint32_t key = 2166136261u, varied = 0;
        for (unsigned k = 0; k < MARK; ++k) {
            varied |= pcm[j+k] != pcm[j];
            key = (key ^ (uint16_t)pcm[j+k]) * 16777619u;
        }
        if (!varied) continue;
        uint32_t lo = 0, hi = nmarkers;
        while (lo < hi) {
            uint32_t mid = lo + (hi - lo) / 2;
            if (markers[mid].hash < key) lo = mid + 1; else hi = mid;
        }
        for (uint32_t i = lo; i < nmarkers && i - lo < 64 && markers[i].hash == key; ++i) {
            const Marker *m = &markers[i];
            const Track *t = &tracks[m->track];
            if ((b->expected && t != b->expected) ||
                (t->kind == 'V') != b->movie || t->rate != b->rate ||
                memcmp(pcm + j, raw(t) + m->frame, 2 * MARK)) continue;
            uint32_t skip = j, start = m->frame;
            while (skip && start && pcm[skip-1] == raw(t)[start-1]) { --skip; --start; }
            uint32_t max = t->frames - start;
            uint32_t count = common(raw(t) + start, pcm + skip, n-skip < max ? n-skip : max);
            if (count >= MIN_SPAN && count > best.count) best = (Match){t, skip, start, count};
            if (count == n) return best;
        }
        /* Low-bit-depth leaders often share tens of samples with another
         * track. Look past that first partial hit, including on a loop
         * restart. Once we have passed the end, prefer this span to a
         * separate sound later in the write. */
        if (best.track && j >= best.skip + best.count) break;
    }
    return best;
}

void onh_sound_write(OnhSound *b, uint32_t first, const int16_t *pcm, uint32_t frames) {
    if (!b || first >= b->capacity || frames > b->capacity) return;
    onh_sound_invalidate(b, first, frames);
    if (!pcm || !frames) return;
    int group = b->movie;
    totals[group].supplied += frames;
    uint32_t done = 0;
    while (done < frames) {
        Match m = locate(b, pcm + done, frames - done);
        if (!m.track) { b->last = NULL; break; }
        done += m.skip;
        const Track *t = m.track;
        if (intact(t, m.start, m.count)) {
            if (trace && !used[t-tracks])
                fprintf(stderr, "[sound] %c-%08X first=%u frames=%u\n",
                        (int)t->kind, t->id, m.start, m.count);
            used[t-tracks] = 1;
            const int16_t *p = high(t) + m.start * b->ratio;
            for (uint32_t i = 0; i < m.count; ++i) {
                Cell *v = &b->cells[(first + done + i) % b->capacity];
                v->original = pcm[done + i];
                v->valid = 1;
                memcpy(v->high, p + i * b->ratio, 2 * b->ratio);
            }
            totals[group].matched += m.count;
        } else ++totals[group].bad;
        done += m.count;
        b->last = t;
        b->next = (m.start + m.count) % t->frames;
    }
    uint32_t missed = 0;
    for (uint32_t i = 0; i < frames; ++i) {
        if (!pcm[i]) continue;
        ++totals[group].active;
        missed += !b->cells[(first + i) % b->capacity].valid;
    }
    totals[group].missed += missed;
    if (trace && missed)
        fprintf(stderr, "[sound] %s rate=%u offset=%u frames=%u missed=%u\n",
                group ? "stream" : "buffer", b->rate, first, frames, missed);
}

/* The producer may page in the pack, scan for a match, and verify CRCs.
 * Work on a private span so none of this can stall the mixer. Writers
 * serialize prepare/publish pairs. Only publish needs the audio lock. */
OnhSound *onh_sound_prepare(const OnhSound *b, const int16_t *pcm, uint32_t frames) {
    if (!b || !pcm || !frames || frames > b->capacity) return NULL;
    OnhSound *s = malloc(sizeof(*s) + frames * sizeof(Cell));
    if (s) {
        *s = *b;
        s->capacity = frames;
        onh_sound_write(s, 0, pcm, frames);
    }
    return s;
}

void onh_sound_publish(OnhSound *b, uint32_t first, uint32_t frames, const OnhSound *s) {
    if (!b || first >= b->capacity || !frames || frames > b->capacity) return;
    if (!s || s->capacity != frames || s->rate != b->rate || s->movie != b->movie) {
        onh_sound_invalidate(b, first, frames);
        b->last = NULL;
        return;
    }
    uint32_t n = frames < b->capacity - first ? frames : b->capacity - first;
    memcpy(b->cells + first, s->cells, n * sizeof(Cell));
    if (n < frames) memcpy(b->cells, s->cells + n, (frames - n) * sizeof(Cell));
    b->next = s->next;
    b->last = s->last;
}

uint64_t onh_sound_mixed(void) {
    return totals[0].mixed + totals[1].mixed;
}

/* Only after enhanced samples contribute. Use the samples already in this
 * 44.1 kHz callback as lookahead. Stereo-linked gain keeps the pan intact.
 * Attack and release time constants are 1 ms and 40 ms. No added latency. */
void onh_sound_guard(float *stereo, int frames, float master, float *gain) {
    float envelope[8192];
    if (frames <= 0 || frames > 8192) return;
    float next = 1.0f;
    for (int i = frames - 1; i >= 0; --i) {
        float l = stereo[2*i] * master, r = stereo[2*i+1] * master;
        l = l < 0 ? -l : l;
        r = r < 0 ? -r : r;
        float peak = l > r ? l : r;
        float limit = peak > 0.966f ? 0.966f / peak : 1.0f;
        next += (1.0f - next) * 0.022421f;
        envelope[i] = next = limit < next ? limit : next;
    }
    float g = *gain;
    for (int i = 0; i < frames; ++i) {
        g += (1.0f - g) * 0.00056673f;
        if (g > 0.99994f) g = 1.0f;
        if (g > envelope[i]) g = envelope[i];
        stereo[2*i] *= g;
        stereo[2*i+1] *= g;
    }
    *gain = g;
}

int16_t onh_sound_sample(OnhSound *b, uint32_t frame, double fraction, int16_t original) {
    if (!b || frame >= b->capacity || !(fraction >= 0 && fraction < 1)) return original;
    const Cell *v = b->cells + frame;
    if (!v->valid || v->original != original) return original;
    const int16_t value = v->high[(uint32_t)(fraction * b->ratio)];
    ++totals[b->movie].mixed;
    totals[b->movie].changed += value != original;
    return value;
}

void onh_sound_meter(OnhSoundMeter *out) {
    memset(out, 0, sizeof *out);
    if (!data) return;
    out->tracks = ntracks;
    for (uint32_t i = 0; i < ntracks; ++i) {
        if (!used[i]) continue;
        if (tracks[i].kind == 'S') ++out->effects;
        else if (tracks[i].kind == 'M') ++out->music;
        else ++out->movies;
    }
    memcpy(out->channels, totals, sizeof totals);
}

void onh_sound_report(void) {
    if (!data) return;
    OnhSoundMeter meter;
    onh_sound_meter(&meter);
    fprintf(stderr, "[sound] used effects=%u music=%u movies=%u\n",
            meter.effects, meter.music, meter.movies);
    for (int i = 0; i < 2; ++i)
        fprintf(stderr, "[sound] %s matched=%" PRIu64 "/%" PRIu64 " active=%" PRIu64
                " missed=%" PRIu64 " bad=%" PRIu64 " mixed=%" PRIu64 " changed=%" PRIu64 "\n",
                i ? "stream" : "buffer", totals[i].matched, totals[i].supplied, totals[i].active,
                totals[i].missed, totals[i].bad, totals[i].mixed, totals[i].changed);
}
