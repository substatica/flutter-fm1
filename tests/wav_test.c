/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 flutter contributors */
/* app/wav.h: library WAVs' headers (formats taken and refused, the data chunk and the first loop found wherever they
 * are), their frames made into mono int16 through pieces of any size, and a byte's sector through a fast-seek map */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../app/wav.h"

static uint8_t file[1 << 16];
static uint32_t fsize;

static int mem_read(void *ctx, uint32_t at, void *buf, uint32_t n)
{
    (void)ctx;
    if (at > fsize || n > fsize - at)
        return -1;
    memcpy(buf, file + at, n);
    return 0;
}

static void put16(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v, p[1] = (uint8_t)(v >> 8); }
static void put32(uint8_t *p, uint32_t v) { put16(p, v), put16(p + 2, v >> 16); }
static uint32_t chunk(uint32_t at, const char *id, uint32_t len)
{
    memcpy(file + at, id, 4);
    put32(file + at + 4, len);
    return at + 8u;
}

/* a WAV: ch channels of bits bits, n frames (the frame i's channel c: sample(i, c)); a LIST chunk (odd length) before
 * the data, the smpl chunk after it if loop_end; extensible if ext */
static int16_t sample(uint32_t i, uint32_t c) { return (int16_t)((i * 977u + c * 12345u) * 31u); }
static void make(uint32_t ch, uint32_t bits, uint32_t n, uint32_t rate, int ext, uint32_t loop_s, uint32_t loop_e)
{
    uint32_t at = 12, fb = ch * bits / 8u, i, c, flen = ext ? 40u : 16u;
    memset(file, 0, sizeof file);
    memcpy(file, "RIFF", 4);
    memcpy(file + 8, "WAVE", 4);
    at = chunk(at, "fmt ", flen);
    put16(file + at, ext ? 0xFFFEu : 1u);
    put16(file + at + 2, ch);
    put32(file + at + 4, rate);
    put32(file + at + 8, rate * fb);
    put16(file + at + 12, fb);
    put16(file + at + 14, bits);
    if (ext)
        put16(file + at + 24, 1u);
    at += flen;
    at = chunk(at, "LIST", 5) + 6u;             /* (odd: padded) */
    at = chunk(at, "data", n * fb);
    for (i = 0; i < n; i++)
        for (c = 0; c < ch; c++, at += bits / 8u) {
            uint32_t s = (uint16_t)sample(i, c);
            if (bits == 24u) {
                file[at] = (uint8_t)(i + c);    /* (the low byte, cut) */
                put16(file + at + 1, s);
            } else
                put16(file + at, s);
        }
    at += at & 1u;
    if (loop_e) {
        uint32_t p = chunk(at, "smpl", 60);
        put32(file + p + 28, 1);
        put32(file + p + 36 + 8, loop_s);
        put32(file + p + 36 + 12, loop_e - 1u);
        at = p + 60u;
    }
    put32(file + 4, at - 8u);
    fsize = at;
}

static int16_t want(const mw_info_t *w, uint32_t i)
{
    return w->ch == 1u ? sample(i, 0) : (int16_t)(((int32_t)sample(i, 0) + sample(i, 1)) >> 1);
}

int main(void)
{
    static const uint8_t CH[4] = {1, 2, 1, 2}, BITS[4] = {16, 16, 24, 24};
    mw_info_t w;
    uint32_t f, i, piece;
    for (f = 0; f < 4u; f++) {                  /* each format, its frames through pieces of every size 1 .. 40 */
        make(CH[f], BITS[f], 2000, f & 1u ? 48000u : 44100u, f == 3u, f ? 100u : 0u, f ? 1900u : 0u);
        assert(mw_parse(mem_read, 0, fsize, &w) == MW_OK);
        assert(w.ch == CH[f] && w.bits == BITS[f] && w.len == 2000u && w.rate == (f & 1u ? 48000u : 44100u));
        assert(f ? w.loop[0] == 100u && w.loop[1] == 1900u : !w.loop[1]);
        assert(w.data_off == 12u + 8u + (f == 3u ? 40u : 16u) + 8u + 6u + 8u);
        for (piece = 1; piece <= 40u; piece++) {
            static int16_t out[2000];
            mw_carry_t c = {{0}, 0};
            uint32_t at = 0, k = 0;
            while (at < w.data_len) {
                uint32_t n = w.data_len - at < piece ? w.data_len - at : piece;
                k += mw_frames(&w, &c, file + w.data_off + at, n, out + k, 2000u - k);
                at += n;
            }
            assert(k == 2000u && !c.n);
            for (i = 0; i < 2000u; i++)
                assert(out[i] == want(&w, i));
        }
    }
    make(2, 24, 10, 44100, 0, 0, 0);            /* refused: 8 bits, 3 channels, float, 4 kHz, no data, not a WAV */
    file[12 + 8 + 14] = 8;
    assert(mw_parse(mem_read, 0, fsize, &w) == MW_E_FORMAT);
    make(2, 16, 10, 44100, 0, 0, 0);
    file[12 + 8 + 2] = 3;
    assert(mw_parse(mem_read, 0, fsize, &w) == MW_E_FORMAT);
    make(1, 16, 10, 44100, 0, 0, 0);
    file[12 + 8] = 3;
    assert(mw_parse(mem_read, 0, fsize, &w) == MW_E_FORMAT);
    make(1, 16, 10, 4000, 0, 0, 0);
    assert(mw_parse(mem_read, 0, fsize, &w) == MW_E_FORMAT);
    make(1, 16, 10, 44100, 0, 0, 0);
    memcpy(file + 12 + 8 + 16 + 8 + 6, "dat ", 4);
    assert(mw_parse(mem_read, 0, fsize, &w) == MW_E_NODATA);
    make(1, 16, 10, 44100, 0, 0, 0);
    file[0] = 'X';
    assert(mw_parse(mem_read, 0, fsize, &w) == MW_E_NOTWAV);
    assert(mw_parse(mem_read, 0, 4, &w) == MW_E_READ);
    make(1, 16, 1000, 44100, 0, 0, 0);          /* a data chunk of length 0 (never written back): to the end */
    put32(file + 12 + 8 + 16 + 8 + 6 + 4, 0);
    assert(mw_parse(mem_read, 0, fsize, &w) == MW_OK && w.len == 1000u);
    make(1, 16, 1000, 44100, 0, 10, 1001);      /* a loop past the samples: none */
    assert(mw_parse(mem_read, 0, fsize, &w) == MW_OK && !w.loop[1]);

    {                                           /* the map: 3 clusters at 10, 2 at 50; 4 sectors a cluster, data at 1000 */
        static const uint32_t MAP[] = {6, 3, 10, 2, 50, 0};
        uint32_t run;
        assert(mw_sector(MAP, 1000, 4, 0, &run) == 1000u + 8u * 4u && run == 12u);
        assert(mw_sector(MAP, 1000, 4, 513, &run) == 1000u + 8u * 4u + 1u && run == 11u);
        assert(mw_sector(MAP, 1000, 4, 12u * 512u - 1u, &run) == 1000u + 10u * 4u + 3u && run == 1u);
        assert(mw_sector(MAP, 1000, 4, 12u * 512u, &run) == 1000u + 48u * 4u && run == 8u);
        assert(mw_sector(MAP, 1000, 4, 19u * 512u, &run) == 1000u + 49u * 4u + 3u && run == 1u);
        assert(mw_sector(MAP, 1000, 4, 20u * 512u, &run) == 0u);
    }
    puts("wav: headers (16/24-bit, mono/stereo, extensible, the loop, refusals), frames through pieces, the map: OK");
    return 0;
}
