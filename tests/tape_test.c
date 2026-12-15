/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 flutter contributors */
/* The engine's tests on a PC: app/dsp (tape.c, fx.c) over a simulated drive (sim_drive.h). tests/run_tests.sh builds
 * and runs them under ASan/UBSan. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "tape.h"
#include "dsp.h"
#include "sim_drive.h"

#define RATE 44100.0f
#define BLOCK 256u

static tp_page_t pages[TP_DECKS * TP_SLOTS];
static int16_t echo_buf[1u << 15], verb_buf[FX_VERB_LEN];
static tp_engine_t E;
static sim_drive_t D;
static tp_io_t IO = {sim_start, sim_poll, &D};
static int fails, checks;

#define CHECK(c, ...)                                                                                                  \
    do {                                                                                                               \
        checks++;                                                                                                      \
        if (!(c)) {                                                                                                    \
            printf("FAIL %s:%d: ", __func__, __LINE__);                                                                \
            printf(__VA_ARGS__);                                                                                       \
            printf("\n");                                                                                              \
            fails++;                                                                                                   \
        }                                                                                                              \
    } while (0)

static int16_t pat(uint32_t i) { return (int16_t)((int32_t)((i * 7919u) % 30000u) - 15000); }

static void setup(uint32_t sectors, double bps, double overhead)
{
    sim_free(&D);
    sim_init(&D, sectors, bps, overhead);
    tp_init(&E, pages, RATE);
}

static tp_tape_t tape_at(uint32_t lba, uint32_t len, uint32_t rate, int writable)
{
    tp_tape_t t = {lba, len, rate, (uint8_t)writable};
    return t;
}

/* a deck playing plainly: no character, no motor, unity, centre, no splice fade */
static void plain(tp_params_t *p, float speed)
{
    tp_defaults(p);
    p->speed = speed;
    p->motor = 0.0f;
    p->level = 1.0f;
    p->fade = 0.0f;
    p->play = 1;
}

/* the render and the main loop together, frames at a time */
static void run(const int32_t *in, int32_t *out, uint32_t frames)
{
    static int32_t scratch[2 * BLOCK];
    uint32_t j = 0;
    while (j < frames) {
        uint32_t m = frames - j > BLOCK ? BLOCK : frames - j;
        tp_render(&E, in ? in + 2u * j : 0, out ? out + 2u * j : scratch, m);
        sim_advance(&D, &E, &IO, (double)m / RATE);
        j += m;
    }
}

static void sync_all(void)
{
    int guard = 0;
    tp_sync(&E, 1);
    while ((tp_dirty(&E) || E.busy) && guard++ < 1000000) {
        tp_stream(&E, &IO);
        D.now += 0.00025;
    }
    tp_sync(&E, 0);
}

static double hf_ratio(const int16_t *x, uint32_t n)   /* energy of the first difference over the energy */
{
    double a = 0.0, b = 0.0;
    uint32_t i;
    for (i = 1; i < n; i++) {
        double d = (double)x[i] - x[i - 1];
        a += d * d;
        b += (double)x[i] * x[i];
    }
    return b > 0.0 ? a / b : 0.0;
}

static double hf_ratio_out(const int32_t *lr, uint32_t n)
{
    double a = 0.0, b = 0.0;
    uint32_t i;
    for (i = 1; i < n; i++) {
        double d = (double)lr[2u * i] - lr[2u * i - 2u];
        a += d * d;
        b += (double)lr[2u * i] * lr[2u * i];
    }
    return b > 0.0 ? a / b : 0.0;
}

static uint32_t crossings16(const int16_t *x, uint32_t n)
{
    uint32_t i, c = 0;
    for (i = 1; i < n; i++)
        c += (x[i - 1] < 0) != (x[i] < 0);
    return c;
}

static uint32_t crossings_out(const int32_t *lr, uint32_t n)
{
    uint32_t i, c = 0;
    for (i = 1; i < n; i++)
        c += (lr[2u * i - 2u] < 0) != (lr[2u * i] < 0);
    return c;
}

/* ------------------------------------------------------------------------------------------------ playback --- */
static void test_play_exact(void)
{
    uint32_t len = 20000, lba = 1000, j, bad = 0;
    int32_t *out = malloc(sizeof(int32_t) * 2u * 3u * len);
    int16_t *t;
    tp_tape_t tape = tape_at(lba, len, 44100, 0);
    setup(65536, 1e6, 0.0005);
    t = sim_samples(&D, lba);
    for (j = 0; j < len; j++)
        t[j] = pat(j);
    tp_load(&E, 0, &tape, 0);
    plain(&E.deck[0].p, 1.0f);
    sim_settle(&D, &E, &IO);
    run(0, out, 3u * len);
    for (j = 0; j < 3u * len; j++)
        bad += out[2u * j] != pat(j % len) * 256 || out[2u * j + 1u] != pat(j % len) * 256;
    CHECK(bad == 0, "speed 1: %u frames differ from the tape", bad);
    CHECK(E.deck[0].underruns == 0, "underruns %u", E.deck[0].underruns);
    free(out);
}

static void test_reverse_and_half(void)
{
    uint32_t len = 20000, lba = 1000, j, bad = 0, n = 2u * len;
    int32_t *out = malloc(sizeof(int32_t) * 2u * n);
    int16_t *t;
    tp_tape_t tape = tape_at(lba, len, 44100, 0);
    setup(65536, 1e6, 0.0005);
    t = sim_samples(&D, lba);
    for (j = 0; j < len; j++)
        t[j] = pat(j);
    tp_load(&E, 0, &tape, 0);
    plain(&E.deck[0].p, -1.0f);
    sim_settle(&D, &E, &IO);
    run(0, out, n);
    for (j = 0; j < n; j++)
        bad += out[2u * j] != pat((len - j % len) % len) * 256;
    CHECK(bad == 0, "speed -1: %u frames differ from the tape backwards", bad);

    tp_load(&E, 0, &tape, 0);
    plain(&E.deck[0].p, 0.5f);
    sim_settle(&D, &E, &IO);
    run(0, out, n);
    for (bad = 0, j = 0; j < n; j += 2u)
        bad += out[2u * j] != pat((j / 2u) % len) * 256;
    CHECK(bad == 0, "speed 0.5: %u even frames differ from the tape", bad);
    CHECK(E.deck[0].underruns == 0, "underruns %u", E.deck[0].underruns);
    free(out);
}

static void test_loop_region(void)
{
    uint32_t len = 40000, lba = 2000, j, bad = 0, n = 20000;
    int32_t *out = malloc(sizeof(int32_t) * 2u * n);
    int16_t *t;
    tp_tape_t tape = tape_at(lba, len, 44100, 0);
    setup(65536, 1e6, 0.0005);
    t = sim_samples(&D, lba);
    for (j = 0; j < len; j++)
        t[j] = pat(j);
    tp_load(&E, 0, &tape, 1000);
    plain(&E.deck[0].p, 1.0f);
    E.deck[0].p.loop_start = 1000;
    E.deck[0].p.loop_end = 5000;
    sim_settle(&D, &E, &IO);
    run(0, out, n);
    for (j = 0; j < n; j++)
        bad += out[2u * j] != pat(1000u + j % 4000u) * 256;
    CHECK(bad == 0, "loop 1000..5000: %u frames off", bad);
    free(out);
}

static void test_splice_fade(void)
{
    /* a ramp tape: the loop point is a big step; the splice's crossfade makes it smaller */
    uint32_t len = 40000, lba = 2000, j, n = 16000, k;
    int32_t *out = malloc(sizeof(int32_t) * 2u * n);
    int16_t *t;
    int32_t jump[2] = {0, 0};
    tp_tape_t tape = tape_at(lba, len, 44100, 0);
    setup(65536, 1e6, 0.0005);
    t = sim_samples(&D, lba);
    for (j = 0; j < len; j++)
        t[j] = (int16_t)((int32_t)(j % 40000u) - 20000);
    for (k = 0; k < 2u; k++) {
        tp_load(&E, 0, &tape, 10000);
        plain(&E.deck[0].p, 1.0f);
        E.deck[0].p.loop_start = 10000;
        E.deck[0].p.loop_end = 14000;
        E.deck[0].p.fade = k ? 0.01f : 0.0f;
        sim_settle(&D, &E, &IO);
        run(0, out, n);
        for (j = 1; j < n; j++) {
            int32_t d = abs(out[2u * j] - out[2u * j - 2u]);
            if (d > jump[k])
                jump[k] = d;
        }
    }
    CHECK(jump[1] * 8 < jump[0], "the splice's biggest step: %d without a fade, %d with", jump[0], jump[1]);
    free(out);
}

/* --------------------------------------------------------------------------------------------- recording --- */
/* a seek to a page the cache does not hold: the head waits for it (no dropout), then lands where it was sent */
static void test_seek(void)
{
    uint32_t len = 200000, lba = 1000, j, to = 150000;
    int16_t *t;
    tp_tape_t tape = tape_at(lba, len, 44100, 0);
    setup(65536, 1e6, 0.003);                   /* 3 ms a command */
    t = sim_samples(&D, lba);
    for (j = 0; j < len; j++)
        t[j] = pat(j);
    tp_load(&E, 0, &tape, 0);
    plain(&E.deck[0].p, 1.0f);
    E.deck[0].p.fade = 0.01f;
    sim_settle(&D, &E, &IO);
    run(0, 0, 13230);                           /* 0.3 s */
    tp_seek(&E, 0, to);
    run(0, 0, 17640);                           /* 0.4 s */
    CHECK(E.deck[0].underruns == 0, "seek: %u underruns (the head should wait for the pages)", E.deck[0].underruns);
    CHECK(E.deck[0].seek < 0 && E.deck[0].pos >= (int32_t)to && E.deck[0].pos < (int32_t)(to + 17640u),
          "seek: the head at %d, sent to %u", (int)E.deck[0].pos, to);
}

/* a seek landing a few samples from its page's end (each way), on a slow drive: the head waits for the next page too,
 * so it does not run off the landing page before that comes in (a stick's pages come a few ms after they are asked) */
static void test_seek_edge(void)
{
    uint32_t len = 200000, lba = 1000, j, w;
    int16_t *t;
    tp_tape_t tape = tape_at(lba, len, 44100, 0);
    for (w = 0; w < 2u; w++) {
        int32_t to = w ? 74 * (int32_t)TP_PAGE + 3 : 74 * (int32_t)TP_PAGE - 6;   /* (s - 2 .. s + 2 on its page) */
        setup(65536, 1e6, 0.003);               /* 3 ms a command */
        t = sim_samples(&D, lba);
        for (j = 0; j < len; j++)
            t[j] = pat(j);
        tp_load(&E, 0, &tape, 0);
        plain(&E.deck[0].p, w ? -1.0f : 1.0f);
        E.deck[0].p.fade = 0.01f;
        if (w)
            tp_seek(&E, 0, 30000);
        sim_settle(&D, &E, &IO);
        run(0, 0, 13230);                       /* 0.3 s */
        tp_seek(&E, 0, (uint32_t)to);
        run(0, 0, 17640);                       /* 0.4 s */
        CHECK(E.deck[0].underruns == 0, "seek %s to %d, by its page's end: %u underruns (the next page first)",
              w ? "back" : "on", (int)to, E.deck[0].underruns);
        CHECK(E.deck[0].seek < 0 && (w ? E.deck[0].pos < to : E.deck[0].pos > to), "seek %s: the head at %d, sent to "
              "%d", w ? "back" : "on", (int)E.deck[0].pos, (int)to);
    }
}

/* two tapes of one level each, +10000 and -10000: a change between them is a swing of 2 x 2,560,000 in the mix */
static void two_tapes(tp_tape_t *a, tp_tape_t *b, uint32_t len, double overhead)
{
    uint32_t j;
    int16_t *x, *y;
    setup(65536, 1e6, overhead);
    *a = tape_at(1000, len, 44100, 0);
    *b = tape_at(9000, len, 44100, 0);
    x = sim_samples(&D, a->lba);
    y = sim_samples(&D, b->lba);
    for (j = 0; j < len; j++) {
        x[j] = 10000;
        y[j] = -10000;
    }
}

/* a change at once on a slow drive: the head waits for the new tape's pages (no dropout), then crosses onto it at its
 * loop's start with the splice's fade (no step) */
static void test_change_now(void)
{
    uint32_t j, n = 13230, at = 4410;
    int32_t *out = malloc(sizeof(int32_t) * 2u * n), step = 0;
    tp_tape_t a, b;
    two_tapes(&a, &b, 40000, 0.003);            /* 3 ms a command */
    tp_load(&E, 0, &a, 0);
    plain(&E.deck[0].p, 1.0f);
    E.deck[0].p.fade = 0.01f;
    sim_settle(&D, &E, &IO);
    run(0, out, at);
    tp_change(&E, 0, &b, TP_CHANGE_NOW, 5000, 30000);
    run(0, out + 2u * at, n - at);
    for (j = 1; j < n; j++) {
        int32_t s = abs(out[2u * j] - out[2u * j - 2u]);
        if (s > step)
            step = s;
    }
    CHECK(E.deck[0].next_on == TP_CHANGE_NONE && E.deck[0].tape.lba == b.lba, "change now: not on the new tape");
    CHECK(E.deck[0].underruns == 0, "change now: %u underruns (the head should wait for the pages)",
          E.deck[0].underruns);
    CHECK(out[2u * (n - 1u)] == -2560000, "change now: %d at the end, not the new tape's", out[2u * (n - 1u)]);
    CHECK(step < 128000, "change now: a step of %d (the crossfade should leave none over 1/40 of the swing)", step);
    CHECK(E.deck[0].pos >= 5000 && E.deck[0].pos < 5000 + (int32_t)(n - at), "change now: the head at %d, not on from "
          "5000", (int)E.deck[0].pos);
    free(out);
}

/* a change at once onto a loop starting a few samples from its page's end: the head waits for the next page too */
static void test_change_now_edge(void)
{
    tp_tape_t a, b;
    int32_t ls = 2 * (int32_t)TP_PAGE - 6;
    two_tapes(&a, &b, 40000, 0.003);            /* 3 ms a command */
    tp_load(&E, 0, &a, 0);
    plain(&E.deck[0].p, 1.0f);
    E.deck[0].p.fade = 0.01f;
    sim_settle(&D, &E, &IO);
    run(0, 0, 4410);
    tp_change(&E, 0, &b, TP_CHANGE_NOW, (uint32_t)ls, 30000);
    run(0, 0, 8820);
    CHECK(E.deck[0].next_on == TP_CHANGE_NONE && E.deck[0].tape.lba == b.lba, "change now by a page's end: not on the "
          "new tape");
    CHECK(E.deck[0].underruns == 0, "change now onto a loop from %d, by its page's end: %u underruns (the next page "
          "first)", (int)ls, E.deck[0].underruns);
}

/* a change as the head comes round: the old tape plays its loop out (its own ends, though the new tape's are set
 * meanwhile), and at the loop point the splice crosses onto the new tape at its loop's start, the old one its tail */
static void test_change_loop(void)
{
    uint32_t j, n = 4910, at = 1000, le = 4410, fade = 441, bad = 0;
    int32_t *out = malloc(sizeof(int32_t) * 2u * n), mid;
    tp_tape_t a, b;
    two_tapes(&a, &b, 40000, 0.0005);
    tp_load(&E, 0, &a, 0);
    plain(&E.deck[0].p, 1.0f);
    E.deck[0].p.fade = 0.01f;
    E.deck[0].p.loop_end = le;
    sim_settle(&D, &E, &IO);
    run(0, out, at);
    tp_change(&E, 0, &b, TP_CHANGE_LOOP, 1000, 3000);
    run(0, out + 2u * at, n - at);
    for (j = 0; j < le; j++)
        bad += out[2u * j] != 2560000;
    mid = out[2u * (le + fade / 2u)];
    CHECK(bad == 0, "change at the loop: %u frames off the old tape before its loop point", bad);
    CHECK(out[2u * le] > 2400000 && abs(mid) < 256000 && out[2u * (n - 1u)] == -2560000,
          "change at the loop: %d at the loop point, %d halfway through the fade, %d after it", out[2u * le], mid,
          out[2u * (n - 1u)]);
    CHECK(E.deck[0].next_on == TP_CHANGE_NONE && E.deck[0].tape.lba == b.lba && E.deck[0].pos == 1500,
          "change at the loop: the head at %d (1500 on the new tape)", (int)E.deck[0].pos);
    free(out);
}

/* a stopped tape is silent (the head hears the tape move), and a stop glides down to it */
static void test_standstill(void)
{
    uint32_t lba = 1000, j, loud = 0;
    int16_t *t;
    int32_t out[2u * BLOCK];
    tp_tape_t tape = tape_at(lba, 50000, 44100, 0);
    setup(65536, 1e6, 0.0005);
    t = sim_samples(&D, lba);
    for (j = 0; j < 50000u; j++)
        t[j] = 12000;                           /* a level the head would hold if it did not fade */
    tp_load(&E, 0, &tape, 1000);
    plain(&E.deck[0].p, 1.0f);
    E.deck[0].p.play = 0;
    sim_settle(&D, &E, &IO);
    run(0, out, BLOCK);
    for (j = 0; j < BLOCK; j++)
        loud += out[2u * j] != 0;
    CHECK(loud == 0, "a stopped deck: %u frames not silent", loud);
    E.deck[0].p.play = 1;
    E.deck[0].p.motor = 0.5f;
    run(0, 0, 44100);
    run(0, out, BLOCK);
    CHECK(out[2u * (BLOCK - 1u)] == 12000 * 256, "running at speed 1: %d, not unity", (int)out[2u * (BLOCK - 1u)]);
    E.deck[0].p.play = 0;
    run(0, 0, 44100);
    run(0, out, BLOCK);
    for (j = 0, loud = 0; j < BLOCK; j++)
        loud += out[2u * j] != 0;
    CHECK(loud == 0, "stopped by its motor: %u frames not silent", loud);
}

/* a stopped deck at its loop's start reads round to the loop's end (the Hermite's sample before it): END turned onto
 * pages not yet in (EDIT, a paused tape) is waited for in silence, not a dropout. Found on the FM-1's stick, where a
 * page takes milliseconds to come */
static void test_still_edge(void)
{
    uint32_t len = 200000, lba = 1000, j, i;
    int16_t *t;
    tp_tape_t tape = tape_at(lba, len, 44100, 0);
    setup(65536, 1e6, 0.003);                   /* 3 ms a command */
    t = sim_samples(&D, lba);
    for (j = 0; j < len; j++)
        t[j] = pat(j);
    plain(&E.deck[0].p, 1.0f);
    E.deck[0].p.play = 0;
    E.deck[0].p.loop_start = 0;
    E.deck[0].p.loop_end = 150000;
    tp_load(&E, 0, &tape, 0);
    sim_settle(&D, &E, &IO);
    run(0, 0, 4410);
    for (i = 0; i < 20u; i++) {                 /* END turned back a page at a time, 50 ms apart */
        E.deck[0].p.loop_end = 150000u - (i + 1u) * TP_PAGE;
        run(0, 0, 2205);
    }
    CHECK(E.deck[0].underruns == 0, "a stopped deck at its loop's start, END turned: %u underruns (silent: none)",
          E.deck[0].underruns);
    CHECK(E.deck[0].pos == 0, "a stopped deck: the head moved to %d", (int)E.deck[0].pos);
    E.deck[0].p.play = 1;                       /* playing, it still counts what it misses */
    run(0, 0, 44100);
    CHECK(E.deck[0].underruns == 0, "then playing: %u underruns", E.deck[0].underruns);
}

/* a level (or a send) changed between blocks glides across the next block: no step */
static void test_gain_glide(void)
{
    uint32_t lba = 1000, j, bad = 0;
    int16_t *t;
    int32_t out[2u * BLOCK], full = 12000 * 256, worst = 0;
    tp_tape_t tape = tape_at(lba, 50000, 44100, 0);
    setup(65536, 1e6, 0.0005);
    t = sim_samples(&D, lba);
    for (j = 0; j < 50000u; j++)
        t[j] = 12000;
    tp_load(&E, 0, &tape, 1000);
    plain(&E.deck[0].p, 1.0f);
    sim_settle(&D, &E, &IO);
    run(0, out, BLOCK);
    CHECK(out[0] == full, "just loaded: the first frame %d, not at the level at once (%d)", (int)out[0], (int)full);
    E.deck[0].p.level = 0.0f;
    run(0, out, BLOCK);
    for (j = 0; j < BLOCK; j++) {
        int32_t prev = j ? out[2u * (j - 1u)] : full, step = prev - out[2u * j];
        if (step < 0)
            bad++;                              /* it should only fall */
        if (step > worst)
            worst = step;
    }
    CHECK(bad == 0 && out[2u * (BLOCK - 1u)] == 0, "level to 0: %u rises, the last frame %d", bad,
          (int)out[2u * (BLOCK - 1u)]);
    CHECK(worst <= full / (int32_t)BLOCK + 2, "level to 0: a step of %d in one frame (a glide is %d)", (int)worst,
          (int)(full / (int32_t)BLOCK));
}

/* the filter: a sine through it settled (the last half second of one), as a share of the sine unfiltered */
static double filtered(float hz, float filter)
{
    uint32_t lba = 1000, len = 44100, j;
    int32_t *out = malloc(sizeof(int32_t) * 2u * len);
    int16_t *t;
    double sum = 0.0;
    tp_tape_t tape = tape_at(lba, len, 44100, 0);
    setup(65536, 1e6, 0.0005);
    t = sim_samples(&D, lba);
    for (j = 0; j < len; j++)
        t[j] = (int16_t)(12000.0 * sin(6.283185307 * hz * j / 44100.0));
    tp_load(&E, 0, &tape, 0);
    plain(&E.deck[0].p, 1.0f);
    E.deck[0].p.filter = filter;
    sim_settle(&D, &E, &IO);
    run(0, out, len);
    for (j = len / 2u; j < len; j++)
        sum += (double)out[2u * j] * out[2u * j];
    free(out);
    return sqrt(sum / (len / 2u)) / (12000.0 * 256.0 / sqrt(2.0));
}

static void test_filter(void)
{
    uint32_t lba = 1000, len = 44100, j, k;
    int32_t out[2u * BLOCK], prev = 0, worst = 0, worst_at = 0;
    float worst_f = 0.0f;
    int16_t *t;
    tp_tape_t tape = tape_at(lba, len, 44100, 0);
    double a = filtered(5000.0f, 0.0f), b = filtered(5000.0f, -1.0f), c = filtered(100.0f, 1.0f),
           d = filtered(100.0f, -0.5f), f = filtered(100.0f, 0.15f);
    CHECK(a > 0.98 && a < 1.02, "the filter at 0: 5 kHz at %.3f", a);
    CHECK(b < 0.05, "the filter closed (-1): 5 kHz still at %.3f", b);
    CHECK(c < 0.05, "the filter's high-pass at +1: 100 Hz still at %.3f", c);
    CHECK(d > 0.9 && d < 1.1, "the low-pass at -0.5 (~1.5 kHz): 100 Hz at %.3f", d);
    CHECK(f > 0.9 && f < 1.25, "the high-pass at +0.15 (~47 Hz, its resonance an octave up): 100 Hz at %.3f", f);
    /* turned from -0.3 through 0 to +0.3 and back, a step a block, on a 200 Hz sine: no click (a 200 Hz sine moves
     * at most 2.9 % of its height in a sample; the resonance can lift it to 1.36 times: 3.9 %) */
    setup(65536, 1e6, 0.0005);
    t = sim_samples(&D, lba);
    for (j = 0; j < len; j++)
        t[j] = (int16_t)(12000.0 * sin(6.283185307 * 200.0 * j / 44100.0));
    tp_load(&E, 0, &tape, 0);
    plain(&E.deck[0].p, 1.0f);
    E.deck[0].p.filter = -0.3f;
    sim_settle(&D, &E, &IO);
    run(0, 0, 8u * BLOCK);
    for (k = 0; k < 120u; k++) {
        float v = k < 60u ? -0.3f + 0.01f * (float)k : 0.3f - 0.01f * (float)(k - 60u);
        E.deck[0].p.filter = v > -0.005f && v < 0.005f ? 0.0f : v;
        run(0, out, BLOCK);
        for (j = 0; j < BLOCK; j++) {
            int32_t step = abs(out[2u * j] - prev);
            if ((k || j) && step > worst)
                worst = step, worst_at = (int32_t)(k * BLOCK + j), worst_f = E.deck[0].flt;
            prev = out[2u * j];
        }
    }
    CHECK(worst < (int32_t)(0.04 * 12000.0 * 256.0),
          "the filter turned through 0: a step of %.1f %% of the height (block %d, frame %d, the filter at %.4f)",
          100.0 * worst / (12000.0 * 256.0), worst_at / (int32_t)BLOCK, worst_at % (int32_t)BLOCK, worst_f);
}

static void test_record_exact(void)
{
    uint32_t len = 30000, lba = 4096, j, bad = 0;     /* 15 pages: more than the cache holds */
    int32_t *in = malloc(sizeof(int32_t) * 2u * len);
    int16_t *t;
    tp_tape_t tape = tape_at(lba, len, 44100, 1);
    setup(65536, 1e6, 0.0005);
    for (j = 0; j < len; j++)
        in[2u * j] = in[2u * j + 1u] = pat(j * 3u) * 256;
    tp_load(&E, 0, &tape, 0);
    plain(&E.deck[0].p, 1.0f);
    E.deck[0].p.rec_on = 1;
    E.deck[0].p.pre = 0.0f;
    E.deck[0].p.rec = 1.0f;
    sim_settle(&D, &E, &IO);
    run(in, 0, len);
    E.deck[0].p.rec_on = 0;
    E.deck[0].p.play = 0;
    run(0, 0, BLOCK);
    sync_all();
    t = sim_samples(&D, lba);
    for (j = 1; j < len; j++)
        bad += t[(j + len - 2u) % len] != pat(j * 3u);
    CHECK(bad == 0, "recorded at speed 1: %u samples differ from the input", bad);
    CHECK(E.deck[0].lost_writes == 0 && E.deck[0].underruns == 0, "lost writes %u, underruns %u",
          E.deck[0].lost_writes, E.deck[0].underruns);
    CHECK(tp_dirty(&E) == 0, "%u pages still dirty after the sync", tp_dirty(&E));
    free(in);
}

static void test_overdub_pre(void)
{
    uint32_t len = 30000, lba = 4096, j, bad = 0;
    int16_t *t;
    tp_tape_t tape = tape_at(lba, len, 44100, 1);
    setup(65536, 1e6, 0.0005);
    t = sim_samples(&D, lba);
    for (j = 0; j < len; j++)
        t[j] = 10000;
    tp_load(&E, 0, &tape, 0);
    plain(&E.deck[0].p, 1.0f);
    E.deck[0].p.rec_on = 1;
    E.deck[0].p.pre = 0.5f;
    E.deck[0].p.rec = 0.0f;
    sim_settle(&D, &E, &IO);
    run(0, 0, len);
    E.deck[0].p.rec_on = 0;
    run(0, 0, BLOCK);
    sync_all();
    for (j = 0; j < len; j++)
        bad += j != len - 2u && t[j] != 5000;
    CHECK(bad == 0, "one pass at PRE 0.5: %u samples not halved", bad);
}

/* a 441 Hz sine recorded at `speed` onto a tape at `rate`: its zero crossings on the tape, per tape second */
static double record_sine(float speed, uint32_t rate, int32_t **play_out, uint32_t *play_n)
{
    uint32_t len = 44100, lba = 4096, j, n = (uint32_t)((float)len / (speed * (float)rate / RATE)) - 400u;
    int32_t *in = malloc(sizeof(int32_t) * 2u * n);
    int16_t *t;
    tp_tape_t tape = tape_at(lba, len, rate, 1);
    double c;
    setup(65536, 1e6, 0.0005);
    for (j = 0; j < n; j++)
        in[2u * j] = in[2u * j + 1u] = (int32_t)(4000000.0 * sin(6.283185307 * 441.0 * j / RATE));
    tp_load(&E, 0, &tape, 0);
    plain(&E.deck[0].p, speed);
    E.deck[0].p.rec_on = 1;
    E.deck[0].p.pre = 0.0f;
    sim_settle(&D, &E, &IO);
    run(in, 0, n);
    E.deck[0].p.rec_on = 0;
    E.deck[0].p.play = 0;
    run(0, 0, BLOCK);
    sync_all();
    t = sim_samples(&D, lba);
    c = crossings16(t + 1000, len - 3000u) / 2.0 / ((len - 3000u) / (double)rate);
    if (play_out) {                             /* and played back at speed 1 */
        *play_n = 22050;
        *play_out = malloc(sizeof(int32_t) * 2u * *play_n);
        tp_load(&E, 0, &tape, 2000);
        plain(&E.deck[0].p, 1.0f);
        sim_settle(&D, &E, &IO);
        run(0, *play_out, *play_n);
    }
    free(in);
    return c;
}

static void test_record_speeds(void)
{
    int32_t *out;
    uint32_t n;
    double f;
    f = record_sine(0.5f, 44100, 0, 0);
    CHECK(fabs(f - 882.0) < 882.0 * 0.02, "recorded at half speed: %.1f Hz on the tape, not 882", f);
    f = record_sine(2.0f, 44100, 0, 0);
    CHECK(fabs(f - 220.5) < 220.5 * 0.02, "recorded at double speed: %.1f Hz on the tape, not 220.5", f);
    /* a tape at 7 1/2 ips (22.05 kHz): recorded and played at speed 1, the pitch is the input's */
    f = record_sine(1.0f, 22050, &out, &n);
    CHECK(fabs(f - 441.0) < 441.0 * 0.02, "on a 22.05 kHz tape: %.1f Hz on the tape, not 441", f);
    f = crossings_out(out, n) / 2.0 / (n / RATE);
    CHECK(fabs(f - 441.0) < 441.0 * 0.02, "a 22.05 kHz tape played back: %.1f Hz, not 441", f);
    free(out);
}

static void test_wear(void)
{
    uint32_t len = 30000, lba = 4096, j, pass;
    int16_t *t, *before = malloc(sizeof(int16_t) * len);
    tp_tape_t tape = tape_at(lba, len, 44100, 1);
    double r0, r1, e0 = 0.0, e1 = 0.0;
    uint32_t rng = 7;
    setup(65536, 1e6, 0.0005);
    t = sim_samples(&D, lba);
    for (j = 0; j < len; j++)
        t[j] = before[j] = (int16_t)(tp_noise(&rng) * 8000.0f);
    tp_load(&E, 0, &tape, 0);
    plain(&E.deck[0].p, 1.0f);
    E.deck[0].p.rec_on = 1;                     /* PRINT: nothing new on, the tape worn each pass */
    E.deck[0].p.pre = 1.0f;
    E.deck[0].p.rec = 0.0f;
    E.deck[0].p.wear = 1.0f;
    sim_settle(&D, &E, &IO);
    for (pass = 0; pass < 5u; pass++)
        run(0, 0, len);
    E.deck[0].p.rec_on = 0;
    run(0, 0, BLOCK);
    sync_all();
    r0 = hf_ratio(before, len);
    r1 = hf_ratio(t, len);
    for (j = 0; j < len; j++) {
        e0 += (double)before[j] * before[j];
        e1 += (double)t[j] * t[j];
    }
    CHECK(r1 < 0.5 * r0, "five worn passes: high-frequency ratio %.3f, from %.3f", r1, r0);
    CHECK(e1 > 0.02 * e0 && e1 < e0, "five worn passes: energy %.3g, from %.3g", e1, e0);
    free(before);
}

/* ------------------------------------------------------------------------------------------- character --- */
static void test_character(void)
{
    uint32_t len = 44100, lba = 4096, j, n = 22050;
    int32_t *a = malloc(sizeof(int32_t) * 2u * n), *b = malloc(sizeof(int32_t) * 2u * n);
    int16_t *t;
    tp_tape_t tape = tape_at(lba, len, 44100, 0);
    uint32_t rng = 9;
    int32_t pos;
    setup(65536, 1e6, 0.0005);
    t = sim_samples(&D, lba);
    for (j = 0; j < len; j++)
        t[j] = (int16_t)(tp_noise(&rng) * 8000.0f);
    /* AGE dulls */
    tp_load(&E, 0, &tape, 0);
    plain(&E.deck[0].p, 1.0f);
    sim_settle(&D, &E, &IO);
    run(0, a, n);
    tp_load(&E, 0, &tape, 0);
    E.deck[0].p.age = 1.0f;
    sim_settle(&D, &E, &IO);
    run(0, b, n);
    CHECK(hf_ratio_out(b, n) < 0.3 * hf_ratio_out(a, n), "AGE 1: high-frequency ratio %.3f, clean %.3f",
          hf_ratio_out(b, n), hf_ratio_out(a, n));
    /* WOW and FLUTTER wobble the speed, but only by a little on average */
    tp_load(&E, 0, &tape, 0);
    plain(&E.deck[0].p, 1.0f);
    E.deck[0].p.wow = 1.0f;
    E.deck[0].p.flutter = 1.0f;
    sim_settle(&D, &E, &IO);
    run(0, b, n);
    pos = E.deck[0].pos;
    CHECK(abs(pos - (int32_t)n) < (int32_t)(n / 50u) && pos != (int32_t)n, "WOW and FLUTTER 1: the head at %d after %u",
          pos, n);
    /* SAT keeps the level bounded */
    tp_load(&E, 0, &tape, 0);
    plain(&E.deck[0].p, 1.0f);
    E.deck[0].p.sat = 1.0f;
    sim_settle(&D, &E, &IO);
    run(0, b, n);
    for (j = 0; j < n; j++)
        if (abs(b[2u * j]) > 8388607)
            break;
    CHECK(j == n, "SAT 1: out of range at %u", j);
    free(a);
    free(b);
}

static void test_motor(void)
{
    uint32_t len = 200000, lba = 4096;
    tp_tape_t tape = tape_at(lba, len, 44100, 0);
    int32_t p0;
    setup(65536, 1e6, 0.0005);
    tp_load(&E, 0, &tape, 0);
    plain(&E.deck[0].p, 1.0f);
    E.deck[0].p.motor = 0.5f;
    sim_settle(&D, &E, &IO);
    run(0, 0, 22050);
    CHECK(fabsf(E.deck[0].speed - 1.0f) < 1e-6f, "the motor's speed %.3f after 0.5 s", E.deck[0].speed);
    E.deck[0].p.play = 0;                       /* tape stop */
    run(0, 0, 11025);
    CHECK(fabsf(E.deck[0].speed - 0.5f) < 0.03f, "0.25 s after stop: speed %.3f", E.deck[0].speed);
    run(0, 0, 15000);
    p0 = E.deck[0].pos;
    run(0, 0, 4410);
    CHECK(E.deck[0].speed == 0.0f && E.deck[0].pos == p0, "stopped: speed %.3f, the head moved %d",
          E.deck[0].speed, E.deck[0].pos - p0);
    /* turned round under a slow motor: the pages follow the way the tape still moves, then the new way */
    tp_load(&E, 0, &tape, 100000);
    E.deck[0].p.play = 1;
    E.deck[0].p.motor = 0.0f;
    sim_settle(&D, &E, &IO);
    run(0, 0, 4410);
    E.deck[0].p.motor = 1.5f;
    E.deck[0].p.speed = -1.0f;
    run(0, 0, 4u * 44100u);
    CHECK(E.deck[0].underruns == 0 && E.deck[0].speed == -1.0f, "turned round: %u underruns, speed %.3f",
          E.deck[0].underruns, E.deck[0].speed);
}

/* ------------------------------------------------------------------------------------------- streaming --- */
/* four decks of a minute each, at `speed`, one of them recording; the drive's speed and stalls given */
static void four_decks(double bps, double overhead, double stall_p, double stall_s, float speed, int record,
                       uint32_t *under, uint32_t *lost, double *busy)
{
    uint32_t k, len = 44100u * 60u, frames = 44100u * 20u;
    int32_t *in = calloc(2u * BLOCK, sizeof(int32_t));
    setup(4u * 2u * len / 512u + 4096u, bps, overhead);
    D.stall_p = stall_p;
    D.stall_s = stall_s;
    for (k = 0; k < TP_DECKS; k++) {
        tp_tape_t tape = tape_at(1024u + k * (2u * len / 512u + 64u), len, 44100, record && k == 0);
        tp_load(&E, k, &tape, k * 5000u);
        plain(&E.deck[k].p, speed);
        E.deck[k].p.pan = (float)k / 3.0f;
        E.deck[k].p.loop_end = len - k * 7919u;   /* four different lengths, as Eno's loops */
        if (record && k == 0) {
            E.deck[k].p.rec_on = 1;
            E.deck[k].p.pre = 0.8f;
        }
    }
    sim_settle(&D, &E, &IO);
    for (k = 0; k < frames; k += BLOCK) {
        uint32_t j;
        for (j = 0; j < BLOCK; j++)
            in[2u * j] = in[2u * j + 1u] = (int32_t)(1000000.0f * tp_sin((float)(k + j) * 0.01f));
        tp_render(&E, in, in, BLOCK);
        sim_advance(&D, &E, &IO, BLOCK / RATE);
    }
    *under = *lost = 0;
    for (k = 0; k < TP_DECKS; k++) {
        *under += E.deck[k].underruns;
        *lost += E.deck[k].lost_writes;
    }
    *busy = D.busy_time / (frames / RATE);
    free(in);
}

static void test_streaming(void)
{
    uint32_t under, lost;
    double busy;
    four_decks(800e3, 0.001, 0.0, 0.0, 1.0f, 0, &under, &lost, &busy);
    printf("  four decks at 1x, 800 KB/s, 1 ms a command: %u underruns, the drive %.0f%% busy\n", under, busy * 100.0);
    CHECK(under == 0, "four decks at 1x on an 800 KB/s drive: %u underruns", under);
    four_decks(800e3, 0.001, 0.03, 0.15, 1.0f, 1, &under, &lost, &busy);
    printf("  ... one recording, 3%% of writes stalling 150 ms: %u underruns, %u lost writes, %.0f%% busy\n", under,
           lost, busy * 100.0);
    CHECK(under == 0 && lost == 0, "four decks, one recording, with stalls: %u underruns, %u lost writes", under, lost);
    four_decks(800e3, 0.001, 0.0, 0.0, 2.0f, 0, &under, &lost, &busy);
    printf("  four decks at 2x, 800 KB/s: %u underrun blocks (%.0f%% busy) [measured, not checked]\n", under,
           busy * 100.0);
    four_decks(150e3, 0.001, 0.0, 0.0, 1.0f, 0, &under, &lost, &busy);
    printf("  four decks at 1x, 150 KB/s: %u underrun blocks [too slow: dropouts, no harm]\n", under);
    CHECK(under > 0, "a 150 KB/s drive cannot keep four decks: expected dropouts");
}

/* ------------------------------------------------------------------------------------------------- fx --- */
static void test_echo(void)
{
    static float bus_e[BLOCK], bus_v[BLOCK], l[BLOCK], r[BLOCK];
    fx_params_t p;
    uint32_t j, k, peak_at = 0, second_at = 0, t0 = 2u * 44100u, total = 3u * 44100u;   /* (2 s: TIME's glide) */
    float peak = 0.0f, second = 0.0f, mx = 0.0f;
    fx_defaults(&p);
    fx_init(echo_buf, 15, verb_buf, RATE);
    p.echo_time = 0.1f;
    p.echo_fdbk = 0.5f;
    p.echo_wobble = 0.0f;
    p.echo_drive = 0.0f;
    p.echo_tone = 1.0f;
    p.echo_level = 1.0f;
    p.echo_verb = 0.0f;
    p.verb_level = 0.0f;
    for (k = 0; k < total; k += BLOCK) {
        for (j = 0; j < BLOCK; j++) {
            bus_e[j] = (k + j >= t0 && k + j < t0 + 2u) ? 4000000.0f : 0.0f;
            bus_v[j] = l[j] = r[j] = 0.0f;
        }
        fx_process(&p, bus_e, bus_v, 0, 0, l, r, BLOCK);
        for (j = 0; j < BLOCK; j++) {
            float v = fabsf(l[j]);
            uint32_t at = k + j - t0;
            if (k + j < t0)
                continue;
            if (at > 1000u && at < 6000u && v > peak)
                peak = v, peak_at = at;
            if (at > 6000u && at < 11000u && v > second)
                second = v, second_at = at;
        }
    }
    CHECK(abs((int)peak_at - 4410) < 12, "the first echo at %u, not 4410", peak_at);
    CHECK(abs((int)second_at - 8820) < 24 && second < peak && second > 0.2f * peak,
          "the second echo at %u (%.0f against %.0f)", second_at, second, peak);
    /* runaway: FDBK 1, all heads, driven, wobbling, noise in for a second, then 9 s on its own: bounded */
    fx_init(echo_buf, 15, verb_buf, RATE);
    p.echo_fdbk = 1.0f;
    p.echo_drive = 1.0f;
    p.echo_wobble = 1.0f;
    p.echo_heads = 7u;
    p.echo_verb = 1.0f;
    p.verb_level = 1.0f;
    p.verb_decay = 1.0f;
    {
        uint32_t rng = 3;
        for (k = 0; k < 10u * 44100u; k += BLOCK) {
            for (j = 0; j < BLOCK; j++) {
                bus_e[j] = k < 44100u ? tp_noise(&rng) * 8000000.0f : 0.0f;
                bus_v[j] = l[j] = r[j] = 0.0f;
            }
            fx_process(&p, bus_e, bus_v, 0, 0, l, r, BLOCK);
            for (j = 0; j < BLOCK; j++) {
                if (!(fabsf(l[j]) <= mx))
                    mx = isnan(l[j]) ? 1e30f : fabsf(l[j]);
            }
        }
    }
    CHECK(mx < 4.0f * 8388608.0f && mx > 0.0f, "the echo running away peaked at %.3g", mx);
}

static void test_reverb(void)
{
    static float bus_e[BLOCK], bus_v[BLOCK], l[BLOCK], r[BLOCK];
    fx_params_t p;
    uint32_t j, k;
    double early = 0.0, late = 0.0;
    fx_defaults(&p);
    fx_init(0, 0, verb_buf, RATE);
    p.verb_level = 1.0f;
    p.verb_decay = 0.5f;
    for (k = 0; k < 3u * 44100u; k += BLOCK) {
        for (j = 0; j < BLOCK; j++) {
            bus_e[j] = 0.0f;
            bus_v[j] = (k + j < 64u) ? 4000000.0f : 0.0f;
            l[j] = r[j] = 0.0f;
        }
        fx_process(&p, bus_e, bus_v, 0, 0, l, r, BLOCK);
        for (j = 0; j < BLOCK; j++) {
            uint32_t at = k + j;
            if (at >= 4410u && at < 22050u)
                early += (double)l[j] * l[j];
            if (at >= 88200u)
                late += (double)l[j] * l[j];
        }
    }
    CHECK(early > 0.0 && late < 0.01 * early, "the reverb's tail: %.3g early, %.3g late", early, late);
}

/* the chorus and the flanger: an impulse comes back within their delays; left and right differ; a flanger at full
 * feedback stays bounded; a send gone quiet for a second rests (silent, its line cleared) */
static void test_chorus_flanger(void)
{
    static float bus[BLOCK], l[BLOCK], r[BLOCK];
    fx_params_t p;
    uint32_t j, k, first_c = 0, first_f = 0, after = 0;
    float mx = 0.0f;
    double lr = 0.0;
    fx_defaults(&p);
    fx_init(0, 0, 0, RATE);
    p.flange_fdbk = 0.0f;
    for (k = 0; k < 44100u; k += BLOCK) {      /* the chorus: an impulse at 0.1 s */
        for (j = 0; j < BLOCK; j++) {
            bus[j] = k + j == 4410u ? 4000000.0f : 0.0f;
            l[j] = r[j] = 0.0f;
        }
        fx_process(&p, 0, 0, bus, 0, l, r, BLOCK);
        for (j = 0; j < BLOCK; j++) {
            if (!first_c && (l[j] != 0.0f || r[j] != 0.0f))
                first_c = k + j;
            lr += fabs((double)l[j] - r[j]);
        }
    }
    CHECK(first_c >= 4410u + 300u && first_c <= 4410u + 870u, "the chorus's first sound at +%d samples",
          (int)first_c - 4410);
    CHECK(lr > 0.0, "the chorus: left and right the same");
    fx_init(0, 0, 0, RATE);
    for (k = 0; k < 44100u; k += BLOCK) {      /* the flanger: an impulse, then its repeats */
        for (j = 0; j < BLOCK; j++) {
            bus[j] = k + j == 4410u ? 4000000.0f : 0.0f;
            l[j] = r[j] = 0.0f;
        }
        fx_process(&p, 0, 0, 0, bus, l, r, BLOCK);
        for (j = 0; j < BLOCK; j++)
            if (!first_f && l[j] != 0.0f)
                first_f = k + j;
    }
    CHECK(first_f >= 4410u + 10u && first_f <= 4410u + 360u, "the flanger's first sound at +%d samples",
          (int)first_f - 4410);
    /* full feedback, deep and fast, noise for a second, then 3 s of nothing: bounded, then resting */
    fx_init(0, 0, 0, RATE);
    p.flange_fdbk = p.flange_depth = p.flange_rate = p.flange_level = 1.0f;
    p.chorus_depth = p.chorus_rate = p.chorus_level = 1.0f;
    {
        uint32_t rng = 5;
        for (k = 0; k < 4u * 44100u; k += BLOCK) {
            for (j = 0; j < BLOCK; j++) {
                bus[j] = k < 44100u ? tp_noise(&rng) * 8000000.0f : 0.0f;
                l[j] = r[j] = 0.0f;
            }
            fx_process(&p, 0, 0, bus, bus, l, r, BLOCK);
            for (j = 0; j < BLOCK; j++) {
                if (!(fabsf(l[j]) <= mx))
                    mx = isnan(l[j]) ? 1e30f : fabsf(l[j]);
                after += k > 3u * 44100u && (l[j] != 0.0f || r[j] != 0.0f);
            }
        }
    }
    CHECK(mx < 4.0f * 8388608.0f && mx > 0.0f, "the chorus and the flanger at full peaked at %.3g", mx);
    CHECK(after == 0, "resting: %u frames not silent 2 s after the sends stopped", after);
}

/* the engine with the send effects, end to end: a deck's sends come back in the mix */
static void test_sends(void)
{
    uint32_t len = 44100, lba = 4096, j, n = 44100;
    int32_t *a = malloc(sizeof(int32_t) * 2u * n), *b = malloc(sizeof(int32_t) * 2u * n);
    int16_t *t;
    tp_tape_t tape = tape_at(lba, len, 44100, 0);
    double diff = 0.0;
    uint32_t loud = 0;
    setup(65536, 1e6, 0.0005);
    t = sim_samples(&D, lba);
    for (j = 0; j < len; j++)
        t[j] = j < 2000u ? pat(j) : 0;         /* a burst, then silence: the tail is the effects' */
    tp_fx_init(&E, echo_buf, 15, verb_buf);
    tp_load(&E, 0, &tape, 0);
    plain(&E.deck[0].p, 1.0f);
    sim_settle(&D, &E, &IO);
    run(0, a, n);
    tp_load(&E, 0, &tape, 0);
    E.deck[0].p.echo = 1.0f;
    E.deck[0].p.verb = 1.0f;
    sim_settle(&D, &E, &IO);
    run(0, b, n);
    for (j = 4000; j < n; j++) {
        loud += a[2u * j] != 0;
        diff += fabs((double)b[2u * j]);
    }
    CHECK(loud == 0, "no sends: %u frames after the burst not silent", loud);
    CHECK(diff > 0.0, "with sends: no echo or reverb after the burst");
    tp_load(&E, 0, &tape, 0);
    E.deck[0].p.echo = E.deck[0].p.verb = 0.0f;
    E.fx.echo_level = E.fx.verb_level = 0.0f;   /* (the last run's echoes and reverb still going round) */
    E.deck[0].p.chorus = 1.0f;
    E.deck[0].p.flange = 1.0f;
    sim_settle(&D, &E, &IO);
    run(0, b, n);
    for (diff = 0.0, j = 2100; j < 3000u; j++)
        diff += fabs((double)b[2u * j]);
    CHECK(diff > 0.0, "with the chorus and the flanger: nothing after the burst");
    for (loud = 0, j = 44100u / 2u; j < n; j++)
        loud += b[2u * j] != 0;
    CHECK(loud == 0, "the chorus and the flanger: %u frames not silent half a second on", loud);
    free(a);
    free(b);
}

/* -------------------------------------------------------------------------------------- the lock, REWIND ALL --- */
/* four tapes of other lengths and rates, each deck with a loop of its own and a ratio (one backwards) */
#define LK_N 4u
static const uint32_t lk_lba[LK_N] = {1000, 3000, 5000, 7000};
static const uint32_t lk_len[LK_N] = {264600, 145530, 110250, 129600};   /* 6 s, 3.3 s, 5 s at 22,050, 2.7 s at 48k */
static const uint32_t lk_rate[LK_N] = {44100, 44100, 22050, 48000};
static const uint32_t lk_ls[LK_N] = {44100, 0, 11025, 4800}, lk_le[LK_N] = {220500, 0, 88200, 124800};
static const float lk_ratio[LK_N] = {1.0f, 0.5f, -0.75f, 1.5f};

static uint32_t secs(float s) { return (uint32_t)(s * RATE / (float)BLOCK) * BLOCK; }   /* whole blocks */

static void lk_setup(double bps, double overhead)
{
    uint32_t k, j;
    setup(65536, bps, overhead);
    for (k = 0; k < LK_N; k++) {
        tp_tape_t t = tape_at(lk_lba[k], lk_len[k], lk_rate[k], 0);
        int16_t *x = sim_samples(&D, t.lba);
        for (j = 0; j < t.len; j++)
            x[j] = pat(j + 977u * k);
        plain(&E.deck[k].p, lk_ratio[k]);
        E.deck[k].p.ratio = lk_ratio[k];
        E.deck[k].p.loop_start = lk_ls[k];
        E.deck[k].p.loop_end = lk_le[k];
        E.deck[k].p.fade = 0.01f;
        tp_load(&E, k, &t, lk_ls[k] + 1000u);
    }
}

static void lk_lock(float speed, float motor)
{
    E.lock.speed = speed;
    E.lock.motor = motor;
    E.lock.play = 1;
    E.lock.on = 1;
}

/* a model of each held deck's place, in doubles: moved on by the transport as the engine reports it (its speed at each
 * block's start and end), from where the engine first holds the deck; across a tape change, mapped onto the new tape
 * as far into its loop (by the rates). The largest distances (tape samples) of the engine's place and of its head */
typedef struct {
    double place[LK_N], rate[LK_N], err_place[LK_N], err_head[LK_N];
    int32_t ls[LK_N], le[LK_N];
    uint32_t lba[LK_N], changed[LK_N], blocks;
    uint8_t on[LK_N];
} lk_model_t;

static double lk_wrap(double x, double ls, double l)
{
    x = fmod(x - ls, l);
    return ls + (x < 0.0 ? x + l : x);
}

static double lk_dist(double a, double b, double l)   /* |a - b| round a loop of l */
{
    double x = fmod(a - b, l);
    if (x > 0.5 * l)
        x -= l;
    else if (x < -0.5 * l)
        x += l;
    return fabs(x);
}

static void lk_run(lk_model_t *m, uint32_t frames)
{
    static int32_t out[2 * BLOCK];
    uint32_t j, k;
    for (j = 0; j < frames; j += BLOCK, m->blocks++) {
        tp_render(&E, 0, out, BLOCK);
        sim_advance(&D, &E, &IO, (double)BLOCK / RATE);
        for (k = 0; k < LK_N; k++) {
            tp_deck_t *d = &E.deck[k];
            double l = (double)(d->lk_le - d->lk_ls), eng = d->lk_pos + (double)d->lk_frac, head, x;
            if (!E.lock.on || !d->lk_on) {
                m->on[k] = 0;
                continue;
            }
            if (!m->on[k]) {
                m->place[k] = eng;
            } else {
                if (d->tape.lba != m->lba[k]) {   /* a change: as far into the new loop */
                    m->place[k] = lk_wrap(d->lk_ls + (m->place[k] - m->ls[k]) * d->tape.rate / m->rate[k], d->lk_ls, l);
                    m->changed[k] = m->blocks;
                }
                m->place[k] += (double)d->p.ratio * d->tape.rate / RATE * BLOCK * 0.5 * ((double)E.lk_v0 + E.lk_v);
                m->place[k] = lk_wrap(m->place[k], d->lk_ls, l);
                head = d->pos + d->frac / 65536.0;
                x = lk_dist(eng, m->place[k], l);
                m->err_place[k] = x > m->err_place[k] ? x : m->err_place[k];
                x = lk_dist(head, m->place[k], l);
                m->err_head[k] = x > m->err_head[k] ? x : m->err_head[k];
            }
            m->on[k] = 1;
            m->lba[k] = d->tape.lba;
            m->rate[k] = d->tape.rate;
            m->ls[k] = d->lk_ls;
            m->le[k] = d->lk_le;
        }
    }
}

/* REWIND ALL: every deck to its loop's start (its end, backwards), all in one block, once all their pages are in; on
 * their own, and locked */
static void test_rewind_all(void)
{
    uint32_t k, b, lock, went[LK_N];
    int32_t at[LK_N];
    for (lock = 0; lock < 2u; lock++) {
        lk_setup(2e6, 0.003);
        if (lock)
            lk_lock(1.0f, 0.3f);
        sim_settle(&D, &E, &IO);
        run(0, 0, secs(1.5f));
        tp_rewind(&E);
        for (k = 0; k < LK_N; k++)
            went[k] = ~0u;
        for (b = 0; b < 100u; b++) {
            run(0, 0, BLOCK);
            for (k = 0; k < LK_N; k++)
                if (went[k] == ~0u && E.deck[k].seek == -1) {
                    went[k] = b;
                    at[k] = E.deck[k].pos;
                }
        }
        for (k = 0; k < LK_N; k++) {
            tp_deck_t *d = &E.deck[k];
            int32_t ls = (int32_t)lk_ls[k], le = lk_le[k] ? (int32_t)lk_le[k] : (int32_t)lk_len[k],
                    go = lk_ratio[k] > 0.0f ? at[k] - ls : le - 1 - at[k],
                    most = (int32_t)(fabsf(lk_ratio[k]) * (float)lk_rate[k] / RATE * (float)BLOCK) + 2;
            CHECK(went[k] == went[0] && went[k] <= (uint32_t)(0.25f * RATE / BLOCK) + 1u,
                  "rewind%s: deck %u went in block %u, deck 0 in %u", lock ? " (locked)" : "", k, went[k], went[0]);
            CHECK(went[k] != ~0u && go >= 0 && go <= most, "rewind%s: deck %u at %d after its first block (%d from "
                  "its loop's %s, at most %d)", lock ? " (locked)" : "", k, (int)at[k], (int)go,
                  lk_ratio[k] > 0.0f ? "start" : "end", (int)most);
            CHECK(d->underruns == 0 && d->lk_lost == 0, "rewind%s: deck %u, %u underruns, lost %u",
                  lock ? " (locked)" : "", k, d->underruns, d->lk_lost);
        }
        CHECK(E.rewind == 0 && E.rewind_go == 0, "rewind: still on (%u, %u)", E.rewind, E.rewind_go);
    }
    E.lock.on = 0;
}

/* the lock holding four decks, three with wow, flutter or snags, for a minute: the transport faster, stopped and
 * started, turned round, slower, and at once faster again. Every place goes as the model's, every head stays close to
 * its place (the snags' and the wow's wander, pulled back), and the speeds keep their ratios */
static void test_lock_hold(void)
{
    static lk_model_t m;
    uint32_t k;
    float tol_ms = 30.0f;
    memset(&m, 0, sizeof m);
    lk_setup(8e6, 0.001);
    E.deck[0].p.wow = E.deck[0].p.flutter = 1.0f;
    E.deck[0].p.drops = 0.7f;
    E.deck[2].p.wow = 0.6f;
    E.deck[2].p.flutter = 1.0f;
    E.deck[3].p.drops = 1.0f;
    sim_settle(&D, &E, &IO);
    run(0, 0, secs(1.0f));
    lk_lock(1.0f, 0.4f);
    lk_run(&m, secs(10.0f));
    E.lock.speed = 1.6f;
    lk_run(&m, secs(8.0f));
    E.lock.play = 0;
    lk_run(&m, secs(3.0f));
    for (k = 0; k < LK_N; k++)
        CHECK(E.deck[k].speed == 0.0f, "lock: stopped, deck %u at %.3f", k, E.deck[k].speed);
    E.lock.play = 1;
    lk_run(&m, secs(8.0f));
    E.lock.speed = -1.0f;
    lk_run(&m, secs(12.0f));
    E.lock.speed = 0.3f;
    lk_run(&m, secs(10.0f));
    E.lock.motor = 0.0f;
    E.lock.speed = 2.0f;
    lk_run(&m, secs(5.0f));
    for (k = 0; k < LK_N; k++) {
        tp_deck_t *d = &E.deck[k];
        float tol = tol_ms * 0.001f * (float)lk_rate[k] * fabsf(lk_ratio[k]) * 2.0f;
        CHECK(d->lk_on && fabsf(d->speed - lk_ratio[k] * 2.0f) < 1e-5f, "lock: deck %u held %u at %.4f", k, d->lk_on,
              d->speed);
        CHECK(m.err_place[k] < 4.0, "lock: deck %u's place %.2f samples from the model's", k, m.err_place[k]);
        CHECK(m.err_head[k] < tol, "lock: deck %u's head %.1f samples from its place (at most %.0f)", k,
              m.err_head[k], tol);
        CHECK(d->underruns == 0 && d->lk_lost == 0, "lock: deck %u, %u underruns, lost %u", k, d->underruns,
              d->lk_lost);
    }
    CHECK(m.err_head[1] < 0.0002 * lk_rate[1], "lock: deck 1 (no wow, no snags) %.1f samples from its place",
          m.err_head[1]);
    printf("lock: heads from their places at most %.1f, %.1f, %.1f, %.1f ms of tape; places %.2f samples\n",
           1e3 * m.err_head[0] / lk_rate[0], 1e3 * m.err_head[1] / lk_rate[1], 1e3 * m.err_head[2] / lk_rate[2],
           1e3 * m.err_head[3] / lk_rate[3], m.err_place[0] > m.err_place[3] ? m.err_place[0] : m.err_place[3]);
    E.lock.on = 0;
}

/* a deck paused and one gliding as the lock comes on: each glides to its share on the lock's motor and is held from
 * there. Off again: every deck goes on from its speed, its own */
static void test_lock_join(void)
{
    static lk_model_t m;
    uint32_t k;
    memset(&m, 0, sizeof m);
    lk_setup(8e6, 0.001);
    E.deck[1].p.play = 0;
    sim_settle(&D, &E, &IO);
    run(0, 0, secs(0.5f));
    E.deck[3].p.motor = 2.0f;
    E.deck[3].p.speed = 0.2f;                   /* gliding down */
    run(0, 0, secs(0.2f));
    CHECK(E.deck[1].speed == 0.0f && E.deck[3].speed > 1.3f && E.deck[3].speed < 1.5f, "join: speeds %.3f, %.3f",
          E.deck[1].speed, E.deck[3].speed);
    lk_lock(1.0f, 0.5f);
    lk_run(&m, BLOCK);
    CHECK(E.deck[0].lk_on && E.deck[2].lk_on && !E.deck[1].lk_on && !E.deck[3].lk_on, "join: held at once %u %u %u %u",
          E.deck[0].lk_on, E.deck[1].lk_on, E.deck[2].lk_on, E.deck[3].lk_on);
    lk_run(&m, secs(0.5f));
    CHECK(E.deck[1].lk_on && E.deck[3].lk_on && E.deck[1].speed == 0.5f && E.deck[3].speed == 1.5f,
          "join: after 0.5 s held %u %u, at %.3f, %.3f", E.deck[1].lk_on, E.deck[3].lk_on, E.deck[1].speed,
          E.deck[3].speed);
    lk_run(&m, secs(5.0f));
    E.lock.speed = 1.25f;
    lk_run(&m, secs(5.0f));
    for (k = 0; k < LK_N; k++)
        CHECK(m.err_head[k] < 0.002f * (float)lk_rate[k] && E.deck[k].underruns == 0, "join: deck %u's head %.1f "
              "samples from its place, %u underruns", k, m.err_head[k], E.deck[k].underruns);
    /* off: as the app does, each deck's set speed its share; then deck 0's own, the others left alone */
    for (k = 0; k < LK_N; k++) {
        E.deck[k].p.speed = lk_ratio[k] * 1.25f;
        E.deck[k].p.motor = 0.5f;
        E.deck[k].p.play = 1;
    }
    E.lock.on = 0;
    run(0, 0, BLOCK);
    for (k = 0; k < LK_N; k++)
        CHECK(!E.deck[k].lk_on && E.deck[k].speed == lk_ratio[k] * 1.25f, "unlocked: deck %u held %u at %.4f", k,
              E.deck[k].lk_on, E.deck[k].speed);
    E.deck[0].p.speed = 0.5f;
    run(0, 0, secs(1.0f));
    CHECK(E.deck[0].speed == 0.5f && E.deck[1].speed == lk_ratio[1] * 1.25f, "unlocked: speeds %.4f, %.4f",
          E.deck[0].speed, E.deck[1].speed);
}

/* a tape change at once on a held deck, on a slow drive: cued a moment ahead, the head lands on the new tape (another
 * rate) as far into its loop as its place was into the old one's, with no dropout, and is held on from there */
static void test_lock_change(void)
{
    static lk_model_t m;
    uint32_t j, b;
    tp_tape_t nt = tape_at(9000, 192000, 48000, 0);   /* 4 s at 48k */
    int16_t *x;
    memset(&m, 0, sizeof m);
    lk_setup(2e6, 0.003);
    x = sim_samples(&D, nt.lba);
    for (j = 0; j < nt.len; j++)
        x[j] = pat(j + 31u);
    sim_settle(&D, &E, &IO);
    lk_lock(1.0f, 0.3f);
    lk_run(&m, secs(2.3f));
    tp_change(&E, 0, &nt, TP_CHANGE_NOW, 24000, 168000);
    for (b = 0; b < 100u && E.deck[0].next_on != TP_CHANGE_NONE; b++)
        lk_run(&m, BLOCK);
    CHECK(E.deck[0].tape.lba == nt.lba && m.changed[0] != 0u, "lock change: not changed after %u blocks", b);
    CHECK(b >= (uint32_t)(0.15f * RATE / BLOCK) && b <= (uint32_t)(0.45f * RATE / BLOCK),   /* (TP_LOCK_LEAD on) */
          "lock change: landed after %u blocks", b);
    lk_run(&m, secs(3.0f));
    for (j = 0; j < LK_N; j++)
        CHECK(m.err_head[j] < 0.002f * (float)E.deck[j].tape.rate && E.deck[j].underruns == 0 && !E.deck[j].lk_lost,
              "lock change: deck %u's head %.1f samples from its place, %u underruns, lost %u", j, m.err_head[j],
              E.deck[j].underruns, E.deck[j].lk_lost);
    E.lock.on = 0;
}

/* ------------------------------------------------------------------------------------------------- fuzz --- */
static void test_fuzz(void)
{
    uint32_t k, s, rng = 0xC0FFEEu, len[TP_DECKS] = {30000, 70000, 5000, 200000}, frames = 44100u * 60u, nan = 0;
    int32_t in[2u * BLOCK], out[2u * BLOCK];
    tp_tape_t tape[TP_DECKS];
    setup(65536, 700e3, 0.001);
    D.stall_p = 0.02;
    D.stall_s = 0.1;
    tp_fx_init(&E, echo_buf, 15, verb_buf);
    for (k = 0; k < TP_DECKS; k++) {
        tape[k] = tape_at(1024u + k * 1024u, len[k], k == 2 ? 22050u : 44100u, k != 1);
        tp_load(&E, k, &tape[k], 0);
        E.deck[k].p.play = 1;
    }
    for (s = 0; s < frames; s += BLOCK) {
        uint32_t j;
        if (tp_rand(&rng) % 8u == 0u) {         /* about every 46 ms something changes */
            tp_deck_t *d = &E.deck[tp_rand(&rng) % TP_DECKS];
            tp_params_t *p = &d->p;
            switch (tp_rand(&rng) % 15u) {
            case 0: p->speed = (tp_uni(&rng) * 2.0f - 1.0f) * 4.5f; break;
            case 1: p->play ^= 1; break;
            case 2: p->rec_on ^= 1; break;
            case 3: p->pre = tp_uni(&rng); p->rec = tp_uni(&rng); break;
            case 4: p->wear = tp_uni(&rng); p->age = tp_uni(&rng); break;
            case 5: p->wow = tp_uni(&rng); p->flutter = tp_uni(&rng); p->drops = tp_uni(&rng); break;
            case 6: p->sat = tp_uni(&rng); p->level = tp_uni(&rng); p->pan = tp_uni(&rng);
                p->filter = tp_rand(&rng) % 3u ? tp_uni(&rng) * 2.0f - 1.0f : 0.0f; break;
            case 7: p->loop_start = tp_rand(&rng) % 250000u; p->loop_end = tp_rand(&rng) % 260000u; break;
            case 8: tp_seek(&E, (uint32_t)(d - E.deck), tp_rand(&rng) % 260000u); break;
            case 9: p->motor = tp_uni(&rng) * 2.0f; p->fade = tp_uni(&rng) * 0.1f; break;
            case 10: {
                uint32_t i = tp_rand(&rng) % TP_DECKS;
                tp_load(&E, (uint32_t)(d - E.deck), tp_rand(&rng) % 4u ? &tape[i] : 0, tp_rand(&rng) % 100000u);
                break;
            }
            case 11: p->echo = tp_uni(&rng); p->verb = tp_uni(&rng); p->chorus = tp_uni(&rng);
                p->flange = tp_uni(&rng); break;
            case 13: {
                uint32_t i = tp_rand(&rng) % TP_DECKS;
                tp_change(&E, (uint32_t)(d - E.deck), tp_rand(&rng) % 5u ? &tape[i] : 0,
                          tp_rand(&rng) % 2u ? TP_CHANGE_NOW : TP_CHANGE_LOOP, tp_rand(&rng) % 250000u,
                          tp_rand(&rng) % 260000u);
                break;
            }
            case 12: E.fx.echo_time = tp_uni(&rng) * 2.0f; E.fx.echo_fdbk = tp_uni(&rng);
                E.fx.echo_heads = (uint8_t)(tp_rand(&rng) % 8u); E.fx.echo_wobble = tp_uni(&rng); break;
            default: E.fx.verb_decay = tp_uni(&rng); E.fx.echo_drive = tp_uni(&rng);
                E.fx.chorus_rate = tp_uni(&rng); E.fx.chorus_depth = tp_uni(&rng); E.fx.flange_rate = tp_uni(&rng);
                E.fx.flange_depth = tp_uni(&rng); E.fx.flange_fdbk = tp_uni(&rng); break;
            }
        }
        for (j = 0; j < BLOCK; j++)
            in[2u * j] = in[2u * j + 1u] = (int32_t)(tp_noise(&rng) * 4000000.0f);
        tp_render(&E, in, out, BLOCK);
        for (j = 0; j < BLOCK; j++)
            nan += isnan(E.mix[0][j]) || isnan(E.mix[1][j]);
        sim_advance(&D, &E, &IO, BLOCK / RATE);
    }
    CHECK(nan == 0, "fuzz: %u NaN samples in the mix", nan);
    for (k = 0; k < TP_DECKS; k++)
        E.deck[k].p.rec_on = 0;
    run(0, 0, BLOCK);
    sync_all();
    CHECK(tp_dirty(&E) == 0, "fuzz: %u pages still dirty after the sync", tp_dirty(&E));
    printf("  fuzz: a minute of changes; %u reads, %u writes, %u stalls\n", E.reads, E.writes, D.stalls);
}

int main(void)
{
    test_play_exact();
    test_reverse_and_half();
    test_loop_region();
    test_splice_fade();
    test_seek();
    test_seek_edge();
    test_change_now();
    test_change_now_edge();
    test_change_loop();
    test_standstill();
    test_still_edge();
    test_gain_glide();
    test_filter();
    test_record_exact();
    test_overdub_pre();
    test_record_speeds();
    test_wear();
    test_character();
    test_motor();
    test_rewind_all();
    test_lock_hold();
    test_lock_join();
    test_lock_change();
    test_echo();
    test_reverb();
    test_chorus_flanger();
    test_sends();
    test_streaming();
    test_fuzz();
    sim_free(&D);
    printf("%d of %d checks failed\n", fails, checks);
    return fails != 0;
}
