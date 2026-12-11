/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 murmur contributors
 * (flutter) Taken unchanged from murmur (github.com/substatica/murmur-fm1, tests/wav.h). */
/* Minimal WAV reading and writing for the PC tests: PCM 16 or 24 bit, mono or stereo, read as 24-bit stereo
 * (the FM-1 platform's format); written as 24-bit stereo. Not part of the firmware. */
#pragma once
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    int32_t *lr;      /* frames x 2, 24-bit */
    uint32_t frames;
    uint32_t rate;
} wav_t;

static uint32_t wav_u32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
static uint32_t wav_u16(const uint8_t *p) { return p[0] | p[1] << 8; }

/* 0 ok; -1 on error (message on stderr) */
static int wav_read(const char *path, wav_t *w)
{
    FILE *f = fopen(path, "rb");
    uint8_t *d;
    long len;
    uint32_t i = 12, ch = 0, bits = 0, fmt = 0;
    memset(w, 0, sizeof *w);
    if (!f) {
        fprintf(stderr, "wav: cannot open %s\n", path);
        return -1;
    }
    fseek(f, 0, SEEK_END);
    len = ftell(f);
    fseek(f, 0, SEEK_SET);
    d = malloc((size_t)len);
    if (!d || fread(d, 1, (size_t)len, f) != (size_t)len) {
        fclose(f);
        free(d);
        fprintf(stderr, "wav: cannot read %s\n", path);
        return -1;
    }
    fclose(f);
    if (len < 12 || memcmp(d, "RIFF", 4) || memcmp(d + 8, "WAVE", 4)) {
        free(d);
        fprintf(stderr, "wav: %s is not a WAV file\n", path);
        return -1;
    }
    while (i + 8u <= (uint32_t)len) {
        uint32_t sz = wav_u32(d + i + 4);
        const uint8_t *c = d + i + 8;
        if (i + 8u + sz > (uint32_t)len)
            sz = (uint32_t)len - i - 8u;
        if (!memcmp(d + i, "fmt ", 4) && sz >= 16u) {
            fmt = wav_u16(c);
            ch = wav_u16(c + 2);
            w->rate = wav_u32(c + 4);
            bits = wav_u16(c + 14);
            if (fmt == 0xFFFEu && sz >= 26u)
                fmt = wav_u16(c + 24);           /* WAVE_FORMAT_EXTENSIBLE: the sub-format */
        } else if (!memcmp(d + i, "data", 4)) {
            uint32_t bps = bits / 8u, n, k;
            if (fmt != 1u || (bits != 16u && bits != 24u) || (ch != 1u && ch != 2u)) {
                free(d);
                fprintf(stderr, "wav: %s: only PCM 16/24-bit mono/stereo (fmt %u, %u bits, %u ch)\n", path, fmt,
                        bits, ch);
                return -1;
            }
            n = sz / (bps * ch);
            w->lr = malloc(sizeof(int32_t) * 2u * (n ? n : 1u));
            w->frames = n;
            for (k = 0; k < n; k++) {
                int32_t s[2];
                uint32_t c2;
                for (c2 = 0; c2 < ch; c2++) {
                    const uint8_t *p = c + (k * ch + c2) * bps;
                    s[c2] = bits == 16u ? (int32_t)(int16_t)(p[0] | p[1] << 8) * 256
                                        : (int32_t)((uint32_t)p[0] << 8 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 24) >> 8;
                }
                w->lr[2u * k] = s[0];
                w->lr[2u * k + 1u] = ch == 2u ? s[1] : s[0];
            }
            free(d);
            return 0;
        }
        i += 8u + sz + (sz & 1u);
    }
    free(d);
    fprintf(stderr, "wav: %s has no data\n", path);
    return -1;
}

static void wav_put(uint8_t *p, uint32_t v, int n)
{
    while (n--) {
        *p++ = (uint8_t)v;
        v >>= 8;
    }
}

/* 24-bit stereo; samples clipped to 24 bits. 0 ok */
static int wav_write(const char *path, const int32_t *lr, uint32_t frames, uint32_t rate)
{
    FILE *f = fopen(path, "wb");
    uint8_t h[44];
    uint32_t i, data = frames * 6u;
    if (!f) {
        fprintf(stderr, "wav: cannot write %s\n", path);
        return -1;
    }
    memcpy(h, "RIFF", 4);
    wav_put(h + 4, 36u + data, 4);
    memcpy(h + 8, "WAVEfmt ", 8);
    wav_put(h + 16, 16, 4);
    wav_put(h + 20, 1, 2);
    wav_put(h + 22, 2, 2);
    wav_put(h + 24, rate, 4);
    wav_put(h + 28, rate * 6u, 4);
    wav_put(h + 32, 6, 2);
    wav_put(h + 34, 24, 2);
    memcpy(h + 36, "data", 4);
    wav_put(h + 40, data, 4);
    fwrite(h, 1, 44, f);
    for (i = 0; i < 2u * frames; i++) {
        int32_t v = lr[i] < -8388608 ? -8388608 : lr[i] > 8388607 ? 8388607 : lr[i];
        uint8_t b[3];
        wav_put(b, (uint32_t)v, 3);
        fwrite(b, 1, 3, f);
    }
    fclose(f);
    return 0;
}
