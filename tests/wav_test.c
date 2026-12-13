/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 flutter contributors */
/* app/wav.h: library WAVs' headers (formats taken and refused, the data chunk and the first loop found wherever they
 * are), their frames made into mono int16 through pieces of any size, and a byte's sector through a fast-seek map;
 * the tapes the FM-1 writes (their header and tail, read back as a library WAV) and the half-band that halves a rate
 * (its length, where its samples fall, its pass and stop bands) */
#include <assert.h>
#include <math.h>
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
    {                                           /* a tape the FM-1 writes: its pages, read back as a library WAV */
        static const uint32_t LEN[] = {1, 2, 2044, 2045, 2047, 2048, 2049, 4092, 4096, 5000};
        uint32_t t, loop[2];
        for (t = 0; t < sizeof LEN / sizeof LEN[0] * 2u; t++) {
            uint32_t len = LEN[t / 2u], size = mw_tape_size(len), pg;
            loop[0] = len / 4u, loop[1] = len - len / 4u;
            assert(size % 4096u == 0u && size >= MW_TAPE_DATA + len * 2u + (len * 2u % 4096u ? 8u : 0u));
            assert(size <= sizeof file && size - MW_TAPE_DATA - len * 2u < 4096u + 8u);
            memset(file, 0xEE, sizeof file);    /* (what the stick had there: none of it may matter) */
            mw_tape_head(file, len, 22050, t & 1u ? loop : 0);
            for (pg = MW_TAPE_DATA; pg < size; pg += 4096u) {
                uint8_t *p = file + pg;
                for (i = 0; i < 2048u; i++) {
                    uint32_t k = (pg - MW_TAPE_DATA) / 2u + i;
                    put16(p + 2u * i, k < len ? (uint16_t)sample(k, 0) : 0u);
                }
                mw_tape_tail(p, pg - MW_TAPE_DATA, len);
            }
            fsize = size;
            assert(mw_parse(mem_read, 0, fsize, &w) == MW_OK);
            assert(w.ch == 1u && w.bits == 16u && w.rate == 22050u && w.len == len && w.data_off == MW_TAPE_DATA);
            assert(t & 1u && loop[1] > loop[0] ? w.loop[0] == loop[0] && w.loop[1] == loop[1] : !w.loop[1]);
            for (i = 0; i < len; i++)
                assert((int16_t)mw_u16(file + MW_TAPE_DATA + 2u * i) == sample(i, 0));
            if (size > MW_TAPE_DATA + len * 2u)  /* (the tail: a JUNK chunk to the end) */
                assert(!memcmp(file + MW_TAPE_DATA + len * 2u, "JUNK", 4) &&
                       mw_u32(file + MW_TAPE_DATA + len * 2u + 4u) == size - MW_TAPE_DATA - len * 2u - 8u);
            assert(mw_u32(file + 4) == size - 8u);
        }
    }
    {                                           /* the half-band */
        static float x[20000], y[10000];
        mw_half_t h;
        uint32_t n, m, j;
        float v, e, peak;
        for (n = 1; n <= 64u; n++) {            /* n samples, then MW_HALF_C zeros: (n + 1) / 2 out */
            mw_half_init(&h);
            for (i = m = 0; i < n + MW_HALF_C; i++)
                m += (uint32_t)mw_half(&h, i < n ? 1.0f : 0.0f, &v);
            assert(m == (n + 1u) / 2u);
        }
        for (j = 0; j < 4u; j++) {              /* an impulse at 2k: 0.5 at k alone; at 2k + 1: the first taps at k, k + 1 */
            uint32_t at = 40u + j;
            mw_half_init(&h);
            for (i = m = 0; i < 200u; i++)
                if (mw_half(&h, i == at ? 1000.0f : 0.0f, &v))
                    y[m++] = v;
            for (i = 0; i < m; i++) {
                float want = !(at & 1u) ? (i == at / 2u ? 1000.0f * MW_HALF_MID : 0.0f) :
                             i == at / 2u || i == at / 2u + 1u ? 1000.0f * MW_HALF_TAP[0] : y[i];
                assert(fabsf(y[i] - want) < 1e-3f);
            }
            if (at & 1u)
                assert(fabsf(y[at / 2u + 2u] - 1000.0f * MW_HALF_TAP[1]) < 1e-3f);
        }
        for (j = 0; j < 3u; j++) {              /* tones: 0.1 and 0.2 of the rate kept (0.01 dB), 0.3 and 0.4 gone (65 dB) */
            static const float F[3] = {0.1f, 0.2f, 0.3f};
            uint32_t k;
            for (k = 0; k < 2u; k++) {
                float f = k ? F[j] + 0.1f : F[j], in = 0.0f, out = 0.0f;
                mw_half_init(&h);
                for (i = 0; i < 20000u; i++)    /* (in doubles: a float's phase, so far on, would be noise itself) */
                    x[i] = (float)(10000.0 * sin(6.283185307179586 * (double)f * (double)i));
                for (i = m = 0; i < 20000u; i++)
                    if (mw_half(&h, x[i], &v))
                        y[m++] = v;
                for (i = 1000; i < 9000u; i++) {
                    in += x[2u * i] * x[2u * i];
                    out += y[i] * y[i];
                }
                e = 10.0f * log10f(out / in);
                if (f < 0.25f)
                    assert(fabsf(e) < 0.01f);
                else if (f >= 0.3f)
                    assert(e < -65.0f);
            }
        }
        mw_half_init(&h);                       /* a step of full scale: held to 16 bits round its overshoot */
        for (i = m = 0, peak = 0.0f; i < 400u; i++)
            if (mw_half(&h, i >= 100u ? 32767.0f : -32768.0f, &v)) {
                assert(mw_s16(v) >= -32768 && mw_s16(v) <= 32767);
                if (v > peak)
                    peak = v;
            }
        assert(peak > 32767.0f && mw_s16(peak) == 32767);
        assert(mw_s16(1.5f) == 2 && mw_s16(-1.5f) == -2 && mw_s16(0.49f) == 0 && mw_s16(-40000.0f) == -32768);
    }
    puts("wav: headers (16/24-bit, mono/stereo, extensible, the loop, refusals), frames through pieces, the map; the "
         "tapes written (header, tail) read back; the half-band (length, alignment, bands, held to 16 bits): OK");
    return 0;
}
