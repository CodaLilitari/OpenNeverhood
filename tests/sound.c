/* Byte-level fixture and optional exhaustive check of a private sound pack. */
#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#endif
#include "sound.h"
#include <fcntl.h>
#ifdef _WIN32
#include <io.h>
#include <sys/stat.h>
#else
#include <unistd.h>
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "sound check failed, line %d: %s\n", \
                                          __LINE__, #x); exit(1); } } while (0)

static uint32_t crc(const void *data, size_t n) {
    const uint8_t *p = data;
    uint32_t v = ~0u;
    for (size_t i=0; i<n; ++i) {
        v ^= p[i];
        for (int j=0; j<8; ++j) v = (v & 1 ? 0xedb88320u : 0u) ^ (v >> 1);
    }
    return ~v;
}

static void save(const char *path, const void *data, size_t bytes) {
#ifdef _WIN32
    int fd = _open(path, _O_CREAT|_O_EXCL|_O_WRONLY|_O_BINARY, _S_IREAD|_S_IWRITE);
    CHECK(fd != -1);
    FILE *f = _fdopen(fd, "wb");
#else
    int fd = open(path, O_CREAT|O_EXCL|O_WRONLY, 0600);
    CHECK(fd != -1);
    FILE *f = fdopen(fd, "wb");
#endif
    CHECK(f && fwrite(data, 1, bytes, f) == bytes && fclose(f) == 0);
}

static void synthetic(const char *path) {
    enum { N = 64 };
    struct {
        uint32_t header[8], track[5], marker[3], crc;
        int16_t raw[N], high[N*4];
    } pack = {{0, 0, 1, 1, sizeof pack, 0, 4096, 128},
              {42, 'V', 11025, N, 64}, {2166136261u, 0, 0}, 0, {0}, {0}};
    memcpy(pack.header, "ONHAUD1", 8);
    for (int i=0; i<N; ++i) {
        pack.raw[i] = (int16_t)(i - 15);
        if (i<8) pack.marker[0] = (pack.marker[0] ^ (uint16_t)pack.raw[i]) * 16777619u;
        for (int j=0; j<4; ++j) pack.high[i*4+j] = (int16_t)(4*i+j+1);
    }
    pack.header[5] = crc((const uint8_t *)&pack + 32, 32);
    pack.crc = crc((const uint8_t *)&pack + 68, N*10);
    save(path, &pack, sizeof pack);
    CHECK(onh_sound_open(path));
    CHECK(!onh_sound_create(N, 48000, 1, 16, 0));
    CHECK(!onh_sound_create(N, 11025, 2, 16, 0));
    OnhSound *b = onh_sound_create(N, 11025, 1, 16, 1);
    CHECK(b);
    onh_sound_write(b, 40, pack.raw, 50);
    onh_sound_write(b, 26, pack.raw+50, N-50);
    for (int i=0; i<N; ++i)
        for (int j=0; j<4; ++j)
            CHECK(onh_sound_sample(b, (40+i)%N, j/4., pack.raw[i]) == pack.high[4*i+j]);
    CHECK(onh_sound_sample(b, 41, .5, 67) == 67);
    onh_sound_invalidate(b, 63, 2);
    CHECK(onh_sound_sample(b, 0, 0, pack.raw[24]) == pack.raw[24]);
    CHECK(onh_sound_sample(b, 63, 0, pack.raw[23]) == pack.raw[23]);
    onh_sound_write(b, 0, pack.raw, N);
    CHECK(onh_sound_sample(b, 0, 0, pack.raw[0]) == 1);
    onh_sound_invalidate(b, 0, N);
    OnhSound *span = onh_sound_prepare(b, pack.raw, N);
    CHECK(span && onh_sound_sample(b, 61, 0, pack.raw[0]) == pack.raw[0]);
    onh_sound_publish(b, 61, N, span);
    onh_sound_free(span);
    for (int i=0; i<N; ++i)
        CHECK(onh_sound_sample(b, (61+i)%N, .5, pack.raw[i]) == pack.high[4*i+2]);
    onh_sound_publish(b, 61, N, NULL);
    CHECK(onh_sound_sample(b, 61, 0, pack.raw[0]) == pack.raw[0]);
    onh_sound_select_movie(b, 123);
    onh_sound_write(b, 0, pack.raw, N);
    CHECK(onh_sound_sample(b, 0, 0, pack.raw[0]) == pack.raw[0]);
    onh_sound_select_movie(b, 42);
    onh_sound_write(b, 0, pack.raw, N);
    CHECK(onh_sound_sample(b, 0, 0, pack.raw[0]) == 1);
    onh_sound_free(b);
    b = onh_sound_create(N, 11025, 1, 16, 0);
    onh_sound_write(b, 0, pack.raw, N);
    CHECK(onh_sound_sample(b, 0, 0, pack.raw[0]) == pack.raw[0]);
    onh_sound_free(b);
    onh_sound_close();
    CHECK(remove(path) == 0);

    pack.high[10]++;
    save(path, &pack, sizeof pack);
    CHECK(onh_sound_open(path));
    b = onh_sound_create(N, 11025, 1, 16, 1);
    onh_sound_write(b, 0, pack.raw, N);
    CHECK(onh_sound_sample(b, 2, .5, pack.raw[2]) == pack.raw[2]);
    onh_sound_free(b);
    onh_sound_close();
    CHECK(remove(path) == 0);
    pack.track[4]++;
    save(path, &pack, sizeof pack);
    CHECK(!onh_sound_open(path));
    CHECK(remove(path) == 0);
    float gain = 1.0f, stereo[] = { .2f, -.4f, .375f, -.75f, .1f, .25f };
    float quiet[6];
    memcpy(quiet, stereo, sizeof quiet);
    onh_sound_guard(quiet, 3, 1, &gain);
    CHECK(gain == 1 && !memcmp(quiet, stereo, sizeof quiet));
    onh_sound_guard(stereo, 3, 2, &gain);
    CHECK(stereo[0] < .2f && stereo[2] > .24f && stereo[3]*2 >= -.967f);
    CHECK(stereo[0]*-2 == stereo[1] && stereo[2]*-2 == stereo[3]);
    CHECK(gain < 1 && gain > .64f);
    float prior = gain;
    onh_sound_guard(quiet, 3, 1, &gain);
    CHECK(gain > prior && gain < 1);
    puts("PASS staged publication and stereo peak protection");
    puts("PASS ring wrap, short tail, restart, invalidation, source mismatch, metadata and payload CRC");
}

static void verify(const char *path) {
    CHECK(onh_sound_open(path));
    FILE *f = fopen(path, "rb");
    uint32_t header[8], t[5], failed = 0;
    CHECK(f && fread(header, sizeof header, 1, f) == 1);
    for (uint32_t i = 0; i < header[2]; ++i) {
        CHECK(fseek(f, 32 + 20 * (long)i, SEEK_SET) == 0 && fread(t, sizeof t, 1, f) == 1);
        uint32_t n = t[3], ratio = 44100 / t[2], bad = 0;
        int16_t *pcm = malloc(2 * n * (1 + ratio));
        CHECK(pcm && fseek(f, (long)t[4] + 4 * ((n + 4095) / 4096), SEEK_SET) == 0);
        CHECK(fread(pcm, 2, n * (1 + ratio), f) == n * (1 + ratio));
        OnhSound *b = onh_sound_create(16384, (int)t[2], 1, 16, t[1]=='V');
        CHECK(b);
        if (t[1]=='V') onh_sound_select_movie(b, t[0]);
        for (uint32_t at=0; at<n;) {
            uint32_t size = t[1]=='V' ? 733 : 8192;
            if (size > n-at) size = n-at;
            OnhSound *span = onh_sound_prepare(b, pcm+at, size);
            CHECK(span);
            onh_sound_publish(b, at%16384, size, span);
            onh_sound_free(span);
            for (uint32_t j=at; j<at+size; ++j)
                for (uint32_t k=0; k<ratio; ++k) {
                    int16_t v = onh_sound_sample(b, j%16384, (double)k/ratio, pcm[j]);
                    bad += v != pcm[n + ratio*j + k];
                }
            at += size;
        }
        if (bad) {
            fprintf(stderr, "%c-%08X mismatched %u/%u\n", (int)t[1], t[0], bad, ratio*n);
            ++failed;
        }
        onh_sound_free(b);
        free(pcm);
    }
    fclose(f);
    onh_sound_report();
    onh_sound_close();
    printf("%u tracks, %u mismatches\n", header[2], failed);
    CHECK(!failed);
}

int main(int argc, char **argv) {
    if (argc == 3 && !strcmp(argv[1], "--fixture")) synthetic(argv[2]);
    else if (argc == 2) verify(argv[1]);
    else return 64;
    return 0;
}
