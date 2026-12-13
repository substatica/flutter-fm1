/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 flutter contributors */
/* A library WAV (a master tape, docs/DESIGN.md §3) as the stick streams it: its header read (the format, where its
 * samples are, its first loop), its frames made into the engine's mono int16 as they come off the stick, and where a
 * byte of it is on the stick (FatFs's fast-seek map). And the tapes the FM-1 writes (D3's format: a dub, app/dub.c):
 * their header and tail, and a master's rate halved for a slower tape speed. Portable C, no hardware and no C library:
 * the firmware (app/stick.c, app/dub.c) and the PC tests (tests/wav_test.c) build the same. Single-precision floats
 * and 32-bit integers only. */
#pragma once
#include <stdint.h>

enum { MW_OK = 0, MW_E_READ = -1, MW_E_NOTWAV = -2, MW_E_FORMAT = -3, MW_E_NODATA = -4 };

typedef struct {
    uint32_t data_off, data_len;                /* bytes: the samples' first in the file, and how many */
    uint32_t rate;                              /* frames a second */
    uint32_t len;                               /* frames (whole ones) */
    uint8_t ch, bits, fb;                       /* channels (1, 2), bits a sample (16, 24), bytes a frame */
    uint16_t tag;                               /* its format (an extensible one's subformat): 1 PCM; for a refusal's
                                                 * reason, kept even when it is refused (MW_E_FORMAT): 3 float, 0x55 MP3 */
    uint32_t loop[2];                           /* its smpl chunk's first loop, frames: start, end (the end's frame not
                                                 * in it); loop[1] 0: none */
} mw_info_t;

/* n bytes of the file at `at` into buf: 0, or < 0 */
typedef int (*mw_read_fn)(void *ctx, uint32_t at, void *buf, uint32_t n);

static uint32_t mw_u16(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8; }
static uint32_t mw_u32(const uint8_t *p) { return mw_u16(p) | mw_u16(p + 2) << 16; }
static int mw_id(const uint8_t *p, const char *id) { return p[0] == id[0] && p[1] == id[1] && p[2] == id[2] && p[3] == id[3]; }

/* the header of a file of `size` bytes, its chunks walked: 0 with w filled, or WAV_E_*. PCM (or extensible PCM),
 * 16 or 24 bits, mono or stereo, 8 to 192 kHz; a data chunk whose length is 0 or past the end (a recorder that never
 * went back to write it) runs to the file's end */
static int mw_parse(mw_read_fn rd, void *ctx, uint32_t size, mw_info_t *w)
{
    uint8_t b[40];
    uint32_t at = 12, len, fmt = 0;
    w->data_off = w->data_len = w->rate = w->len = 0;
    w->ch = w->bits = w->fb = 0;
    w->tag = 0;
    w->loop[0] = w->loop[1] = 0;
    if (size < 12u || rd(ctx, 0, b, 12) < 0)
        return MW_E_READ;
    if (!mw_id(b, "RIFF") || !mw_id(b + 8, "WAVE"))
        return MW_E_NOTWAV;
    while (at <= size - 8u && size >= 8u) {
        if (rd(ctx, at, b, 8) < 0)
            return MW_E_READ;
        len = mw_u32(b + 4);
        if (mw_id(b, "fmt ")) {
            uint32_t n = len < sizeof b ? len : (uint32_t)sizeof b, tag;
            if (n < 16u || at + 8u + n > size || rd(ctx, at + 8u, b, n) < 0)
                return MW_E_FORMAT;
            tag = mw_u16(b);
            if (tag == 0xFFFEu && n >= 26u)
                tag = mw_u16(b + 24);          /* (extensible: its subformat's first two bytes) */
            w->tag = (uint16_t)tag;
            w->ch = (uint8_t)mw_u16(b + 2);
            w->rate = mw_u32(b + 4);
            w->fb = (uint8_t)mw_u16(b + 12);
            w->bits = (uint8_t)mw_u16(b + 14);
            if (tag != 1u || (w->ch != 1u && w->ch != 2u) || (w->bits != 16u && w->bits != 24u) ||
                w->fb != w->ch * (w->bits / 8u) || w->rate < 8000u || w->rate > 192000u)
                return MW_E_FORMAT;
            fmt = 1;
        } else if (mw_id(b, "data") && !w->data_off) {
            w->data_off = at + 8u;
            w->data_len = len && len <= size - w->data_off ? len : size - w->data_off;
        } else if (mw_id(b, "smpl") && len >= 36u + 24u && at + 8u + 60u <= size) {
            if (rd(ctx, at + 8u + 28u, b, 4) < 0 || rd(ctx, at + 8u + 36u + 8u, b + 4, 8) < 0)
                return MW_E_READ;
            if (mw_u32(b) && mw_u32(b + 8) >= mw_u32(b + 4)) {   /* (its first loop: start, end inclusive) */
                w->loop[0] = mw_u32(b + 4);
                w->loop[1] = mw_u32(b + 8) + 1u;
            }
        }
        if (len > size - at - 8u)
            break;                              /* (a chunk past the end: the last) */
        at += 8u + len + (len & 1u);
    }
    if (!fmt)
        return MW_E_FORMAT;
    if (!w->data_off || w->data_len < w->fb)
        return MW_E_NODATA;
    w->len = w->data_len / w->fb;
    if (w->loop[1] > w->len || w->loop[1] <= w->loop[0])
        w->loop[0] = w->loop[1] = 0;            /* (a loop past the samples: none) */
    return MW_OK;
}

/* a frame at p as one int16: 24 bits cut to 16, two channels mixed (their mean) */
static int16_t mw_frame(const mw_info_t *w, const uint8_t *p)
{
    int32_t l, r;
    if (w->bits == 16u) {
        l = (int16_t)(p[0] | p[1] << 8);
        if (w->ch == 1u)
            return (int16_t)l;
        r = (int16_t)(p[2] | p[3] << 8);
    } else {
        l = (int16_t)(p[1] | p[2] << 8);
        if (w->ch == 1u)
            return (int16_t)l;
        r = (int16_t)(p[4] | p[5] << 8);
    }
    return (int16_t)((l + r) >> 1);
}

/* a frame split across two reads: its first bytes kept */
typedef struct {
    uint8_t b[8];
    uint8_t n;
} mw_carry_t;

/* n bytes of frames at p (a piece of the data: the frames in order) into samples at out: the samples made (at most
 * max). A frame cut off at the piece's end waits in c for the next piece */
static uint32_t mw_frames(const mw_info_t *w, mw_carry_t *c, const uint8_t *p, uint32_t n, int16_t *out, uint32_t max)
{
    uint32_t k = 0, m, i, fb = w->fb;
    while (n && k < max) {
        if (c->n || n < fb) {                   /* the frame split across pieces */
            while (n && c->n < fb) {
                c->b[c->n++] = *p++;
                n--;
            }
            if (c->n < fb)
                break;
            out[k++] = mw_frame(w, c->b);
            c->n = 0;
            continue;
        }
        m = n / fb;
        if (m > max - k)
            m = max - k;
        for (i = 0; i < m; i++, p += fb)
            out[k++] = mw_frame(w, p);
        n -= m * fb;
    }
    return k;
}

/* ------------------------------------------------------------------------ the tapes the FM-1 writes (D3) --- */
/* Mono 16-bit, its samples from byte MW_TAPE_DATA, the file a whole number of 4 KiB pages: a page of header (RIFF; fmt;
 * smpl, if it has a loop; JUNK to byte 4088; the data chunk's head), the samples, and a JUNK chunk to the end of their
 * last page (a page more if they leave it under 8 bytes) */
#define MW_TAPE_DATA 4096u

static void mw_put16(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v, p[1] = (uint8_t)(v >> 8); }
static void mw_put32(uint8_t *p, uint32_t v) { mw_put16(p, v), mw_put16(p + 2, v >> 16); }
static void mw_put_id(uint8_t *p, const char *id)
{
    uint32_t i;
    for (i = 0; i < 4u; i++)
        p[i] = (uint8_t)id[i];
}

static uint32_t mw_tape_pad(uint32_t len)       /* the bytes after len samples to the file's end */
{
    uint32_t pad = (4096u - len * 2u % 4096u) % 4096u;
    return pad && pad < 8u ? pad + 4096u : pad;
}
static uint32_t mw_tape_size(uint32_t len) { return MW_TAPE_DATA + len * 2u + mw_tape_pad(len); }   /* (len < 2^30) */

/* the header page (MW_TAPE_DATA bytes at h) of a tape of len samples at rate; its loop, samples (the end's not in it;
 * loop 0, or loop[1] 0: none) */
static void mw_tape_head(uint8_t *h, uint32_t len, uint32_t rate, const uint32_t *loop)
{
    uint32_t at = 12, i;
    for (i = 0; i < MW_TAPE_DATA; i++)
        h[i] = 0;
    mw_put_id(h, "RIFF");
    mw_put32(h + 4, mw_tape_size(len) - 8u);
    mw_put_id(h + 8, "WAVE");
    mw_put_id(h + at, "fmt ");
    mw_put32(h + at + 4, 16);
    mw_put16(h + at + 8, 1);                    /* PCM, mono, 16-bit */
    mw_put16(h + at + 10, 1);
    mw_put32(h + at + 12, rate);
    mw_put32(h + at + 16, rate * 2u);
    mw_put16(h + at + 20, 2);
    mw_put16(h + at + 22, 16);
    at += 24u;
    if (loop && loop[1] > loop[0] && loop[1] <= len) {   /* (computer samplers read its first loop, as mw_parse does) */
        mw_put_id(h + at, "smpl");
        mw_put32(h + at + 4, 60);
        mw_put32(h + at + 8 + 8, 1000000000u / rate);   /* (the sample period, ns) */
        mw_put32(h + at + 8 + 12, 60);          /* (its unity note: middle C) */
        mw_put32(h + at + 8 + 28, 1);
        mw_put32(h + at + 8 + 36 + 8, loop[0]);
        mw_put32(h + at + 8 + 36 + 12, loop[1] - 1u);   /* (the end's sample in it, in a smpl chunk) */
        at += 68u;
    }
    mw_put_id(h + at, "JUNK");
    mw_put32(h + at + 4, MW_TAPE_DATA - 8u - at - 8u);
    mw_put_id(h + MW_TAPE_DATA - 8u, "data");
    mw_put32(h + MW_TAPE_DATA - 4u, len * 2u);
}

/* the tail's bytes (the JUNK chunk's head after the samples) that fall in a page of the samples: 4096 bytes at p, the
 * page at byte `off` of them */
static void mw_tape_tail(uint8_t *p, uint32_t off, uint32_t len)
{
    uint8_t t[8];
    uint32_t pad = mw_tape_pad(len), at = len * 2u, i;
    if (!pad)
        return;
    mw_put_id(t, "JUNK");
    mw_put32(t + 4, pad - 8u);
    for (i = 0; i < 8u; i++)
        if (at + i >= off && at + i - off < 4096u)
            p[at + i - off] = t[i];
}

/* A rate halved (a slower tape speed's dub, D3): a half-band low-pass of 47 taps (a windowed sinc, Kaiser beta 7:
 * flat to 0.2 of the rate within 0.005 dB, -6 dB at 0.25, 70 dB down from 0.3, so nothing folds back below 0.2), and
 * every second sample kept. Output j is centred on input 2j, the samples before the first and after the last taken as
 * silence: n samples halve to (n + 1) / 2 once MW_HALF_C zeros have followed them, and a sample's place halves with it */
#define MW_HALF_N 47u
#define MW_HALF_C 23u
static const float MW_HALF_MID = 0.499998370f;
static const float MW_HALF_TAP[12] = {   /* taps 1, 3, .. 23 from the centre (the even ones 0), each side the same */
    3.163647824e-01f, -1.003918960e-01f, 5.453276605e-02f, -3.346181580e-02f, 2.113726790e-02f, -1.320480548e-02f,
    7.952764049e-03f, -4.513224768e-03f, 2.347405490e-03f, -1.070852067e-03f, 3.905109898e-04f, -8.208787184e-05f};
typedef struct {
    float d[2u * MW_HALF_N];                    /* the last MW_HALF_N samples, twice over: d[p ..] the oldest first */
    uint32_t p, c;                              /* the next one's place; samples taken (MW_HALF_C zeros before the first) */
} mw_half_t;

static void mw_half_init(mw_half_t *s)
{
    uint32_t i;
    for (i = 0; i < 2u * MW_HALF_N; i++)
        s->d[i] = 0.0f;
    s->p = 0;
    s->c = MW_HALF_C;
}

static int mw_half(mw_half_t *s, float x, float *y)   /* x taken: 1 with an output in *y, or 0 */
{
    const float *v;
    float a;
    uint32_t k;
    s->d[s->p] = s->d[s->p + MW_HALF_N] = x;
    s->p = s->p + 1u == MW_HALF_N ? 0u : s->p + 1u;
    if (++s->c < MW_HALF_N || ((s->c - MW_HALF_N) & 1u))
        return 0;
    v = s->d + s->p;                            /* (v[MW_HALF_C]: the input this output is centred on) */
    a = MW_HALF_MID * v[MW_HALF_C];
    for (k = 0; k < 12u; k++)
        a += MW_HALF_TAP[k] * (v[MW_HALF_C - 1u - 2u * k] + v[MW_HALF_C + 1u + 2u * k]);
    *y = a;
    return 1;
}

static int16_t mw_s16(float y)                  /* a filtered sample rounded and held to 16 bits */
{
    y += y >= 0.0f ? 0.5f : -0.5f;
    return (int16_t)(y >= 32767.0f ? 32767 : y <= -32768.0f ? -32768 : (int32_t)y);
}

/* FatFs's fast-seek map of a file (cltbl: its size, then runs of (clusters, first cluster), then 0), the volume's
 * first data sector (base) and sectors a cluster: the sector holding byte `at` of the file, and in *run how many
 * sectors go on from it in one piece; 0 past the map's end */
static uint32_t mw_sector(const uint32_t *map, uint32_t base, uint32_t csize, uint32_t at, uint32_t *run)
{
    uint32_t cl = at / 512u / csize, in = at / 512u % csize, ncl;
    const uint32_t *t = map + 1;
    for (;;) {
        ncl = *t++;
        if (!ncl)
            return 0;
        if (cl < ncl) {
            *run = (ncl - cl) * csize - in;
            return base + (t[0] + cl - 2u) * csize + in;
        }
        cl -= ncl;
        t++;
    }
}
