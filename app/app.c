/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 flutter contributors */
/* flutter (docs/DESIGN.md §9, M2): the tape engine (app/dsp) on master tapes from a USB stick's library (stick.c:
 * SAVE's page lists the stick's folders, and a WAV chosen goes on the rack, played where it is; or a dub made of it in
 * /TAPES, dub.c), the cassette screen, and the
 * debug log (dbg.c). No recording yet. The rack: up to 64 tapes, the four decks taking any of them, on the fly; it
 * starts empty, as do the decks. A developer's build can have loops kept in the firmware instead (local/dev_loops.h,
 * tools/make_loops.py: IMA ADPCM pages, decoded as the decks reach them, so the engine streams them as it does a
 * stick's), on the rack while no stick is in.
 *
 * Controls (docs/DESIGN.md §6): one tape is selected, and the controls are its. SELECT turns to the tape (as do two
 * keys a tape; on the settings page, to a setting); PLAY plays or pauses it (the motor glides); PRESET is its speed,
 * through 0 into reverse; a button brings up a page of options under the tapes for K1-K4, in sets of four that ALGO
 * scrolls (ticks on the right; the set's name stays on the top line): HOME (its tape: the deck turned through the
 * rack, the tape changing as the knob rests, change_tape; level, speed, wobble), ENV's
 * TAPE (wow, flutter, age, saturation; damage), FX (its sends to the echo, the reverb, the chorus and the flanger;
 * its filter again; then the effects' own, all four tapes share: the echo's time, feedback, tone and wobble; the
 * reverb's size and damping; the chorus's rate and depth; the flanger's rate, depth and feedback), EDIT (the loop's
 * start and end, on the tape's waveform in place of the cassettes, zoomed in as they turn; pan). The keys: SHIFT on
 * F3 and on G5 (the lowest and the highest, so either hand has one), then each tape's three live buttons (each a
 * setting: PLAY, MUTE, DRAG, PUSH, REVERSE, THROW or DAMAGE; PLAY, DRAG and MUTE at first) and two keys selecting it
 * (input()). GLO opens the settings page (draw_cfg), kept in the store. SHIFT held: PLAY plays every tape (none was
 * playing) or pauses them all, and PRESET and the dials move every tape's value the same (the tapes' keys stay their
 * own). SAVE opens the library page (draw_lib: the stick listed from its top, REC puts a WAV on the rack or takes it
 * off, REC held makes a dub). SHIFT + FX resets the selected tape's effects, SHIFT + SAVE empties every deck and
 * resets every tape's effects, each asked first (ask).
 *
 * Part of the unity build (device/unity.c, host/plat_host.c), after the platform: gfx.c and announce.c are in
 * scope. */
#include "fastmath.h"
#include "dsp/tape.h"
#include "dsp/adpcm.h"
#include "dbg.c"

/* ------------------------------------------------------------------------------------------- the loops --- */
typedef struct {
    const char *name;                           /* the cassette's label */
    const char *src;                            /* the file it came from */
    uint32_t len;                               /* samples */
    uint32_t off;                               /* its first page in FL_DATA */
    uint32_t at_ms;                             /* where in the file it starts */
} fl_loop_t;
#if defined(FL_LOOPS_FILE)                      /* (another set, a test's: -DFL_LOOPS_FILE='"path/loops.h"') */
#include FL_LOOPS_FILE
#elif __has_include("../local/dev_loops.h")     /* (a developer's build: loops in the firmware, while no stick is in) */
#include "../local/dev_loops.h"
#else                                           /* (none: the tapes come from a stick's library) */
#define FL_LOOP_RATE 22050u
#define FL_NLOOPS 0u
static const fl_loop_t FL_LOOPS[1] = {{"", "", 0u, 0u, 0u}};
static const uint8_t FL_DATA[1] = {0};
#endif
#define RACK_MAX 64u                            /* the rack: the tapes the decks take (a stick's masters; a developer's
                                                 * build's loops while no stick is in) */
#ifndef FL_WAV_LOOPS                            /* (made before make_loops read the WAVs' own loops, or none: none) */
static const uint32_t FL_WAV_LOOP[RACK_MAX][2];
#endif
#if FL_NLOOPS > RACK_MAX
#error "local/dev_loops.h: more loops than the rack holds (RACK_MAX)"
#endif

/* the flash as the engine's drive: loop k's page p is sectors (k + 1) * FL_LBA_GAP + p * TP_PAGE_SECTORS; a read
 * decodes the page at once (the transfer is done by the next poll); nothing is written */
#define FL_LBA_GAP 0x100000u
static struct {
    int result;
    uint32_t pages, errors;
    uint32_t dec_max;                           /* the longest page decode, ticks (24 a microsecond) */
} fl;

static int fl_start(void *ctx, int write, uint32_t lba, uint32_t n, void *buf)
{
    uint32_t k = lba / FL_LBA_GAP - 1u, off = lba % FL_LBA_GAP, t0 = plat_ticks24(), dt;
    (void)ctx;
    if (write)
        return -1;
    fl.result = -1;
#if FL_NLOOPS                                   /* (a developer's build's loops: none, nothing read) */
    if (k < FL_NLOOPS && n == TP_PAGE_SECTORS && off % TP_PAGE_SECTORS == 0u) {
        uint32_t pg = off / TP_PAGE_SECTORS;
        if (pg < (FL_LOOPS[k].len + TP_PAGE - 1u) / TP_PAGE &&
            adpcm_page(FL_DATA + FL_LOOPS[k].off + pg * ADPCM_PAGE_BYTES, (int16_t *)buf) == 0)
            fl.result = 1;
    }
#else
    (void)k, (void)off, (void)n, (void)buf;
#endif
    if (fl.result < 0)
        fl.errors++;
    fl.pages++;
    dt = plat_ticks24() - t0;
    if (dt > fl.dec_max)
        fl.dec_max = dt;
    return 0;
}

static int fl_poll(void *ctx)
{
    (void)ctx;
    return fl.result;
}


/* the rack: the tapes the decks take. Once a stick is mounted, the library's masters put on it (stick.c: the WAVs
 * chosen on SAVE's page, played where they are), in the order they came; empty at first, and again when the stick
 * goes. A developer's build has its loops in the firmware on it while no stick is in */
typedef struct {
    uint32_t len, rate;                         /* samples; samples a second (its label: rack_name) */
    uint32_t wl[2];                             /* its WAV's own loop, samples (wl[1] 0: none) */
    uint32_t lba;                               /* where the engine's drive has its sample 0 */
} rack_t;
static rack_t rack[RACK_MAX];
static uint32_t rack_n;
static uint8_t rack_stick;                      /* 1: the stick's library's (a stick mounted) */

static tp_tape_t rack_tape(uint32_t r)          /* the rack's tape r, where the engine's drive has it */
{
    tp_tape_t t = {rack[r].lba, rack[r].len, rack[r].rate, 0};
    return t;
}

static uint32_t rack_of(const tp_deck_t *d)     /* the rack's tape a deck plays (TP_NONE: none, or not the rack's) */
{
    uint32_t r;
    for (r = 0; d->loaded && r < rack_n; r++)
        if (rack[r].lba == d->tape.lba)
            return r;
    return TP_NONE;
}

static void rack_flash(void)                    /* a developer's build's loops (none: the rack empty) */
{
    uint32_t r;
    rack_n = FL_NLOOPS;
    rack_stick = 0;
#if FL_NLOOPS
    for (r = 0; r < FL_NLOOPS; r++) {
        rack[r].len = FL_LOOPS[r].len;
        rack[r].rate = FL_LOOP_RATE;
        rack[r].wl[0] = FL_WAV_LOOP[r][0];
        rack[r].wl[1] = FL_WAV_LOOP[r][1];
        rack[r].lba = (r + 1u) * FL_LBA_GAP;
    }
#else
    (void)r;
#endif
}

#include "stick.c"                              /* the stick's library: its masters, their pages read (M2) */

static const char *rack_name(uint32_t r)        /* the rack's tape r's label (the flash's, or the library's) */
{
    return r >= rack_n ? "" : rack_stick ? sk.name[r] : FL_LOOPS[r].name;
}

/* the engine's drive: the flash's loops' pages, or the stick's masters' (past the flash's, stick.c). io_wait: the
 * last poll found the page still coming (the stick's), so the pump leaves it till its next run */
static uint8_t io_sk, io_wait, io_asked;        /* (io_asked: the engine asked for a page this run of the pump) */
static int io_start(void *ctx, int write, uint32_t lba, uint32_t n, void *buf)
{
    io_wait = 0;
    io_asked = 1;
    io_sk = lba / FL_LBA_GAP > RACK_MAX;
    return io_sk ? sk_start(write, lba, n, buf) : fl_start(ctx, write, lba, n, buf);
}
static int io_poll(void *ctx)
{
    int r = io_sk ? sk_poll() : fl_poll(ctx);
    io_wait = r == 0;
    return r;
}
static const tp_io_t app_io = {io_start, io_poll, 0};

/* the tapes' waveforms (EDIT's view): a tape in WAVE_W columns, each its loudest sample and its RMS (0 .. 255, 1/128
 * of full scale). Kept for WAVE_SLOTS tapes: the decks' first, then (the rack's tapes all fitting) every tape's; else
 * the ones last looked at, the longest ago making room. A flash loop's read a page a frame (the main loop: decoding
 * as the streamer does but keeping no samples); a stick's master's off the stick (wave_pump) */
#define WAVE_W 228
#define WAVE_SLOTS 16u
#define WV_NONE 0xFFu
static struct {
    uint8_t pk[WAVE_SLOTS][WAVE_W], rm[WAVE_SLOTS][WAVE_W];
    uint8_t top[WAVE_SLOTS];                    /* the loudest column's peak: the view's scale */
    uint8_t of[WAVE_SLOTS];                     /* the rack's tape in each (WV_NONE: none) */
    uint8_t done[WAVE_SLOTS];                   /* read through */
    uint32_t used[WAVE_SLOTS], clock;           /* when each was last looked at (clock's count) */
    uint8_t slot[RACK_MAX];                     /* each tape's (WV_NONE: none) */
    uint16_t news;                              /* the slots read since the screen last looked (bit s) */
    uint8_t on;                                 /* a tape being read, into slot k */
    uint32_t k, page, col, next;                /* the page to read next; the column being summed, where it ends */
    uint32_t pk_acc, n_acc;
    float sq_acc;
    uint8_t reading;                            /* a stick's page under way (wave_pump) */
#ifdef PLAT_HOST
    uint32_t reads;                             /* (tapes read, app_expect's wave_reads) */
#endif
} wave;

static void wave_col(void)                      /* the column summed: kept, and the next begun */
{
    uint32_t k = wave.k, c = wave.col, len = rack[wave.of[k]].len;
    if (c < WAVE_W) {
        float rms = wave.n_acc ? fm_sqrtf(wave.sq_acc / (float)wave.n_acc) : 0.0f;
        wave.pk[k][c] = (uint8_t)(wave.pk_acc >> 7 > 255u ? 255u : wave.pk_acc >> 7);
        wave.rm[k][c] = (uint8_t)fm_minf(rms * (1.0f / 128.0f), 255.0f);
        if (wave.pk[k][c] > wave.top[k])
            wave.top[k] = wave.pk[k][c];
    }
    wave.col = ++c;
    wave.next = (uint32_t)((float)(c + 1u) * (float)len / (float)WAVE_W);
    wave.pk_acc = wave.n_acc = 0;
    wave.sq_acc = 0.0f;
}

static void wave_put(uint32_t at, int32_t s)    /* sample `at` of the tape being read into its column */
{
    uint32_t a = (uint32_t)(s < 0 ? -s : s);
    while (at >= wave.next && wave.col < WAVE_W - 1u)
        wave_col();
    if (a > wave.pk_acc)
        wave.pk_acc = a;
    wave.sq_acc += (float)s * (float)s;
    wave.n_acc++;
}

static void wave_end(void)                      /* the tape read: its last column */
{
    while (wave.col < WAVE_W)
        wave_col();
    wave.done[wave.k] = 1;
    wave.news |= (uint16_t)(1u << wave.k);
    wave.on = 0;
#ifdef PLAT_HOST
    wave.reads++;
#endif
}

static void wave_sink(uint32_t at, int32_t s) { wave_put(at, s); }
static int zoom_wants(void);                    /* (EDIT's zoom: a stick's view wanted, read first) */
static uint32_t wave_want(uint32_t i);          /* (the i-th tape whose waveform is wanted: after the decks' state) */

/* the next tape whose waveform is wanted and not kept: its slot taken (a free one, or the one looked at longest ago
 * that no deck holds) and its reading begun, 1; or 0, none */
static int wave_next(void)
{
    uint32_t i, r, s, k, best;
    for (i = 0; i < 1u + TP_DECKS + RACK_MAX; i++) {
        r = wave_want(i);
        if (r >= rack_n) {
            if (i > TP_DECKS)
                break;
            continue;
        }
        if (wave.slot[r] != WV_NONE)
            continue;
        best = WV_NONE;
        for (s = 0; s < WAVE_SLOTS; s++) {
            uint32_t held = 0;
            if (wave.of[s] == WV_NONE) {
                best = s;
                break;
            }
            for (k = 1; k <= TP_DECKS; k++)
                held |= wave_want(k) == wave.of[s];
            if (!held && (best == WV_NONE || wave.used[s] < wave.used[best]))
                best = s;
        }
        if (best == WV_NONE)
            return 0;
        if (wave.of[best] != WV_NONE)
            wave.slot[wave.of[best]] = WV_NONE;
        wave.of[best] = (uint8_t)r;
        wave.slot[r] = (uint8_t)best;
        wave.done[best] = wave.top[best] = 0;
        wave.used[best] = ++wave.clock;
        __builtin_memset(wave.pk[best], 0, WAVE_W);
        __builtin_memset(wave.rm[best], 0, WAVE_W);
        wave.k = best;
        wave.page = 0;
        wave.on = 1;
        wave.col = (uint32_t)-1;                /* (wave_col: to column 0) */
        wave_col();
        return 1;
    }
    return 0;
}

/* a stick's masters' waveforms (stream_pump, the engine wanting no page): a page at a time off the stick, its frames
 * summed as they come (stick.c's sk_sink); one that will not read is left flat from there */
static int pv_wants(void);                      /* (preview.c: its ring wants a page) */
static int ses_wants(void);                     /* (session.c: its file's next page to write) */
static void wave_pump(void)
{
    int r;
    if (!rack_stick)
        return;
    if (wave.reading) {
        if ((r = sk_poll()) == 0)
            return;
        wave.reading = 0;
        if (r < 0 || (wave.page + 1u) * TP_PAGE >= rack[wave.of[wave.k]].len) {
            wave_end();
            return;
        }
        wave.page++;
    }
    if (io_asked || zoom_wants() || pv_wants() || ses_wants())
        return;                                 /* (the engine's turn first, then the zoom's and the preview's: a long
                                                 * tape's waveform, minutes of pages, kept the preview silent) */
    if (!wave.on && !wave_next())
        return;
    sk_sink = wave_sink;
    if (sk_page(wave.of[wave.k], wave.page, 0))
        wave_end();
    else
        wave.reading = 1;
}

static void wave_step(void)                     /* one page of the loop being read (the flash's; a stick's: wave_pump) */
{
    uint32_t r, len, i, n, at;
    const uint8_t *src;
    int32_t pred, idx;
    if (!FL_NLOOPS || rack_stick || (!wave.on && !wave_next()))
        return;
#if FL_NLOOPS
    r = wave.of[wave.k];
    len = rack[r].len;
    at = wave.page * ADPCM_PAGE_SAMPLES;
    src = FL_DATA + FL_LOOPS[r].off + wave.page * ADPCM_PAGE_BYTES;
    n = len - at < ADPCM_PAGE_SAMPLES ? len - at : ADPCM_PAGE_SAMPLES;
    if (adpcm_head(src, &pred, &idx) == 0)
        for (i = 0; i < n; i++)
            wave_put(at + i, adpcm_next(&pred, &idx, i & 1u ? src[4u + i / 2u] >> 4 : src[4u + i / 2u] & 15u));
    if (at + n >= len)
        wave_end();
    else
        wave.page++;
#else
    (void)r, (void)len, (void)i, (void)n, (void)at, (void)src, (void)pred, (void)idx;
#endif
}

/* EDIT's zoom: while START or END turns (and 2 s after), the waveform round it, a column 5 ms of the tape (WAVE_W of
 * them, ~1.1 s), read as the view moves: the marker within a tenth of the view's edge, the view is centred on it again
 * (not again till the marker nears an edge). The flash's: about 12 pages decoded at once, a few ms of the main loop. A
 * stick's master's: read off it a page at a time when the engine wants none (zoom_pump, before the waveforms), the
 * view shown till then kept (none yet: the whole tape) */
static struct {
    uint8_t pk[WAVE_W], rm[WAVE_W];
    uint32_t until;                             /* plat_ms: shown till then (0: not shown) */
    uint32_t k, at, per;                        /* the tape read, its first sample shown, samples a column (0: none) */
    uint8_t end;                                /* the marker turned: 0 START, 1 END */
    uint8_t want, reading, ready;               /* a stick's: a view wanted; its page under way; one read, not shown */
    uint32_t wk, wat, wper, page;               /* the view wanted, its page being read */
    uint32_t col, cnt, a_pk;                    /* the column being summed: its samples so far, the loudest */
    float a_sq;
    uint8_t npk[WAVE_W], nrm[WAVE_W];           /* the view being read off the stick */
#ifdef PLAT_HOST
    uint32_t views, bad;                        /* stick views read; columns not as the simulator's ramp has them */
#endif
} zoom;

static void zoom_add(uint8_t *pk, uint8_t *rm, uint32_t per, int32_t s)   /* a sample into the column being summed */
{
    uint32_t a = (uint32_t)(s < 0 ? -s : s);
    if (zoom.col >= WAVE_W)
        return;
    if (a > zoom.a_pk)
        zoom.a_pk = a;
    zoom.a_sq += (float)s * (float)s;
    if (++zoom.cnt == per) {
        pk[zoom.col] = (uint8_t)(zoom.a_pk >> 7 > 255u ? 255u : zoom.a_pk >> 7);
        rm[zoom.col] = (uint8_t)fm_minf(fm_sqrtf(zoom.a_sq / (float)zoom.cnt) * (1.0f / 128.0f), 255.0f);
        zoom.col++;
        zoom.cnt = zoom.a_pk = 0;
        zoom.a_sq = 0.0f;
    }
}

static void zoom_begin(void)
{
    zoom.col = zoom.cnt = zoom.a_pk = 0;
    zoom.a_sq = 0.0f;
}

static void zoom_read(uint32_t k, uint32_t at, uint32_t per)   /* WAVE_W columns of tape k from sample at (the flash) */
{
    uint32_t len = FL_LOOPS[k].len, end = at + per * WAVE_W, pg, i;
    if (end > len)
        end = len;
    zoom_begin();
#if FL_NLOOPS
    for (pg = at / ADPCM_PAGE_SAMPLES; pg * ADPCM_PAGE_SAMPLES < end && zoom.col < WAVE_W; pg++) {
        const uint8_t *src = FL_DATA + FL_LOOPS[k].off + pg * ADPCM_PAGE_BYTES;
        uint32_t s0 = pg * ADPCM_PAGE_SAMPLES, n = len - s0 < ADPCM_PAGE_SAMPLES ? len - s0 : ADPCM_PAGE_SAMPLES;
        int32_t pred, idx;
        if (adpcm_head(src, &pred, &idx))
            continue;
        for (i = 0; i < n && zoom.col < WAVE_W; i++) {
            int32_t s = adpcm_next(&pred, &idx, i & 1u ? src[4u + i / 2u] >> 4 : src[4u + i / 2u] & 15u);
            if (s0 + i < at)                    /* (decoded all the same: the state runs on) */
                continue;
            if (s0 + i >= end)
                break;
            zoom_add(zoom.pk, zoom.rm, per, s);
        }
    }
#else
    (void)pg, (void)i;
#endif
    for (; zoom.col < WAVE_W; zoom.col++)       /* (past the tape's end: nothing) */
        zoom.pk[zoom.col] = zoom.rm[zoom.col] = 0;
    zoom.k = k;
    zoom.at = at;
    zoom.per = per;
}

static int zoom_wants(void) { return zoom.want; }

static void zoom_sink(uint32_t at, int32_t s)   /* (sk_sink: a frame of the page being read) */
{
    if (at >= zoom.wat)
        zoom_add(zoom.npk, zoom.nrm, zoom.wper, s);
}

static void zoom_done(void)                     /* the view read (or the rest of it flat, a read failed) */
{
    uint32_t c;
    for (c = zoom.col; c < WAVE_W; c++)
        zoom.npk[c] = zoom.nrm[c] = 0;
    zoom.want = 0;
    zoom.ready = 1;                             /* (shown by zoom_view: not while the screen's strips are drawn, as
                                                 * stream_pump is between them) */
}

static void zoom_show(void)                     /* the view read off the stick: the one shown */
{
    uint32_t c;
    zoom.ready = 0;
    for (c = 0; c < WAVE_W; c++) {
        zoom.pk[c] = zoom.npk[c];
        zoom.rm[c] = zoom.nrm[c];
    }
    zoom.k = zoom.wk;
    zoom.at = zoom.wat;
    zoom.per = zoom.wper;
#ifdef PLAT_HOST
    zoom.views++;                               /* (the simulator's masters are ramps: sample f is (f * 7) & 0x7FFF) */
    for (c = 0; c < WAVE_W; c++) {
        uint32_t f, top = 0, f1 = zoom.at + (c + 1u) * zoom.per;
        for (f = zoom.at + c * zoom.per; f < f1 && f < rack[zoom.k].len; f++)
            if (((f * 7u) & 0x7FFFu) >> 7 > top)
                top = ((f * 7u) & 0x7FFFu) >> 7;
        zoom.bad += zoom.pk[c] != top;
    }
#endif
}

/* a stick's view wanted: a page at a time off the stick (stream_pump, the engine wanting none), summed as it comes */
static void zoom_pump(void)
{
    uint32_t end;
    int r;
    if (zoom.reading) {
        if ((r = sk_poll()) == 0)
            return;
        zoom.reading = 0;
        end = zoom.wat + zoom.wper * WAVE_W;
        if (r < 0 || (zoom.page + 1u) * TP_PAGE >= end || (zoom.page + 1u) * TP_PAGE >= rack[zoom.wk].len) {
            zoom_done();
            return;
        }
        zoom.page++;
    }
    if (!zoom.want || io_asked)
        return;
    sk_sink = zoom_sink;
    if (sk_page(zoom.wk, zoom.page, 0))
        zoom_done();
    else
        zoom.reading = 1;
}

static int zoom_view(uint32_t k, uint32_t m)    /* the zoom's view of tape k round sample m: 1, or 0 (too short) */
{
    uint32_t len, per = k < rack_n ? rack[k].rate / 200u : 0u, win = per * WAVE_W, lo, hi, at;
    int shown;
    if (zoom.ready)
        zoom_show();
    if (k >= rack_n || !per)
        return 0;
    len = rack[k].len;
    if (len < 2u * win)                         /* (the whole tape shows as much) */
        return 0;
    lo = zoom.at + win / 10u;
    hi = zoom.at + win - win / 10u;
    shown = zoom.per && zoom.k == k && zoom.per == per;
    if (shown && !(m < lo && zoom.at > 0u) && !(m > hi && zoom.at < len - win))
        return 1;
    at = m > win / 2u ? m - win / 2u : 0u;
    at = at > len - win ? len - win : at;
    if (!rack_stick) {
        zoom_read(k, at, per);
        return 1;
    }
    if (!zoom.want) {                           /* (one under way: its view first, then this looked at again) */
        zoom.want = 1;
        zoom.wk = k;
        zoom.wat = at;
        zoom.wper = per;
        zoom.page = at / TP_PAGE;
        zoom_begin();
    }
    return shown;
}

/* a stick's reads past the engine's (stream_pump, the engine wanting no page): the page under way ended first, then
 * the library's preview (heard: before the rest), EDIT's zoom, then a dub being made and the waveforms in turn
 * (either, the other wanting none) */
static int pv_busy(void);                       /* (preview.c: the library's preview, its page under way) */
static int pv_wants(void);                      /* (a slot of its ring empty) */
static void pv_pump(void);
static void pv_render(int32_t *lr, uint32_t n); /* (the render: it mixed in) */
static void pv_tick(void);                      /* (main loop: the cursor's WAV played, the last one stopped) */
static void pv_off(void);                       /* (no more) */
static void pv_moved(void);                     /* (the cursor moved: the one playing stopped, the next once it rests) */
static int dub_busy(void);                      /* (dub.c: a dub being made, its read or write under way) */
static int dub_wants(void);                     /* (its next to begin) */
static void dub_pump(void);
static void dub_tick(void);                     /* (main loop: made, named; failed, its file deleted) */
static void dub_gone(void);                     /* (the stick gone: given up) */
static int ses_pump_on(void);                   /* (session.c: the session being written, its page under way) */
static void ses_pump(void);
static void ses_make(void);                     /* (a WAV about to go on the rack: its files made) */
static void ses_stick(void);                    /* (a stick's library on: its session put back) */
static void ses_gone(void);                     /* (the library going: a change saved at once) */
static void ses_tick(void);                     /* (main loop: put back a WAV a pass; a change saved once it rests) */
static void side_pump(void)
{
    static uint8_t turn;
    if (!rack_stick)
        return;
    if (pv_busy())
        pv_pump();
    else if (wave.reading)
        wave_pump();
    else if (zoom.reading)
        zoom_pump();
    else if (dub_busy())
        dub_pump();
    else if (ses_pump_on())
        ses_pump();
    else if (pv_wants())
        pv_pump();
    else if (ses_wants())
        ses_pump();
    else if (zoom.want)
        zoom_pump();
    else if (dub_wants() && (turn ^= 1u))
        dub_pump();
    else {
        wave_pump();
        if (!wave.reading && dub_wants())
            dub_pump();
    }
}

/* --------------------------------------------------------------------------------------------- the engine --- */
static tp_engine_t eng;
static tp_page_t pages[TP_DECKS * TP_SLOTS] PLAT_POOL;
#define ECHO_LOG2 15u                           /* 64 KiB: 1.49 s at half rate */
static int16_t echo_buf[1u << ECHO_LOG2] PLAT_POOL;
static int16_t verb_buf[FX_VERB_LEN] PLAT_POOL;
static uint8_t ready;                           /* app_init done: the streamer may run */
static volatile uint8_t muted;                  /* app_panic: silence until the restart */

/* the render's cost, for the log */
static volatile uint32_t r_max, r_sum, r_n;

void app_render(int32_t *lr, uint32_t n, uint32_t master_q12)
{
    static float g_now;
    uint32_t t0 = plat_ticks24(), i, dt;
    float g = (float)master_q12 * (1.0f / 4096.0f), dg;
    if (muted) {
        for (i = 0; i < 2u * n; i++)
            lr[i] = 0;
        return;
    }
    tp_render(&eng, 0, lr, n);
    pv_render(lr, n);                           /* (the library's preview, if one plays: after the tapes and effects) */
    dg = (g - g_now) / (float)n;                /* MASTER ramped over the block: no step */
    for (i = 0; i < n; i++) {
        g_now += dg;
        lr[2u * i] = (int32_t)((float)lr[2u * i] * g_now);
        lr[2u * i + 1u] = (int32_t)((float)lr[2u * i + 1u] * g_now);
    }
    g_now = g;
    dt = plat_ticks24() - t0;
    if (dt > r_max)
        r_max = dt;
    r_sum += dt;
    r_n++;
}

void app_panic(void) { muted = 1; }

/* the streamer: pages decoded until none is wanted (or 3 ms gone), every pass of the main loop and between the
 * screen's strips. The longest gap between two runs is the log's: a deck plays through its pages ahead meanwhile */
static struct {
    uint32_t last;                              /* ticks */
    uint32_t gap_max;                           /* the longest gap this period, ticks */
} pump;

static void drv_pump(void);                     /* (drive.c: the stick probe's reads begun, polled here) */
static void stream_pump(void)
{
    uint32_t t0 = plat_ticks24(), n = 0;
    int more;
    if (!ready)
        return;
    drv_pump();
    io_asked = 0;
    if (pump.last && t0 - pump.last > pump.gap_max)
        pump.gap_max = t0 - pump.last;
    while ((more = tp_stream(&eng, &app_io)) && !io_wait && ++n < 64u)   /* (a stick's page coming: next run) */
        if (plat_ticks24() - t0 > 3u * 24000u)
            break;
    if (!more)
        side_pump();                            /* (the engine wants no page: a stick's zoom's, its waveforms') */
    pump.last = plat_ticks24();
}

static void midi_pump(int gap);                 /* (midi.c: what has come in; in a gap, the transport alone) */
#ifdef PLAT_HOST
static int midi_expect(const char *what, int *got);
#endif
void app_loop(void)
{
    stream_pump();
    midi_pump(0);
}
void app_blit_gap(void)
{
    stream_pump();
    midi_pump(1);
}

/* ------------------------------------------------------------------------------------------- the settings --- */
/* A button a page of options under the tapes, in sets of four (ALGO scrolls a page's sets, ticks on the right):
 * K1-K4 turn the selected tape's (the effects' own, on FX: the four tapes'). A dial turns a tape's own setting (S_*: %
 * in st.set), its speed, the echo's time, or one of the effects' (% in st.fxs) */
enum { PG_HOME, PG_TAPE, PG_FX, PG_EDIT, PG_SOLO, NPAGES };
static const char *const PAGE_NAME[NPAGES] = {"HOME", "TAPE", "FX", "EDIT", "SOLO"};
static const uint8_t PAGE_BTN[NPAGES] = {B_HOME, B_ENV, B_FX, B_EDIT, B_SEL};
enum { S_LEVEL, S_PAN, S_ECHO, S_VERB, S_CHORUS, S_FLANGE, S_WOW, S_FLUTTER, S_AGE, S_SAT, S_DAMAGE, S_FILTER,
       S_WOBBLE, NS,
       D_SPEED = NS, D_START, D_END, D_TAPE, D_M1, D_M2, D_M3, D_M4, D_TIME, D_FDBK, D_TONE, D_WOBBLE, D_SIZE, D_DAMP, D_CRATE, D_CDEPTH, D_FRATE,
       D_FDEPTH, D_FFDBK,
       D_NONE };
#define NFXS (D_NONE - D_FDBK)
#define FXS(d) st.fxs[(d) - D_FDBK]
static const char *const DIAL_NAME[D_NONE] = {
    "LEVEL", "PAN", "ECHO", "VERB", "CHORUS", "FLANGER", "WOW", "FLUTTER", "AGE", "SAT", "DAMAGE", "FILTER", "WOBBLE",
    "SPEED", "START", "END", "TAPE", "TAPE 1", "TAPE 2", "TAPE 3", "TAPE 4", "TIME", "FDBK", "TONE", "WOBBLE", "SIZE", "DAMP", "RATE", "DEPTH", "RATE", "DEPTH", "FDBK"};
#define NSETS 6
static const uint8_t PAGE_SETS[NPAGES] = {1, 2, 6, 1, 1};
static const uint8_t DIALS[NPAGES][NSETS][4] = {
    {{D_TAPE, S_LEVEL, D_SPEED, S_WOBBLE}},     /* (the deck's tape, through the rack) */
    {{S_WOW, S_FLUTTER, S_AGE, S_SAT},
     {S_DAMAGE, D_NONE, D_NONE, D_NONE}},
    {{S_ECHO, S_VERB, S_CHORUS, S_FLANGE},      /* the tape's sends */
     {S_FILTER, D_NONE, D_NONE, D_NONE},        /* its filter */
     {D_TIME, D_FDBK, D_TONE, D_WOBBLE},        /* the echo */
     {D_SIZE, D_DAMP, D_NONE, D_NONE},          /* the reverb */
     {D_CRATE, D_CDEPTH, D_NONE, D_NONE},       /* the chorus */
     {D_FRATE, D_FDEPTH, D_FFDBK, D_NONE}},     /* the flanger */
    {{D_START, D_END, S_PAN, D_NONE}},
    {{D_M1, D_M2, D_M3, D_M4}},                 /* SOLO (SEL): each tape on (right) or muted (left) */
};
static const char *const SET_NAME[NPAGES][NSETS] = {   /* (said as ALGO turns to it) */
    {""}, {"CHARACTER", "DAMAGE"}, {"SENDS", "FILTER", "ECHO", "REVERB", "CHORUS", "FLANGER"}, {""}, {""}};

static struct {
    uint8_t sel;                                /* the selected tape: PLAY, PRESET and K1-K4 are its */
    uint8_t page, bank[NPAGES];                 /* the page shown, the set of four each page shows */
    uint8_t play[TP_DECKS];                     /* the motor runs */
    uint8_t mute[TP_DECKS];                     /* its level (and so its sends) at 0, the motor running on */
    uint8_t held[TP_DECKS];                     /* its live buttons held that act while held (bit i: button i+1) */
    int16_t speed[TP_DECKS];                    /* PRESET: hundredths, -200 .. 200 (below 0: backwards) */
    uint8_t tape[TP_DECKS];                     /* the rack's tape each deck is set to (playing, or cued to come on;
                                                 * a deck with none: 0) */
    uint8_t going;                              /* the decks being emptied (bit k): faded out, then their tape off */
    uint32_t going_at[TP_DECKS];                /* (plat_ms: when) */
    uint32_t lstart[RACK_MAX], lend[RACK_MAX];  /* EDIT: each tape's loop, samples of it (the end's not in it) */
    uint8_t set[TP_DECKS][NS];                  /* % (PAN: 0 left, 50 the centre, 100 right; FILTER: 0 the low-pass
                                                 * closed, 50 none, 100 the high-pass at its highest) */
    uint16_t time_ms;                           /* FX, all four share: the echo's time */
    uint8_t fxs[NFXS];                          /* %: the echo's feedback, tone and wobble, the reverb's time and
                                                 * damping, the chorus's rate and depth, the flanger's rate, depth
                                                 * and feedback */
    /* SEQ's lock (lock_set): every tape on one transport. Each tape's speed is its share of the transport's (lk_ratio:
     * its speed as the lock came on), speed[] that to hundredths, trim the rest (so a tape unlocked goes on as it
     * was; 1 once its speed is turned) */
    uint8_t lk, lk_play;                        /* the lock on; its transport runs */
    int16_t lk_speed;                           /* the transport's speed, hundredths: 100 as locked (< 0: backwards) */
    float lk_ratio[TP_DECKS], trim[TP_DECKS];
} st;

/* the waveforms wanted, in order (wave_next): the selected deck's tape, the four decks' (i 1 .. 4), then every tape of
 * the rack if they all fit in the slots (i 5 on); RACK_MAX past them */
static uint32_t wave_want(uint32_t i)
{
    if (i == 0u)
        return st.tape[st.sel];
    if (i <= TP_DECKS)
        return st.tape[i - 1u];
    return rack_n <= WAVE_SLOTS && i - 1u - TP_DECKS < rack_n ? i - 1u - TP_DECKS : RACK_MAX;
}

static uint32_t playing(void)                   /* the decks whose motor runs (bit k) */
{
    uint32_t k, m = 0;
    for (k = 0; k < TP_DECKS; k++)
        if (st.play[k] && eng.deck[k].loaded)
            m |= 1u << k;
    return m;
}

/* the settings (GLO's page), kept in the store (OBJ_SETTINGS): what each tape's three live buttons do, how hard DRAG
 * and PUSH pull, the motor's glide, PRESET's step, the accent colour. A live button: PLAY (play or pause), MUTE (on or
 * off), DRAG (held: slowing toward a stop), PUSH (held: speeding up toward twice), REVERSE (the speed's sign), THROW
 * (held: the echo send full), DAMAGE (held: dropouts and snags) */
enum { LB_PLAY, LB_MUTE, LB_DRAG, LB_PUSH, LB_REVERSE, LB_THROW, LB_DAMAGE, NLB };
static const char *const LB_NAME[NLB] = {"PLAY", "MUTE", "DRAG", "PUSH", "REVERSE", "THROW", "DAMAGE"};
#define LB_HELD(a) ((a) >= LB_DRAG && (a) != LB_REVERSE)   /* it acts while held (the others toggle) */
#define NLIVE 3
#define NSTEPS 4
static const uint8_t SPEED_STEP[NSTEPS] = {1u, 2u, 5u, 10u};   /* PRESET's and SPEED's, hundredths a detent */
#define NACCENTS 8
#define CFG_MAGIC 0xF1u
#define CFG_VER 6u                              /* (5: no MIDI, 12 bytes; 4: no RESUME SESSION either, its
                                                 * byte 0; 3: no CHANGE TAPE, 10 bytes;
                                                 * 2: no WAV LOOPS either, its byte 0; 1: one third key, PLAY and MUTE
                                                 * fixed either side of it) */

static struct {
    uint8_t magic, ver;
    uint8_t live[NLIVE];                        /* LB_*: each tape's live buttons, the first, third and fifth keys */
    uint8_t drag_ds;                            /* DRAG and PUSH: tenths of a second a speed unit, 5 .. 80 */
    uint8_t motor_ds;                           /* the motor's glide (play, pause, speed): the same, 0 .. 30 */
    uint8_t step;                               /* SPEED_STEP's */
    uint8_t accent;                             /* ACCENT's */
    uint8_t wav_loops;                          /* 1: a tape loads on its WAV's own loop points, if it has them */
    uint8_t change;                             /* CHANGE TAPE: 0 at once, 1 as the tape playing comes round */
    uint8_t resume;                             /* RESUME SESSION: 1, the stick keeps the session (session.c) */
    uint8_t midi;                               /* MIDI IN: MI_* (midi.c): 0 off, 1 start and stop alone, 2 all of it */
    uint8_t midi_ch;                            /* MIDI CHANNELS: the first of the five, 0 .. MIDI_CH_MOST */
} cfg;
#define MIDI_CH_MOST 11u                        /* (channels 12 to 16) */

static void cfg_load(void)                      /* the saved settings, or the defaults (once: the boot screen's first) */
{
    static uint8_t done;
    uint8_t b[sizeof cfg + 4u], *c = (uint8_t *)&cfg;
    uint32_t i;
    int n;
    if (done)
        return;
    done = 1;
    n = plat_store_load(OBJ_SETTINGS, b, sizeof b);
    if (n == 8 && b[0] == CFG_MAGIC && b[1] == 1u) {   /* version 1's: its third key the second live button */
        cfg.magic = CFG_MAGIC;
        cfg.ver = CFG_VER;
        cfg.live[0] = LB_PLAY;
        cfg.live[1] = (uint8_t)(LB_DRAG + b[2]);       /* (its DRAG .. DAMAGE: LB_DRAG on, in the same order) */
        cfg.live[2] = LB_MUTE;
        cfg.drag_ds = b[3];
        cfg.motor_ds = b[4];
        cfg.step = b[5];
        cfg.accent = b[6];
        cfg.wav_loops = 1;
        cfg.change = 0;
        cfg.resume = 1;
        cfg.midi = 2;
        n = (int)sizeof cfg;
    } else if (n == 10 && b[0] == CFG_MAGIC && (b[1] == 2u || b[1] == 3u)) {   /* 2's and 3's: the same so far */
        for (i = 0; i < 10u; i++)
            c[i] = b[i];
        cfg.ver = CFG_VER;
        if (b[1] == 2u)
            cfg.wav_loops = 1;                  /* (WAV LOOPS on) */
        cfg.change = 0;                         /* (CHANGE TAPE at once) */
        cfg.resume = 1;
        cfg.midi = 2;                           /* (and all the MIDI, from channel 1) */
        n = (int)sizeof cfg;
    } else if (n == 12 && b[0] == CFG_MAGIC && (b[1] == 4u || b[1] == 5u)) {   /* 4's and 5's: the same so far */
        for (i = 0; i < 12u; i++)
            c[i] = b[i];
        if (b[1] == 4u)
            cfg.resume = 1;                     /* (RESUME SESSION on) */
        cfg.ver = CFG_VER;
        cfg.midi = 2;
        n = (int)sizeof cfg;
    } else if (n == (int)sizeof cfg) {
        for (i = 0; i < sizeof cfg; i++)
            c[i] = b[i];
    }
    for (i = 0; i < NLIVE && n == (int)sizeof cfg; i++)
        if (cfg.live[i] >= NLB)
            n = 0;
    if (n != (int)sizeof cfg || cfg.magic != CFG_MAGIC || cfg.ver != CFG_VER || cfg.drag_ds < 5u ||
        cfg.drag_ds > 80u || cfg.motor_ds > 30u || cfg.step >= NSTEPS || cfg.accent >= NACCENTS || cfg.wav_loops > 1u ||
        cfg.change > 1u || cfg.resume > 1u || cfg.midi > 2u ||
        cfg.midi_ch > MIDI_CH_MOST) {
        cfg.magic = CFG_MAGIC;
        cfg.ver = CFG_VER;
        cfg.live[0] = LB_PLAY;
        cfg.live[1] = LB_DRAG;
        cfg.live[2] = LB_MUTE;
        cfg.drag_ds = 20;
        cfg.motor_ds = 5;
        cfg.step = 2;
        cfg.accent = 0;
        cfg.wav_loops = 1;
        cfg.change = 0;
        cfg.resume = 1;
        cfg.midi = 2;
        cfg.midi_ch = 0;
    }
}

static const char *const ACCENT_NAME[NACCENTS] = {"ORANGE", "AMBER", "RED", "PINK", "VIOLET", "BLUE", "CYAN", "GREEN"};
static const uint16_t ACCENT_RGB[NACCENTS] = {RGB(212, 97, 46),  RGB(226, 160, 48), RGB(214, 64, 64),
                                              RGB(226, 102, 150), RGB(156, 112, 226), RGB(74, 138, 226),
                                              RGB(64, 186, 196),  RGB(104, 186, 92)};
static const char *const MIDI_NAME[3] = {"OFF", "START AND STOP", "EVERYTHING"};   /* (cfg.midi) */
static uint16_t accent = RGB(212, 97, 46);      /* ACCENT_RGB[cfg.accent]: C_SEL */

/* MIDI's part in it (midi.c): the pitch bends, each tape's and the shared channel's, 1 at rest; locked, the last one
 * sent. After a Start, a Stop or a Continue, for a moment, a motor that gets there within a block of the render (its
 * level and its speed glide across it: no click) */
#define MIDI_MOTOR 0.0025f
static float md_bend[TP_DECKS + 1u] = {1.0f, 1.0f, 1.0f, 1.0f, 1.0f}, md_bend_lk = 1.0f;
static uint32_t md_snap;                        /* plat_ms | 1 of the Start (0: none) */

static void apply(void)                         /* the settings to the engine (main loop: it reads them each block) */
{
    uint32_t k, i;
    float tmax = fx_echo_max(), motor = md_snap ? MIDI_MOTOR : (float)cfg.motor_ds * 0.1f,
          drag = (float)cfg.drag_ds * 0.1f;
    int lk_drag = 0, lk_push = 0;
    for (k = 0; k < TP_DECKS; k++) {
        tp_params_t *p = &eng.deck[k].p;
        const uint8_t *s = st.set[k];
        p->speed = (float)st.speed[k] * 0.01f * st.trim[k] * md_bend[k] * md_bend[TP_DECKS];
        p->ratio = st.lk_ratio[k];
        p->motor = motor;
        p->level = st.mute[k] || (st.going >> k & 1u) ? 0.0f : (float)s[S_LEVEL] * 0.01f;   /* (the engine glides
                                                 * it) */
        p->pan = (float)s[S_PAN] * 0.01f;
        p->echo = (float)s[S_ECHO] * 0.01f;
        p->verb = (float)s[S_VERB] * 0.01f;
        p->chorus = (float)s[S_CHORUS] * 0.01f;
        p->flange = (float)s[S_FLANGE] * 0.01f;
        p->wow = (float)s[S_WOW] * 0.01f;       /* WOBBLE takes wow and flutter on together toward their most */
        p->flutter = (float)s[S_FLUTTER] * 0.01f;
        p->wow += (1.0f - p->wow) * (float)s[S_WOBBLE] * 0.01f;
        p->flutter += (1.0f - p->flutter) * (float)s[S_WOBBLE] * 0.01f;
        p->filter = (float)((int32_t)s[S_FILTER] - 50) * 0.02f;
        p->age = (float)s[S_AGE] * 0.01f;
        p->sat = (float)s[S_SAT] * 0.01f;
        p->drops = (float)s[S_DAMAGE] * 0.01f;
        p->play = st.play[k];
        if (!(st.going >> k & 1u)) {            /* (a deck being emptied keeps the loop it has) */
            p->loop_start = st.lstart[st.tape[k]];   /* (the head outside it goes to it, through the splice's fade; */
            p->loop_end = st.lend[st.tape[k]];  /* a change cued, the new tape's: the engine keeps the old's for now) */
        }
        for (i = 0; i < NLIVE; i++)             /* its live buttons held (two at once: both act) */
            if (st.held[k] >> i & 1u) {
                if (cfg.live[i] == LB_DRAG && st.lk) {   /* (locked: the transport's, below) */
                    lk_drag = 1;
                } else if (cfg.live[i] == LB_PUSH && st.lk) {
                    lk_push = 1;
                } else if (cfg.live[i] == LB_DRAG) {     /* toward a stop, at the drag's rate (a touch: a dip) */
                    p->speed = 0.0f;
                    p->motor = drag;
                } else if (cfg.live[i] == LB_PUSH) {     /* toward twice the speed (an octave up) */
                    p->speed = fm_clampf(2.0f * p->speed, -4.0f, 4.0f);
                    p->motor = drag;
                } else if (cfg.live[i] == LB_THROW) {  /* all of it into the echo (after the level) */
                    p->echo = 1.0f;
                } else if (cfg.live[i] == LB_DAMAGE) { /* the tape's dropouts and motor snags, all of them */
                    p->drops = 1.0f;
                }
            }
    }
    /* the lock's transport: its speed and motor, DRAG and PUSH on any tape its */
    eng.lock.speed = (float)st.lk_speed * 0.01f * md_bend_lk;
    eng.lock.motor = motor;
    eng.lock.play = st.lk_play;
    if (lk_drag || lk_push) {
        eng.lock.speed = lk_drag ? 0.0f : fm_clampf(2.0f * eng.lock.speed, -4.0f, 4.0f);
        eng.lock.motor = drag;
    }
    tp_lock(&eng, st.lk);
    eng.fx.echo_time = fm_minf((float)st.time_ms * 0.001f, tmax);
    eng.fx.echo_fdbk = (float)FXS(D_FDBK) * 0.01f;
    eng.fx.echo_tone = (float)FXS(D_TONE) * 0.01f;
    eng.fx.echo_wobble = (float)FXS(D_WOBBLE) * 0.01f;
    eng.fx.verb_decay = (float)FXS(D_SIZE) * 0.01f;
    eng.fx.verb_damp = (float)FXS(D_DAMP) * 0.01f;
    eng.fx.chorus_rate = (float)FXS(D_CRATE) * 0.01f;
    eng.fx.chorus_depth = (float)FXS(D_CDEPTH) * 0.01f;
    eng.fx.flange_rate = (float)FXS(D_FRATE) * 0.01f;
    eng.fx.flange_depth = (float)FXS(D_FDEPTH) * 0.01f;
    eng.fx.flange_fdbk = (float)FXS(D_FFDBK) * 0.01f;
}

static void rack_loop(uint32_t r)                /* tape r's loop: its WAV's own (WAV LOOPS), or the whole tape */
{
    st.lstart[r] = 0;
    st.lend[r] = r < rack_n ? rack[r].len : 0u;
    if (r < rack_n && cfg.wav_loops && rack[r].wl[1] > rack[r].wl[0] && rack[r].wl[1] <= rack[r].len) {
        st.lstart[r] = rack[r].wl[0];           /* (a session's, put back, after: ses_wav) */
        st.lend[r] = rack[r].wl[1];
    }
}

static void rack_loops(void)                    /* every tape's */
{
    uint32_t r;
    for (r = 0; r < RACK_MAX; r++)
        rack_loop(r);
}

#define ASK_MS 3000u                            /* SHIFT + FX or SAVE: the time to press it again (ask) */
#define ASK_ALL TP_DECKS                        /* (SHIFT + SAVE's: every deck; SHIFT + FX's is the tape's deck) */
static const uint8_t SET0[NS] = {80, 50, 0, 20, 0, 0, 15, 10, 10, 20, 0, 50, 0};   /* a tape's own, at first */
static uint8_t fxs0[NFXS];                      /* the effects' own, at first (defaults: SHIFT + SAVE's reset) */

static void defaults(void)                      /* (after tp_fx_init: the effects' own defaults are read) */
{
    uint32_t k, i;
    st.sel = 0;
    st.page = PG_HOME;
    rack_loops();
    for (k = 0; k < TP_DECKS; k++) {
        st.play[k] = 0;
        st.speed[k] = 100;
        st.trim[k] = st.lk_ratio[k] = 1.0f;
        st.tape[k] = (uint8_t)(k < rack_n ? k : 0u);   /* (the rack's first four; a deck past them: none on) */
        for (i = 0; i < NS; i++)
            st.set[k][i] = SET0[i];
    }
    st.time_ms = 450;
    FXS(D_FDBK) = 40;
    FXS(D_TONE) = (uint8_t)(eng.fx.echo_tone * 100.0f + 0.5f);
    FXS(D_WOBBLE) = (uint8_t)(eng.fx.echo_wobble * 100.0f + 0.5f);
    FXS(D_SIZE) = (uint8_t)(eng.fx.verb_decay * 100.0f + 0.5f);
    FXS(D_DAMP) = (uint8_t)(eng.fx.verb_damp * 100.0f + 0.5f);
    FXS(D_CRATE) = (uint8_t)(eng.fx.chorus_rate * 100.0f + 0.5f);
    FXS(D_CDEPTH) = (uint8_t)(eng.fx.chorus_depth * 100.0f + 0.5f);
    FXS(D_FRATE) = (uint8_t)(eng.fx.flange_rate * 100.0f + 0.5f);
    FXS(D_FDEPTH) = (uint8_t)(eng.fx.flange_depth * 100.0f + 0.5f);
    FXS(D_FFDBK) = (uint8_t)(eng.fx.flange_fdbk * 100.0f + 0.5f);
    for (i = 0; i < NFXS; i++)
        fxs0[i] = st.fxs[i];
}

/* ------------------------------------------------------------------------------------------ the debug log --- */
static struct {
    uint32_t next;                              /* the next periodic stat line, ms */
    uint32_t drops[TP_DECKS], xruns, io, fl_err, reads;   /* the counts at the last look */
    uint32_t warn_at;                           /* the last warning, ms (one a second at most) */
    uint32_t cpu_max, frame_max;                /* this period's worst: %, ticks */
    uint32_t knob_at;                           /* a knob turned last at (0: logged) */
} dl;

static uint32_t drops_total(void)
{
    uint32_t k, n = 0;
    for (k = 0; k < TP_DECKS; k++)
        n += eng.deck[k].underruns;
    return n;
}

static void dbg_stat(void)
{
    uint32_t n = r_n, sum = r_sum, mx = r_max;
    r_n = r_sum = r_max = 0;
    dbg_log("stat cpu %u%% (max %u%%) render avg %uus max %uus | frame max %ums | stream gap max %ums, pages %u "
            "(+%u), decode max %uus | drops %u %u %u %u | late %u",
            plat_cpu_pct(), dl.cpu_max, n ? sum / n / PLAT_TICKS_PER_US : 0u, mx / PLAT_TICKS_PER_US,
            dl.frame_max / (1000u * PLAT_TICKS_PER_US), pump.gap_max / (1000u * PLAT_TICKS_PER_US), eng.reads,
            eng.reads - dl.reads, fl.dec_max / PLAT_TICKS_PER_US, eng.deck[0].underruns, eng.deck[1].underruns,
            eng.deck[2].underruns, eng.deck[3].underruns, plat_xruns());
    dl.reads = eng.reads;
    dl.cpu_max = dl.frame_max = 0;
    pump.gap_max = 0;
    fl.dec_max = 0;
}

static void cfg_log(const char *what)
{
    char a[12];
    dbg_log("settings %s: live buttons %s %s %s, drag %u.%u s, motor %u.%u s, speed step %s, WAV loops %s, change "
            "tape %s, accent %s, MIDI %s from channel %u", what, LB_NAME[cfg.live[0]], LB_NAME[cfg.live[1]],
            LB_NAME[cfg.live[2]],
            cfg.drag_ds / 10u, cfg.drag_ds % 10u, cfg.motor_ds / 10u, cfg.motor_ds % 10u,
            dbg_c2(SPEED_STEP[cfg.step], a), cfg.wav_loops ? "on" : "off", cfg.change ? "at its loop" : "at once",
            ACCENT_NAME[cfg.accent], MIDI_NAME[cfg.midi], cfg.midi_ch + 1u);
}

static void dbg_decks(void)
{
    uint32_t k;
    char a[12], b[12];
    for (k = 0; k < TP_DECKS; k++) {
        tp_deck_t *d = &eng.deck[k];
        if (!d->loaded) {
            dbg_log("deck %u: no tape", k + 1u);
            continue;
        }
        dbg_log("deck %u%s: %s, %s%s, speed %s (now %s), at %u of %u, level %u%% pan %u, drops %u", k + 1u,
                k == st.sel ? " (selected)" : "", rack_name(st.tape[k]), d->p.play ? "playing" : "paused",
                st.mute[k] ? ", muted" : "",
                dbg_c2(st.speed[k], a), dbg_c2((int32_t)(d->speed * 100.0f), b), (uint32_t)d->pos, d->tape.len,
                st.set[k][S_LEVEL], st.set[k][S_PAN], d->underruns);
    }
    if (st.lk)
        dbg_log("lock: the transport at x%s, %s; held %u%u%u%u, lost places %u %u %u %u", dbg_c2(st.lk_speed, a),
                st.lk_play ? "playing" : "stopped", eng.deck[0].lk_on, eng.deck[1].lk_on, eng.deck[2].lk_on,
                eng.deck[3].lk_on, eng.deck[0].lk_lost, eng.deck[1].lk_lost, eng.deck[2].lk_lost, eng.deck[3].lk_lost);
}

static void knob_flush(void);

static int same(const char *a, const char *b)
{
    while (*a && *a == *b)
        a++, b++;
    return *a == *b;
}

static void dbg_command(const char *c)
{
    dbg_log("> %s", c);
    if (same(c, "help"))
        dbg_log("commands: stat, decks, log (the whole log again), saved (the log saved in flash), save, clear");
    else if (same(c, "stat"))
        dbg_stat();
    else if (same(c, "decks"))
        dbg_decks();
    else if (same(c, "log"))
        con_from_oldest();
    else if (same(c, "saved"))
        dbg_send_saved();
    else if (same(c, "save"))
        dbg_save("asked over the console");
    else if (same(c, "clear")) {
        dbg.w = 0;
        con.r = 0;
        dbg_log("log cleared");
    } else
        dbg_log("? (type help)");
}

/* main loop, each frame: warnings as soon as a count moves (one a second at most), a stat line every 5 s while the
 * decks play (a minute when they don't), the knobs' values once they rest */
static void dbg_tick(void)
{
    uint32_t now = plat_ms(), k, x = plat_xruns(), cpu = plat_cpu_pct();
    if (cpu > dl.cpu_max)
        dl.cpu_max = cpu;
    if (now - dl.warn_at >= 1000u) {
        int warned = 0;
        for (k = 0; k < TP_DECKS; k++)
            if (eng.deck[k].underruns != dl.drops[k]) {
                char a[12];
                dbg_log("WARN deck %u: %u dropouts (+%u) at %u, speed %s, stream gap max %ums", k + 1u,
                        eng.deck[k].underruns, eng.deck[k].underruns - dl.drops[k], (uint32_t)eng.deck[k].pos,
                        dbg_c2((int32_t)(eng.deck[k].speed * 100.0f), a), pump.gap_max / (1000u * PLAT_TICKS_PER_US));
                dl.drops[k] = eng.deck[k].underruns;
                warned = 1;
            }
        if (x != dl.xruns) {
            dbg_log("WARN audio: %u blocks late (+%u), cpu %u%%", x, x - dl.xruns, cpu);
            dl.xruns = x;
            warned = 1;
        }
        if (eng.io_errors != dl.io || fl.errors != dl.fl_err) {
            dbg_log("WARN stream: %u read errors, %u bad pages", eng.io_errors, fl.errors);
            dl.io = eng.io_errors;
            dl.fl_err = fl.errors;
            warned = 1;
        }
        if (warned)
            dl.warn_at = now;
    }
    if (dl.knob_at && now - dl.knob_at >= 700u)
        knob_flush();
    if ((int32_t)(now - dl.next) >= 0) {
        dl.next = now + (playing() ? 5000u : 60000u);
        dbg_stat();
    }
}

#ifndef PLAT_HOST
extern uint32_t _pool_start[], _pool_end[];   /* (device/app.ld; main_fm1.c declares them so too) */
#endif

static void dbg_boot(void)
{
    uint32_t k;
    dbg_begin();
    dbg_log("flutter %s, built %s %s; %u loops in flash (%u KiB)", APP_VERSION, __DATE__, __TIME__, FL_NLOOPS,
            (uint32_t)sizeof FL_DATA / 1024u);
#ifndef PLAT_HOST
    {
        dbg_log("memory: pool %u KiB (pages %u, echo %u, verb %u, canvas %u), engine %u B",
                (uint32_t)((uint8_t *)_pool_end - (uint8_t *)_pool_start) / 1024u,
                (uint32_t)sizeof pages / 1024u, (uint32_t)sizeof echo_buf / 1024u, (uint32_t)sizeof verb_buf / 1024u,
                (uint32_t)(APP_CANVAS_PX * 2u / 1024u), (uint32_t)sizeof eng);
        dbg_log("log ring at %x, %u bytes", (uint32_t)(uintptr_t)&dbg, (uint32_t)sizeof dbg);
    }
    if (fm1_crash.magic == FM1_CRASH_MAGIC && fm1_crash.count != dbg.crash_seen) {
        dbg_log("CRASH before this start (#%u): vector %u, pc %08x, rets %08x, sp %08x, %u ms after its start",
                fm1_crash.count, fm1_crash.vec, fm1_crash.pc, fm1_crash.rets, fm1_crash.sp, fm1_crash.uptime_ms);
        dbg.crash_seen = fm1_crash.count;
        dbg.check = dbg_sum();
        dbg_save("the first start after a crash");
    }
#endif
#if FL_NLOOPS
    for (k = 0; k < FL_NLOOPS; k++) {
        char a[12];
        dbg_log("loop %u: \"%s\" from %s at %u.%03u s, %s s, %u pages", k + 1u, FL_LOOPS[k].name, FL_LOOPS[k].src,
                FL_LOOPS[k].at_ms / 1000u, FL_LOOPS[k].at_ms % 1000u,
                dbg_c2((int32_t)(FL_LOOPS[k].len * 100u / FL_LOOP_RATE), a), (FL_LOOPS[k].len + TP_PAGE - 1u) / TP_PAGE);
        if (FL_WAV_LOOP[k][1] > FL_WAV_LOOP[k][0]) {
            char b[12];
            dbg_log("loop %u: its WAV's own loop %s to %s s", k + 1u,
                    dbg_c2((int32_t)(FL_WAV_LOOP[k][0] * 100u / FL_LOOP_RATE), a),
                    dbg_c2((int32_t)(FL_WAV_LOOP[k][1] * 100u / FL_LOOP_RATE), b));
        }
    }
#else
    (void)k;
#endif
}

/* the platform's debug stats (fm1.toml debug_stats): the app's 7 bytes, once a second */
void app_stats(uint8_t out[PLAT_STATS_APP])
{
    uint32_t d = drops_total(), g = pump.gap_max / (1000u * PLAT_TICKS_PER_US);
    d = d > 0xFFFFu ? 0xFFFFu : d;
    g = g > 0xFFFFu ? 0xFFFFu : g;
    out[0] = (uint8_t)d;
    out[1] = (uint8_t)(d >> 8);
    out[2] = (uint8_t)(eng.io_errors > 255u ? 255u : eng.io_errors);
    out[3] = (uint8_t)g;
    out[4] = (uint8_t)(g >> 8);
    out[5] = (uint8_t)(dl.cpu_max > 255u ? 255u : dl.cpu_max);
    out[6] = (uint8_t)playing();
}
int app_stats_quiet(void) { return !playing(); }

/* ---------------------------------------------------------------------------------------------- the start --- */
void app_init(void)
{
    uint32_t k;
    dbg_boot();
    tp_init(&eng, pages, 44100.0f);
    tp_fx_init(&eng, echo_buf, ECHO_LOG2, verb_buf);
    cfg_load();
    accent = ACCENT_RGB[cfg.accent];
    cfg_log("at the start");
    rack_flash();
    defaults();
    for (k = 0; k < rack_n && k < TP_DECKS; k++) {
        tp_tape_t t = rack_tape(st.tape[k]);
        tp_load(&eng, k, &t, st.lstart[st.tape[k]]);   /* (on its loop: the tape's start, or its WAV's loop) */
    }
    apply();
    plat_stats_enable(1);
    ready = 1;
    stream_pump();
    dbg_log("ready: %u pages decoded", fl.pages);
}

/* ------------------------------------------------------------------------------------------------- the UI --- */
/* The screen (docs/DESIGN.md §6): a line at the top (the selected tape, or a message; the pages), the four cassettes
 * two by two, and the selected tape's four settings under them. A cassette is drawn to a real one's proportions as an
 * outline: the shell, the tape on its two spools (the left pack empties into the right as the loop plays), the tape's
 * path round the corner rollers and along the bottom, the hubs turning, the loop's name */
#define C_TEXT RGB(236, 230, 216)
#define C_LABEL RGB(157, 163, 173)
#define C_RULE RGB(42, 42, 42)
#define C_OUTLINE RGB(107, 107, 107)               /* a cassette, not selected */
#define C_SEL accent                               /* the selected cassette, the page, the values' bars: the settings'
                                                    * accent colour */
#define C_TAPE RGB(122, 92, 66)
#define C_TAPE_SEL RGB(168, 124, 85)
#define C_WARN RGB(240, 106, 79)
#define HEAD_H 14
#define CELL_W 120
#define CELL_H 84                                  /* the cassette (108 x 68 at 6, 0), its state line under it */
#define SET_Y (HEAD_H + 2 * CELL_H)                /* the settings: 182 .. 240, drawn in two halves */
#define SET_H (240 - SET_Y)
/* the cassette, px from its corner: a real one is 100.4 x 63.8 mm, its hubs 42.5 mm apart, ~22 mm spools, ~50 mm full
 * packs. The right side is the left mirrored (x -> 107 - x) */
#define HUB_X 31
#define HUB_Y 33
#define SPOOL_R 11.0f
#define PACK_R 26.0f
#define ROLL_X 10
#define ROLL_Y 60
#define ROLL_R 3

static struct {
    char msg[2][24];                            /* a short message in the top line for a moment */
    uint32_t msg_until;
    uint32_t btn;                               /* held at the last input */
    uint32_t keys;                              /* held at the last input */
    uint32_t held_t[TP_DECKS][NLIVE];           /* a live button acting while held went down (for the log) */
    uint8_t cfg_on, cur, cfg_dirty, redraw_cfg; /* the settings page shown, its row, changed since it opened */
    uint8_t cfg_top;                            /* the row at the top of the page (it scrolls) */
    uint8_t lib_on, redraw_lib;                 /* the library page shown (SAVE) */
    uint16_t lib_cur, lib_top;                  /* its row; the row at its top */
    uint8_t pop;                                /* a refusal shown over the page's last rows, till a control is used */
    char pop_a[48];                             /* its first line: what was not done, and to which file */
    const char *pop_why, *pop_hint;             /* why, and what to do (static strings) */
    uint32_t dub_stop_t;                        /* REC held while a dub is made (again within 3 s: stopped) */
    uint32_t rec_at;                            /* the library page's REC went down (held HOLD_MS: a dub, once) */
    uint8_t rec_long;
    uint32_t seq_at;                            /* SEQ went down (held SEQ_LONG_MS: REWIND ALL, once) */
    uint8_t seq_long;
    uint32_t sel_at;                            /* SEL went down (held HOLD_MS: the selected tape soloed, once) */
    uint8_t sel_long;
    uint8_t shift;                              /* a SHIFT key held: PLAY, PRESET and the dials act on every tape */
    uint8_t knob_all;                           /* a dial turned with SHIFT: the log shows every tape's */
    uint8_t picking, pick_deck;                 /* HOME's TAPE turning: the rack's tape shown (-1: EMPTY), on which
                                                 * deck */
    int16_t pick;
    uint32_t ask;                               /* SHIFT + FX or SAVE asked first (plat_ms | 1; 0: not); for which deck
                                                 * (ASK_ALL: SAVE's, every deck) */
    uint8_t ask_what;
    uint32_t pick_at;                           /* plat_ms of its last detent (it changes as the knob rests) */
    uint8_t cued;                               /* the decks with a change waiting (bit k): redrawn as it comes */
    float hub[TP_DECKS][2];                     /* the hubs' angles, turns (the emptier spool turns faster) */
    uint32_t drop_seen[TP_DECKS], drop_until[TP_DECKS];   /* a deck's dropouts: its shell lit for a moment */
    uint32_t drawn_at, head_at;
    uint8_t redraw, redraw_head, redraw_set;
} ui;

static void wave_reset(void)                    /* the waveforms read again, for the new rack */
{
    __builtin_memset(wave.of, WV_NONE, sizeof wave.of);
    __builtin_memset(wave.slot, WV_NONE, sizeof wave.slot);
    __builtin_memset(wave.top, 0, sizeof wave.top);
    __builtin_memset(wave.done, 0, sizeof wave.done);
    wave.k = wave.page = wave.clock = 0;
    wave.on = wave.reading = 0;
    wave.news = 0xFFFFu;
}

/* deck k emptied (its tape off the rack, or the rack gone): a playing deck faded out first, its level to 0 (the engine
 * glides it) and its tape off GOING_MS on (deck_tick); a paused one at once. Its motor stops: a tape put on it waits
 * for PLAY */
#define GOING_MS 30u
static void deck_off(uint32_t k)
{
    st.going &= (uint8_t)~(1u << k);
    tp_load(&eng, k, 0, 0);
    st.play[k] = 0;
    st.tape[k] = 0;
}

static void deck_empty(uint32_t k)
{
    if (!eng.deck[k].loaded || (st.going >> k & 1u))
        return;
    if (!st.play[k]) {
        deck_off(k);
        return;
    }
    st.going |= (uint8_t)(1u << k);
    st.going_at[k] = plat_ms();
}

static void deck_tick(void)                     /* the decks being emptied: their tapes off, faded out */
{
    uint32_t k;
    for (k = 0; k < TP_DECKS; k++)
        if ((st.going >> k & 1u) && plat_ms() - st.going_at[k] >= GOING_MS) {
            deck_off(k);
            apply();
            ui.redraw = 1;
        }
}

/* the rack switched (a stick's library, empty; or, the stick gone, a developer's build's loops, or none): each tape's
 * loop its own again, each deck onto the new rack's tape of its number at once, playing on, or emptied */
static void rack_switch(void)
{
    uint32_t k;
    rack_loops();
    wave_reset();
    for (k = 0; k < TP_DECKS; k++) {
        if (k < rack_n) {
            tp_tape_t t = rack_tape(k);
            st.going &= (uint8_t)~(1u << k);
            st.tape[k] = (uint8_t)k;
            tp_change(&eng, k, &t, TP_CHANGE_NOW, st.lstart[k], st.lend[k]);
        } else {
            deck_empty(k);
        }
    }
    ui.picking = 0;
    zoom.until = 0;
    zoom.per = 0;
    zoom.want = zoom.reading = zoom.ready = 0;  /* (a page under way: sk_settle's, before) */
    apply();
    ui.redraw = ui.redraw_head = ui.redraw_set = ui.redraw_lib = 1;
}

/* the library (stick.c): once a stick is mounted (STICK; on STICK + TEST, once its test ends) the rack is its, empty
 * at first. SAVE's page lists the stick a folder at a time, from its top (lib_list; read a few ms a pass of the main
 * loop: lib_tick), and a WAV chosen goes on the rack (rack_add), or, on it already, comes off (rack_remove); or a dub is
 * made of it (dub.c). One refused says why, and what to do, till a control is used (lib_pop). When the stick goes, the
 * rack is empty again (a developer's build: its loops) */
static uint8_t lib_ready;                       /* a stick mounted, its library to list */
static uint8_t lib_back_on;                     /* (the entry the cursor goes to once listed, its key: the folder come
                                                 * out of, lib_up; a dub made) */
static uint32_t lib_back;
#define LIB_ROWS 10                             /* the page's rows shown at once (21 px, FONT_S) */
static void drv_library(void);                  /* (drive.c: the USB PORT row told) */
static uint32_t cat(char *d, uint32_t n, uint32_t max, const char *s);
static uint32_t cat_u(char *d, uint32_t n, uint32_t max, uint32_t v);
static void tape_word(char *t, uint32_t k);
static void caps(char *d, const char *s, uint32_t max);

/* the page's rows: ".." first (but at the top), then the folder's entries; none till it is listed (one that would not
 * open: ".." alone) */
static uint32_t lib_up_row(void) { return sl.at[0] != 0; }
static uint32_t lib_rows(void)
{
    return sl.state == SL_DONE ? lib_up_row() + sl.n : sl.state == SL_FAILED ? lib_up_row() : 0u;
}

static void lib_listed(void)                    /* listed: the cursor on the entry wanted (lib_back), if it is there */
{
    uint32_t i;
    for (i = 0; lib_back_on && i < sl.n; i++)
        if (sk_key("", sl_name(i)) == lib_back) {
            ui.lib_cur = (uint16_t)(lib_up_row() + i);
            if (ui.lib_cur >= ui.lib_top + LIB_ROWS)
                ui.lib_top = (uint16_t)(ui.lib_cur - LIB_ROWS + 1u);
            break;
        }
    lib_back_on = 0;
    ui.redraw_lib = ui.redraw_head = 1;
}

static void lib_list(const char *at)            /* the folder at (from the top) listed, the cursor at its top */
{
    int ok;
    sk_settle();
    ui.lib_cur = ui.lib_top = 0;
    pv_moved();
    ok = sk_list_begin(at);
    (void)ok;                                   /* (one not opened: SL_FAILED, the page says so) */
    ui.redraw_lib = ui.redraw_head = 1;
}

static void lib_tick(void)                      /* the listing: its next step (nothing under way on the stick) */
{
    if (sl.state != SL_READING)
        return;
    sk_settle();
    if (sk_list_step())
        lib_listed();
}

/* a refusal on the library page, over its last rows till a control is used: what was not done to file f (WAV's
 * label, or another sound file's name), why, and what to do; the screen reader told at once */
static void lib_pop(const char *what, const char *f, const char *why, const char *hint)
{
    char l[32];
    uint32_t n;
    if (sk_wav_name(f))
        sk_label(l, f);
    else {
        for (n = 0; f[n] && n < sizeof l - 1u; n++)
            l[n] = f[n];
        l[n] = 0;
    }
    n = cat(ui.pop_a, 0, sizeof ui.pop_a, what);
    n = cat(ui.pop_a, n, sizeof ui.pop_a, ": ");
    cat(ui.pop_a, n, sizeof ui.pop_a, l);
    ui.pop_why = why;
    ui.pop_hint = hint ? hint : "";
    ui.pop = 1;
    if (ui.lib_cur >= ui.lib_top + LIB_ROWS - 3u)   /* (its row above the three) */
        ui.lib_top = (uint16_t)(ui.lib_cur - LIB_ROWS + 4u);
    ui.redraw_lib = 1;
    dbg_log("library: %s (%s; %s)", ui.pop_a, why, ui.pop_hint);
    if (ann_on()) {
        char t[96];
        n = cat(t, 0, sizeof t, ui.pop_a);
        n = cat(t, n, sizeof t, ". ");
        n = cat(t, n, sizeof t, why);
        n = cat(t, n, sizeof t, ". ");
        cat(t, n, sizeof t, ui.pop_hint);
        ann_say(t, 0, ANN_NOW);
    }
}

static void lib_pop_off(void)                   /* a control used on the page: the refusal shown goes */
{
    if (ui.pop) {
        ui.pop = 0;
        ui.redraw_lib = 1;
    }
}

static const char *lib_other(const char *f)    /* a sound file that is not a WAV chosen: what it is ("MP3, NOT A WAV") */
{
    static char t[24];
    uint32_t n = 0, k;
    while (f[n])
        n++;
    for (k = n; k && f[k - 1u] != '.'; k--)
        ;
    caps(t, f + k, 8u);
    for (n = 0; t[n]; n++)
        ;
    cat(t, n, sizeof t, ", NOT A WAV");
    return t;
}

/* WAV f in the folder at onto the rack, after the tapes on it: 0, or why not */
static const char *rack_take(const char *at, const char *f)
{
    const char *why;
    uint32_t r = rack_n;
    if (!rack_stick)
        return "NO STICK";
    sk_settle();
    if ((why = sk_add(at, f)) != 0)
        return why;
    rack[r].len = sk.w[r].len;
    rack[r].rate = sk.w[r].rate;
    rack[r].wl[0] = sk.w[r].loop[0];
    rack[r].wl[1] = sk.w[r].loop[1];
    rack[r].lba = sk_lba(r);
    rack_n++;
    rack_loop(r);
    wave.slot[r] = WV_NONE;
    return 0;
}

/* the same, and onto the first empty deck if one is (the others as they are: HOME's TAPE puts it on one) */
static void change_tape(uint32_t k, uint32_t r);
static uint8_t rack_onto;                       /* (rack_put: the deck its tape went onto, 1 .. 4; 0 none) */
static const char *rack_put(const char *at, const char *f)
{
    const char *why;
    uint32_t r = rack_n, k;
    rack_onto = 0;
    if ((why = rack_take(at, f)) != 0)
        return why;
    ses_make();
    for (k = 0; k < TP_DECKS; k++)              /* onto the first empty deck, if one is (paused): so the first four
                                                 * chosen fill the four */
        if (!eng.deck[k].loaded && !(ui.picking && ui.pick_deck == k)) {
            st.play[k] = st.lk ? st.lk_play : 0u;   /* (locked: with the others) */
            change_tape(k, r);
            rack_onto = (uint8_t)(k + 1u);
            break;
        }
    ui.redraw_lib = 1;
    drv_library();
    return 0;
}

static void rack_add(uint32_t i)                /* entry i of the folder listed (a WAV) onto the rack */
{
    const char *why = rack_put(sl.at, sl_name(i));
    uint32_t n;
    char v[24];
    if (why) {
        lib_pop("NOT ADDED", sl_name(i), why, sk_hint);
        return;
    }
    n = cat(v, 0, sizeof v, "RACK ");
    n = cat_u(v, n, sizeof v, rack_n);
    if (rack_onto) {                            /* (and onto an empty deck) */
        n = cat(v, n, sizeof v, ", TAPE ");
        cat_u(v, n, sizeof v, rack_onto);
    }
    app_say(v, sk.name[rack_n - 1u]);
}

/* the rack's tape r off it, unless a deck plays it (paused: that deck emptied); the tapes after it one place down */
static void rack_remove(uint32_t r)
{
    uint32_t k, i;
    char t[32];
    if (!rack_stick || r >= rack_n)
        return;
    for (k = 0; k < TP_DECKS; k++) {
        const tp_deck_t *d = &eng.deck[k];
        if (d->loaded && st.play[k] && !(st.going >> k & 1u) &&
            (rack_of(d) == r || (d->next_on != TP_CHANGE_NONE && st.tape[k] == r))) {
            static char plays[16];
            uint32_t n;
            tape_word(plays, k);
            for (n = 0; plays[n]; n++)
                ;
            cat(plays, n, sizeof plays, " PLAYS IT");
            for (n = 0; n < sizeof t - 5u && sk.name[r][n]; n++)
                t[n] = sk.name[r][n];
            cat(t, n, sizeof t, ".wav");
            lib_pop("NOT TAKEN OFF", t, plays, "PAUSE IT FIRST");
            return;
        }
    }
    sk_settle();                                /* (a page under way: ended, before the masters move) */
    for (k = 0; k < TP_DECKS; k++) {
        const tp_deck_t *d = &eng.deck[k];
        if (d->loaded && (rack_of(d) == r || st.tape[k] == r))
            deck_off(k);
        else if (st.tape[k] > r)
            st.tape[k]--;
    }
    if (wave.on && wave.of[wave.k] == r)        /* (its waveform being read: dropped) */
        wave.on = wave.reading = 0;
    for (i = 0; i < WAVE_SLOTS; i++)
        if (wave.of[i] == r)
            wave.of[i] = WV_NONE;
        else if (wave.of[i] != WV_NONE && wave.of[i] > r)
            wave.of[i]--;
    for (i = r; i + 1u < rack_n; i++) {
        rack[i] = rack[i + 1u];
        st.lstart[i] = st.lstart[i + 1u];
        st.lend[i] = st.lend[i + 1u];
        wave.slot[i] = wave.slot[i + 1u];
    }
    wave.slot[rack_n - 1u] = WV_NONE;
    for (i = 0; i < sizeof t - 1u && sk.name[r][i]; i++)
        t[i] = sk.name[r][i];
    t[i] = 0;
    sk_remove(r);
    rack_n--;
    ui.picking = 0;
    zoom.until = 0;
    zoom.per = 0;
    zoom.want = zoom.reading = zoom.ready = 0;
    dbg_log("library: \"%s\" off the rack (%u left)", t, rack_n);
    app_say("OFF THE RACK", t);
    apply();
    ui.redraw = ui.redraw_lib = ui.redraw_set = 1;
    drv_library();
}

static void lib_stick(void)                     /* a stick mounted (or its test done): the rack its, empty; its top listed */
{
    sk_settle();
    sk_clear();
    rack_n = 0;
    rack_stick = 1;
    rack_switch();
    lib_ready = 1;
    lib_back_on = 0;
    lib_list("");
    dbg_log("library: the stick's; the rack empty till its WAVs are chosen (SAVE)");
    ses_stick();                                /* (or its session put back) */
}

static void lib_gone(void)                      /* the stick gone (or tested): its tapes off the rack, the decks emptied */
{
    pv_off();
    dub_gone();
    ses_gone();                                 /* (a change not saved yet saved, the stick still there) */
    sk_list_stop();
    lib_ready = lib_back_on = ui.pop = 0;
    ui.redraw_lib = ui.redraw_head = 1;
    if (!rack_stick)
        return;
    sk_settle();                                /* (a page under way: ended) */
    sk_clear();
    rack_flash();
    rack_switch();
    dbg_log("library: off the rack%s", rack_n ? "; the flash's loops on it again" : "");
}

#include "drive.c"                              /* the stick's probe: the settings page's USB PORT row (M1) */
#include "dub.c"                                /* Make dub: a WAV copied onto a tape of /TAPES (M2) */
#include "preview.c"                            /* the library's preview: PLAY on its page (M2) */
#include "session.c"                            /* the session: kept on the stick, put back when it comes in */

#ifdef PLAT_HOST
int app_expect(const char *what, int *got)      /* (app.h) */
{
    if (what[0] == 'd' && what[1] == 'e' && what[2] == 'c' && what[3] == 'k' && what[4] >= '1' && what[4] <= '4' &&
        what[5] == '_') {
        const tp_deck_t *d = &eng.deck[what[4] - '1'];
        if (!strcmp(what + 6, "under"))
            *got = (int)d->underruns;
        else if (!strcmp(what + 6, "stick"))
            *got = d->loaded && d->tape.lba / FL_LBA_GAP > RACK_MAX;
        else if (!strcmp(what + 6, "loaded"))
            *got = d->loaded;
        else if (!strcmp(what + 6, "tape"))     /* (the rack's tape it plays, from 1; 0: none, or not the rack's) */
            *got = rack_of(d) == TP_NONE ? 0 : (int)rack_of(d) + 1;
        else if (!strcmp(what + 6, "play"))
            *got = st.play[what[4] - '1'];
        else if (!strcmp(what + 6, "set"))      /* (its speed set, hundredths; the motor's now) */
            *got = st.speed[what[4] - '1'];
        else if (!strcmp(what + 6, "speed"))
            *got = (int)(d->speed * 100.0f + (d->speed < 0.0f ? -0.5f : 0.5f));
        else if (!strcmp(what + 6, "level"))
            *got = st.set[what[4] - '1'][S_LEVEL];
        else if (!strcmp(what + 6, "start"))    /* (its tape's loop, samples) */
            *got = (int)st.lstart[st.tape[what[4] - '1']];
        else if (!strcmp(what + 6, "end"))
            *got = (int)st.lend[st.tape[what[4] - '1']];
        else if (!strcmp(what + 6, "mute"))
            *got = st.mute[what[4] - '1'];
        else if (!strcmp(what + 6, "echo"))     /* (its sends and filter, %) */
            *got = st.set[what[4] - '1'][S_ECHO];
        else if (!strcmp(what + 6, "verb"))
            *got = st.set[what[4] - '1'][S_VERB];
        else if (!strcmp(what + 6, "filter"))
            *got = st.set[what[4] - '1'][S_FILTER];
        else if (!strcmp(what + 6, "held"))     /* (the lock holds it; places it lost) */
            *got = d->lk_on;
        else if (!strcmp(what + 6, "lost"))
            *got = (int)d->lk_lost;
        else if (!strcmp(what + 6, "ms"))       /* (its head, ms from its loop's start) */
            *got = d->loaded ? ((int)d->pos - (int)st.lstart[st.tape[what[4] - '1']]) * 1000 / (int)d->tape.rate : 0;
        else if (!strcmp(what + 6, "goal"))     /* (the speed the engine is set to, thousandths: a bend's in it) */
            *got = (int)(d->p.speed * 1000.0f + (d->p.speed < 0.0f ? -0.5f : 0.5f));
        else {                                  /* (a setting of its own by its dial's name: deck1_AGE) */
            uint32_t i;
            for (i = 0; i < NS && strcmp(what + 6, DIAL_NAME[i]); i++)
                ;
            if (i == NS)
                return 0;
            *got = st.set[what[4] - '1'][i];
        }
        return 1;
    }
    if (!strcmp(what, "ses_saves"))             /* (sessions saved; its number; tapes put back, left out; loading) */
        *got = (int)ses.saves;
    else if (!strcmp(what, "ses_num"))
        *got = (int)ses.num;
    else if (midi_expect(what, got))
        return 1;
    else if (!strcmp(what, "ses_back"))
        *got = (int)ses.back;
    else if (!strcmp(what, "ses_missing"))
        *got = (int)ses.missing;
    else if (!strcmp(what, "ses_loading"))
        *got = ses.loading;
    else if (!strcmp(what, "lock"))
        *got = st.lk;
    else if (!strcmp(what, "page"))             /* (the page shown: 0 HOME .. 4 SOLO) */
        *got = st.page;
    else if (!strcmp(what, "moved")) {          /* (settings not as at first: every tape's, its speed and mute, the
                                                 * effects' own, the lock: SHIFT + SAVE's, none) */
        uint32_t k, i;
        *got = (st.time_ms != 450u) + (st.lk != 0u) + (st.lk_speed != 100) + (st.lk_play != 0u);
        for (i = 0; i < NFXS; i++)
            *got += st.fxs[i] != fxs0[i];
        for (k = 0; k < TP_DECKS; k++) {
            *got += (st.speed[k] != 100) + (st.mute[k] != 0u) + (st.play[k] != 0u);
            for (i = 0; i < NS; i++)
                *got += st.set[k][i] != SET0[i];
        }
    } else if (!strcmp(what, "echo_time"))        /* (the echo's time, ms: the effects' own) */
        *got = st.time_ms;
    else if (!strcmp(what, "ask"))              /* (SHIFT + FX asking: the deck, from 1; SHIFT + SAVE: 5; 0: none) */
        *got = ui.ask != 0u && plat_ms() - ui.ask < ASK_MS ? (int)ui.ask_what + 1 : 0;
    else if (what[0] == 'f' && what[1] == 'x' && what[2] == '_') {   /* (the effects' own, as the session has them) */
        uint32_t i;
        for (i = 0; i < NFXS && strcmp(what + 3, SES_FX[i]); i++)
            ;
        if (i == NFXS)
            return 0;
        *got = st.fxs[i];
    } else if (!strcmp(what, "lk_speed"))
        *got = st.lk_speed;
    else if (!strcmp(what, "lk_play"))
        *got = st.lk_play;
    else if (!strcmp(what, "rewind"))           /* (REWIND ALL waiting for its pages) */
        *got = eng.rewind;
    else if (!strcmp(what, "rack"))
        *got = (int)rack_n;
    else if (!strcmp(what, "rack_stick"))
        *got = rack_stick;
    else if (!strcmp(what, "sk_pages"))
        *got = (int)sk.pages;
    else if (!strcmp(what, "sk_errors"))
        *got = (int)sk.errors;
    else if (!strcmp(what, "io_errors"))
        *got = (int)eng.io_errors;
    else if (!strcmp(what, "sk_ramp_ok"))       /* (a test stick's pages, right and wrong: stick.c) */
        *got = (int)sk.ramp_ok;
    else if (!strcmp(what, "sk_ramp_bad"))
        *got = (int)sk.ramp_bad;
    else if (!strcmp(what, "wave_reads"))       /* (waveforms read; the selected deck's tape's kept and read) */
        *got = (int)wave.reads;
    else if (!strcmp(what, "wave_sel"))
        *got = wave.slot[st.tape[st.sel]] != WV_NONE && wave.done[wave.slot[st.tape[st.sel]]];
    else if (!strcmp(what, "lib_on"))
        *got = ui.lib_on;
    else if (!strcmp(what, "lib_state"))        /* (the listing: 0 none, 1 reading, 2 done, 3 not opened) */
        *got = sl.state;
    else if (!strcmp(what, "lib_rows"))         /* (the page's rows: "..", the folders, the WAVs) */
        *got = (int)lib_rows();
    else if (!strcmp(what, "lib_cur"))
        *got = ui.lib_cur;
    else if (!strcmp(what, "lib_pop"))         /* (a refusal shown on the page) */
        *got = ui.pop;
    else if (!strcmp(what, "pv_on"))           /* (the preview: on; one playing; pages read; frames held) */
        *got = pv.on;
    else if (!strcmp(what, "pv_play"))
        *got = pv.play && !pv.stop;
    else if (!strcmp(what, "pv_pages"))
        *got = (int)pv.read_n;
    else if (!strcmp(what, "pv_under"))
        *got = (int)pv.under;
    else if (!strcmp(what, "sk_pool"))          /* (the maps' words) */
        *got = (int)sk.pool_n;
    else if (!strcmp(what, "dub_state"))        /* (0 none, 1 asking, 2 being made, 3 to be named, 4 failed) */
        *got = dub.state;
    else if (!strcmp(what, "dub_made"))         /* (dubs made, failed or stopped) */
        *got = (int)dub.made_n;
    else if (!strcmp(what, "dub_failed"))
        *got = (int)dub.failed_n;
    else if (!strcmp(what, "dub_pct"))
        *got = dub_making() ? (int)dub_pct() : -1;
    else if (!strcmp(what, "dub_sh"))           /* (its speed: the rate halved so many times) */
        *got = dub.sh;
    else if (!strcmp(what, "rack_ok")) {        /* (the rack and the masters agree: their maps one after another, each
                                                 * its own length; ids apart; each tape where its id says) */
        uint32_t r, q;
        *got = !rack_stick || rack_n == sk.n;
        for (r = 0; rack_stick && r < sk.n; r++) {
            uint32_t end = r + 1u < sk.n ? sk.mo[r + 1u] : sk.pool_n;
            if (sk.pool[sk.mo[r]] != end - sk.mo[r] || rack[r].lba != sk_lba(r) || rack[r].len != sk.w[r].len)
                *got = 0;
            for (q = 0; q < r; q++)
                if (sk.id[q] == sk.id[r])
                    *got = 0;
        }
        if (rack_stick && sk.n && sk.mo[0] != 0u)
            *got = 0;
    } else if (!strcmp(what, "zoom_views"))     /* (a stick's zoomed views read; their columns wrong) */
        *got = (int)zoom.views;
    else if (!strcmp(what, "zoom_bad"))
        *got = (int)zoom.bad;
    else if (!strcmp(what, "zoom_at"))          /* (the view shown: its first sample, in hundredths of a second) */
        *got = zoom.per ? (int)(zoom.at / (rack[zoom.k].rate / 100u)) : -1;
    else
        return 0;
    return 1;
}
#endif

static void caps(char *d, const char *s, uint32_t max)   /* s in capitals, as FONT_T has them (32 .. 95) */
{
    uint32_t i;
    for (i = 0; i < max && s && s[i]; i++) {
        char c = s[i];
        if (c >= 'a' && c <= 'z')
            c = (char)(c - 32);
        else if (c < 32 || (unsigned char)c > 95u)
            c = '-';
        d[i] = c;
    }
    d[i] = 0;
}

void app_say(const char *a, const char *b)
{
    caps(ui.msg[0], a, 23u);
    caps(ui.msg[1], b, 23u);
    ui.msg_until = plat_ms() + 1300u;
    ui.redraw_head = 1;
    if (ann_on()) {
        char t[48];
        uint32_t n = 0, i;
        for (i = 0; ui.msg[0][i] && n < 46u; i++)
            t[n++] = ui.msg[0][i];
        t[n++] = ' ';
        for (i = 0; ui.msg[1][i] && n < 47u; i++)
            t[n++] = ui.msg[1][i];
        t[n] = 0;
        ann_say(t, 0, ANN_NOW);
    }
}

static char *put_u(char *t, uint32_t v)         /* v in decimal; the end */
{
    char b[12];
    int n = 0;
    do
        b[n++] = (char)('0' + v % 10u);
    while ((v /= 10u) && n < 10);
    while (n)
        *t++ = b[--n];
    *t = 0;
    return t;
}

static void tape_word(char *t, uint32_t k)      /* "TAPE n" */
{
    caps(t, "TAPE ", 8u);
    t[5] = (char)('1' + k);
    t[6] = 0;
}

static uint32_t dial(uint32_t j) { return DIALS[st.page][st.bank[st.page]][j]; }   /* what K(j+1) turns */

static void knob_text(uint32_t j, char *t, const char **unit)   /* K(j+1)'s value */
{
    uint32_t d = dial(j), v;
    *unit = "";
    if (d == D_SPEED) {                         /* x, to hundredths (below 0: backwards) */
        dbg_c2(st.speed[st.sel], t);
        *unit = "X";
        return;
    }
    if (d == D_TAPE) {                          /* its place on the rack (turning: the one it would change to), of all */
        static char of[8];
        int pick = ui.picking && ui.pick_deck == st.sel;
        if (pick ? ui.pick < 0 : !eng.deck[st.sel].loaded) {   /* (EMPTY) */
            t[0] = '-';
            t[1] = 0;
        } else
            put_u(t, (pick ? (uint32_t)ui.pick : st.tape[st.sel]) + 1u);
        if (rack_n) {
            of[0] = '/';
            put_u(of + 1, rack_n);
            *unit = of;
        }
        return;
    }
    if (d == D_START || d == D_END) {           /* seconds into the tape, to hundredths */
        uint32_t r = st.tape[st.sel];
        if (!eng.deck[st.sel].loaded) {
            t[0] = '-';
            t[1] = 0;
            return;
        }
        dbg_c2((int32_t)((float)(d == D_START ? st.lstart[r] : st.lend[r]) * 100.0f / (float)rack[r].rate + 0.5f), t);
        *unit = "S";
        return;
    }
    if (d >= D_M1 && d <= D_M4) {               /* SOLO: the tape on, or muted */
        const char *w = st.mute[d - D_M1] ? "MUTE" : "ON";
        for (v = 0; w[v]; v++)
            t[v] = w[v];
        t[v] = 0;
        return;
    }
    if (d == D_TIME) {
        v = st.time_ms;
        *unit = "MS";
    } else if (d >= D_FDBK) {
        v = FXS(d);
    } else {
        v = st.set[st.sel][d];
        if (d == S_FILTER) {                    /* OFF, or how far, LP (left) or HP (right) */
            if (v == 50u) {
                t[0] = 'O';
                t[1] = t[2] = 'F';
                t[3] = 0;
                return;
            }
            *unit = v < 50u ? "LP" : "HP";
            v = v < 50u ? (50u - v) * 2u : (v - 50u) * 2u;
        }
        if (d == S_PAN) {                       /* C, or L / R and how far */
            if (v == 50u) {
                t[0] = 'C';
                t[1] = 0;
                return;
            }
            *t++ = v < 50u ? 'L' : 'R';
            v = v < 50u ? (50u - v) * 2u : (v - 50u) * 2u;
        }
    }
    put_u(t, v);
}

static float knob_frac(uint32_t j)              /* the value's bar: 0 .. 1 (PAN, FILTER and SPEED: -1 .. 1, from the
                                                 * middle) */
{
    uint32_t d = dial(j);
    uint32_t r = st.tape[st.sel], len = eng.deck[st.sel].loaded ? rack[r].len : 0u;
    int pick = ui.picking && ui.pick_deck == st.sel;
    float f = d == D_SPEED ? (float)st.speed[st.sel] * (1.0f / 200.0f)
              : d == D_TAPE ? (pick ? ui.pick >= 0 : eng.deck[st.sel].loaded) && rack_n
                                  ? (float)((pick ? (uint32_t)ui.pick : st.tape[st.sel]) + 1u) / (float)rack_n : 0.0f
              : d == D_START || d == D_END ? (len ? (float)(d == D_START ? st.lstart[r] : st.lend[r]) / (float)len
                                                  : 0.0f)
              : d >= D_M1 && d <= D_M4 ? (st.mute[d - D_M1] ? 0.0f : 1.0f)
              : d == D_TIME ? (float)st.time_ms / (fx_echo_max() * 1000.0f)
              : d == D_FDBK ? (float)FXS(d) * (1.0f / 105.0f)
              : d >= D_FDBK ? (float)FXS(d) * 0.01f
              : d == S_PAN || d == S_FILTER ? (float)st.set[st.sel][d] * 0.02f - 1.0f
              : (float)st.set[st.sel][d] * 0.01f;
    return fm_clampf(f, -1.0f, 1.0f);
}

static uint32_t cat(char *d, uint32_t n, uint32_t max, const char *s)   /* s after d's n chars: the new length */
{
    while (*s && n + 1u < max)
        d[n++] = *s++;
    d[n] = 0;
    return n;
}

static uint32_t cat_u(char *d, uint32_t n, uint32_t max, uint32_t v)   /* v in digits after d's n chars */
{
    char b[12];
    uint32_t m = 0;
    do
        b[m++] = (char)('0' + v % 10u);
    while ((v /= 10u) && m < sizeof b);
    while (m && n + 1u < max)
        d[n++] = b[--m];
    d[n] = 0;
    return n;
}

static void dbg_page_values(void)
{
    char line[96], v[12], a[12];
    const char *u;
    uint32_t sel = st.sel, k, j, n;
    for (k = 0; k < TP_DECKS; k++) {            /* the selected tape's; after a SHIFT turn, every tape's */
        if (k != sel && !ui.knob_all)
            continue;
        st.sel = (uint8_t)k;
        for (n = 0, line[0] = 0, j = 0; j < 4u; j++) {
            if (dial(j) == D_NONE)
                continue;
            knob_text(j, v, &u);
            n = cat(line, n, sizeof line, n ? ", " : "");
            n = cat(line, n, sizeof line, DIAL_NAME[dial(j)]);
            n = cat(line, n, sizeof line, " ");
            n = cat(line, n, sizeof line, v);
            n = cat(line, n, sizeof line, u);
        }
        dbg_log("tape %u %s %u: %s; speed %s", k + 1u, PAGE_NAME[st.page], st.bank[st.page] + 1u, line,
                dbg_c2(st.speed[k], a));
    }
    st.sel = (uint8_t)sel;
    ui.knob_all = 0;
}

static void knob_flush(void)                    /* a turn not logged yet: logged now, before the page or tape changes */
{
    if (dl.knob_at) {
        dl.knob_at = 0;
        dbg_page_values();
    }
}

static void lock_speeds(void);
static int32_t lock_most(void);
static void speed_turn(int32_t e)               /* the selected tape's speed (SHIFT: every tape's, each moved the
                                                 * same), through 0 into reverse; locked, the transport's (every
                                                 * tape's in proportion) */
{
    uint32_t k;
    if (st.lk) {
        st.lk_speed = (int16_t)clamp(st.lk_speed + SPEED_STEP[cfg.step] * e, -lock_most(), lock_most());
        lock_speeds();
    }
    for (k = 0; k < TP_DECKS && !st.lk; k++)
        if (k == st.sel || ui.shift) {
            st.speed[k] = (int16_t)clamp(st.speed[k] + SPEED_STEP[cfg.step] * e, -200, 200);
            st.trim[k] = 1.0f;
        }
    if (ui.shift)
        ui.knob_all = 1;
    apply();
    dl.knob_at = plat_ms();
    ui.redraw = ui.redraw_set = 1;
}

/* EDIT's START or END (SHIFT: every tape's): a detent 10 ms of the tape (or a thousandth of it, on a long one), the
 * steps growing as the square of a fast turn's detents; the loop kept at least 50 ms. The loop is the tape's (two
 * decks with one tape share it). START moved, the tape goes to it (tp_seek: the old place fades out), so the new start
 * is heard at once (a change cued: it starts there anyway); END moved, a head past it goes round to the start through
 * the splice's fade (the engine's) */
static int loop_put(uint32_t r, uint32_t d, int32_t at);
static void loop_turn(uint32_t d, int32_t e)
{
    uint32_t k, done = 0;
    for (k = 0; k < TP_DECKS; k++) {
        uint32_t r = st.tape[k];
        int32_t len, rate = (int32_t)rack[r].rate, step;
        if ((k != st.sel && !ui.shift) || !eng.deck[k].loaded || (done >> r & 1u))
            continue;
        done |= 1u << r;
        len = (int32_t)rack[r].len;
        step = rate / 100 > len / 1000 ? rate / 100 : len / 1000;
        step *= e * (e < 0 ? -e : e);
        (void)loop_put(r, d, (int32_t)(d == D_START ? st.lstart[r] : st.lend[r]) + step);
    }
    for (k = 0; k < TP_DECKS && d == D_START; k++)   /* (each deck on a tape whose start moved) */
        if ((done >> st.tape[k] & 1u) && eng.deck[k].loaded && eng.deck[k].next_on == TP_CHANGE_NONE)
            tp_seek(&eng, k, st.lstart[st.tape[k]]);
    zoom.until = plat_ms() + 2000u;             /* the waveform zoomed in round it (the selected tape's) */
    zoom.end = d == D_END;
    if (ui.shift)
        ui.knob_all = 1;
    apply();
    dl.knob_at = plat_ms();
    ui.redraw = ui.redraw_set = 1;
}

static int loop_put(uint32_t r, uint32_t d, int32_t at)   /* tape r's START or END at sample at, or as near it as the
                                                 * shortest loop lets it (0: a tape too short to have one) */
{
    int32_t len = (int32_t)rack[r].len, rate = (int32_t)rack[r].rate,
            minl = rate / 20 > (int32_t)TP_MIN_LOOP ? rate / 20 : (int32_t)TP_MIN_LOOP;
    if (len < 2 * minl)
        return 0;
    if (d == D_START)
        st.lstart[r] = (uint32_t)clamp(at, 0, (int32_t)st.lend[r] - minl);
    else
        st.lend[r] = (uint32_t)clamp(at, (int32_t)st.lstart[r] + minl, len);
    return 1;
}

static void pick_turn(int32_t e);               /* (HOME's TAPE: below) */
static void tape_mute(uint32_t k, int on);      /* (SOLO's dials: below) */
static void knob_turn(uint32_t j, int32_t e)
{
    uint32_t d = dial(j), k;
    if (d == D_NONE)
        return;
    if (d == D_SPEED) {
        speed_turn(e);
        return;
    }
    if (d == D_TAPE) {                          /* (the selected deck's alone, SHIFT or not) */
        pick_turn(e);
        return;
    }
    if (d == D_START || d == D_END) {
        loop_turn(d, e);
        return;
    }
    if (d >= D_M1 && d <= D_M4) {               /* SOLO: right on, left muted (SHIFT or not: that tape's) */
        if (!st.mute[d - D_M1] != (e > 0))
            tape_mute(d - D_M1, e < 0);
        ui.redraw_set = 1;
        return;
    }
    if (d == D_TIME) {                          /* the effects': the four tapes' own */
        st.time_ms = (uint16_t)clamp(st.time_ms + 10 * e, 20, (int32_t)(fx_echo_max() * 1000.0f));
    } else if (d >= D_FDBK) {
        FXS(d) = (uint8_t)clamp(FXS(d) + 2 * e, 0, d == D_FDBK ? 105 : 100);   /* (FDBK past 100: the runaway) */
    } else {                                    /* the tape's own; SHIFT: every tape's, each moved the same */
        for (k = 0; k < TP_DECKS; k++)
            if (k == st.sel || ui.shift)
                st.set[k][d] = (uint8_t)clamp(st.set[k][d] + (d == S_PAN || d == S_FILTER ? 1 : 2) * e, 0, 100);
        if (ui.shift)
            ui.knob_all = 1;
    }
    apply();
    dl.knob_at = plat_ms();
    ui.redraw_set = 1;
}

static void select_tape(uint32_t k)
{
    char t[8];
    if (k == st.sel)
        return;
    knob_flush();
    st.sel = (uint8_t)k;
    zoom.until = 0;                             /* (EDIT: the new tape's whole waveform) */
    tape_word(t, k);
    app_say(t, eng.deck[k].loaded ? rack_name(st.tape[k]) : "NO TAPE");
    dbg_log("tape %u selected", k + 1u);
    ui.redraw = ui.redraw_head = ui.redraw_set = 1;
}

/* deck k onto the rack's tape r: CHANGE TAPE at once, or as the tape playing comes round its loop (cued: the
 * cassette names the new one and its counter says CUED; a paused deck changes at once). Turned back to the tape
 * playing, a cued change is called off. The deck keeps its own settings and plays on; the tape brings its own loop
 * (tp_change: no gap, no click; the engine keeps the old loop till it changes) */
static void change_tape(uint32_t k, uint32_t r)
{
    const tp_deck_t *d = &eng.deck[k];
    uint32_t on = rack_of(d);                   /* the tape the engine plays */
    int when = cfg.change && st.play[k] && d->loaded ? TP_CHANGE_LOOP : TP_CHANGE_NOW;
    if (r >= rack_n || (r == st.tape[k] && d->loaded && (on == r || d->next_on) && !(st.going >> k & 1u)))
        return;
    st.going &= (uint8_t)~(1u << k);            /* (being emptied: it takes this one instead) */
    st.tape[k] = (uint8_t)r;
    if (r == on) {
        tp_change(&eng, k, 0, 0, st.lstart[r], st.lend[r]);
        dbg_log("tape %u: its change called off, on \"%s\" still", k + 1u, rack_name(r));
    } else {
        tp_tape_t t = rack_tape(r);
        tp_change(&eng, k, &t, when, st.lstart[r], st.lend[r]);
        dbg_log("tape %u onto \"%s\" (%u of %u) %s", k + 1u, rack_name(r), r + 1u, rack_n,
                when == TP_CHANGE_LOOP ? "as it comes round" : "at once");
    }
    apply();                                    /* (after tp_change: the new loop's ends) */
    zoom.until = 0;
    ui.redraw = ui.redraw_set = 1;
}

/* HOME's TAPE (K1; the library page's K1 too): the selected deck's tape through the rack (stopping at its ends), named
 * on its cassette, the dial and the top line as the knob turns; the tape changes once the knob rests (PICK_MS: turning
 * past tapes neither plays them nor reads them). Before the rack's first, EMPTY: at rest there, the deck's tape comes
 * off (faded out, if it plays) */
#define PICK_MS 330u
static void pick_go(void)                       /* the turn's tape onto its deck, or its deck emptied */
{
    uint32_t k = ui.pick_deck;
    ui.picking = 0;
    if (ui.pick >= 0) {
        change_tape(k, (uint32_t)ui.pick);
    } else if (eng.deck[k].loaded && !(st.going >> k & 1u)) {
        deck_empty(k);
        dbg_log("tape %u emptied (TAPE)", k + 1u);
        apply();
    }
    ui.redraw = ui.redraw_set = 1;
}

static void pick_turn(int32_t e)
{
    char t[8], s[24];
    uint32_t n = 0;
    int32_t from = ui.pick;
    if (!rack_n) {
        app_say("RACK EMPTY", "SAVE: THE LIBRARY");
        return;
    }
    if (ui.picking && ui.pick_deck != st.sel)   /* (another deck selected mid-turn: the first one's goes) */
        pick_go();
    if (!ui.picking || ui.pick_deck != st.sel) {
        ui.pick_deck = st.sel;
        ui.picking = 1;                         /* (an empty deck, or one being emptied: from EMPTY) */
        from = eng.deck[st.sel].loaded && !(st.going >> st.sel & 1u) ? (int32_t)st.tape[st.sel] : -1;
    }
    ui.pick = (int16_t)clamp(from + e, -1, (int32_t)rack_n - 1);
    ui.pick_at = plat_ms();
    if (ui.pick < 0) {
        cat(s, n, sizeof s, "EMPTY");
    } else {
        n = cat_u(s, n, sizeof s, (uint32_t)ui.pick + 1u);
        n = cat(s, n, sizeof s, "/");
        n = cat_u(s, n, sizeof s, rack_n);
        n = cat(s, n, sizeof s, " ");
        cat(s, n, sizeof s, rack_name((uint32_t)ui.pick));
    }
    tape_word(t, st.sel);
    app_say(t, s);
    ui.redraw = ui.redraw_set = 1;
}

/* SHIFT + FX: the selected tape's effects (its sends and its filter) as they are at first (the effects' own settings,
 * which the four tapes share, stay). SHIFT + SAVE: everything cleared, a clean start: every deck emptied (faded out,
 * if it plays) and stopped, the lock off, every mute (and so a solo) off, every tape's settings (its level, pan,
 * character, sends, filter, wobble; its speed x1.00) and the effects' own as at first; the rack stays. Each asked first on the top line, done once it
 * comes again within ASK_MS (any other press, or the time, and nothing changes) */
static void fx_reset(uint32_t k)
{
    static const uint8_t FX_SET[] = {S_ECHO, S_VERB, S_CHORUS, S_FLANGE, S_FILTER};
    uint32_t i;
    for (i = 0; i < sizeof FX_SET; i++)
        st.set[k][FX_SET[i]] = SET0[FX_SET[i]];
}

static void ask(uint32_t what)
{
    char t[8], s[24];
    uint32_t n, k;
    if (what < TP_DECKS)
        tape_word(t, what);
    if (!ui.ask || ui.ask_what != what || plat_ms() - ui.ask >= ASK_MS) {
        ui.ask = plat_ms() | 1u;
        ui.ask_what = (uint8_t)what;
        if (what < TP_DECKS) {
            n = cat(s, 0, sizeof s, "RESET ");
            n = cat(s, n, sizeof s, t);
            cat(s, n, sizeof s, " FX?");
            app_say(s, "SHIFT+FX: YES");
        } else {
            app_say("CLEAR EVERYTHING?", "SHIFT+SAVE: YES");
        }
        ui.msg_until = plat_ms() + ASK_MS;
        return;
    }
    ui.ask = 0;
    knob_flush();
    if (what < TP_DECKS) {
        fx_reset(what);
        dbg_log("tape %u: its effects reset (SHIFT + FX)", what + 1u);
        app_say(t, "FX RESET");
    } else {
        uint32_t i;
        ui.picking = 0;                         /* (a TAPE turn under way: not changed to) */
        st.lk = st.lk_play = 0;                 /* (the lock off: apply's tp_lock) */
        st.lk_speed = 100;
        for (k = 0; k < TP_DECKS; k++) {
            deck_empty(k);                      /* (a playing one faded out, then stopped: deck_off) */
            for (i = 0; i < NS; i++)            /* every setting of its own as at first */
                st.set[k][i] = SET0[i];
            st.speed[k] = 100;                  /* (x1.00, forward) */
            st.trim[k] = st.lk_ratio[k] = 1.0f;
            st.mute[k] = 0;                     /* (no mute, no solo) */
            md_bend[k] = md_bend[TP_DECKS] = md_bend_lk = 1.0f;   /* (nor a MIDI bend) */
        }
        st.time_ms = 450;                       /* (and the effects' own: defaults') */
        for (k = 0; k < NFXS; k++)
            st.fxs[k] = fxs0[k];
        dbg_log("cleared (SHIFT + SAVE): every deck emptied and stopped, unlocked, unmuted, every setting and effect "
                "as at first");
        app_say("ALL CLEARED", "");
    }
    apply();
    ui.redraw = ui.redraw_head = ui.redraw_set = 1;
}

static void page_say(void)                      /* the page, and which set of it (when it has more than one) */
{
    app_say(PAGE_NAME[st.page], PAGE_SETS[st.page] > 1u ? SET_NAME[st.page][st.bank[st.page]] : "");
}

static int32_t wrap(int32_t v, int32_t n) { return ((v % n) + n) % n; }

static void lock_play(int on);
static void tape_play(uint32_t k, int on)       /* one tape plays or pauses (the motor glides; it stays where it is);
                                                 * locked, the transport (every tape) */
{
    char t[8];
    tape_word(t, k);
    if (st.lk) {
        lock_play(!st.lk_play);
        return;
    }
    if (!eng.deck[k].loaded) {
        app_say(t, "NO TAPE");
        return;
    }
    st.play[k] = (uint8_t)(on != 0);
    apply();
    app_say(t, on ? "PLAY" : "PAUSE");
    dbg_log("tape %u %s", k + 1u, on ? "plays" : "pauses");
    dl.next = plat_ms() + 1000u;                /* (a stat line a second in) */
    ui.redraw = 1;
}

static void all_play(int on)                    /* every tape there is plays, or pauses */
{
    uint32_t k;
    if (st.lk) {
        lock_play(on);
        return;
    }
    for (k = 0; k < TP_DECKS; k++)
        if (eng.deck[k].loaded)
            st.play[k] = (uint8_t)(on != 0);
    apply();
    app_say("ALL TAPES", on ? "PLAY" : "PAUSE");
    dbg_log("SHIFT PLAY: all tapes %s", on ? "play" : "pause");
    dl.next = plat_ms() + 1000u;
    ui.redraw = 1;
}

static void tape_reverse(uint32_t k)            /* REVERSE: the same speed the other way (the motor glides round);
                                                 * locked, the transport's (every tape turns round) */
{
    char t[8];
    if (st.lk) {
        st.lk_speed = (int16_t)-st.lk_speed;
        lock_speeds();
        apply();
        app_say("ALL TAPES", st.lk_speed < 0 ? "REVERSE" : "FORWARD");
        dbg_log("lock: the transport %s", st.lk_speed < 0 ? "reversed" : "forward again");
        ui.redraw = ui.redraw_set = 1;
        return;
    }
    st.speed[k] = (int16_t)-st.speed[k];
    apply();
    tape_word(t, k);
    app_say(t, st.speed[k] < 0 ? "REVERSE" : "FORWARD");
    dbg_log("tape %u %s", k + 1u, st.speed[k] < 0 ? "reversed" : "forward again");
    ui.redraw = ui.redraw_set = 1;
}

static void tape_mute(uint32_t k, int on)       /* a tape muted (its level, and so its sends, to 0) or not */
{
    char t[8];
    st.mute[k] = (uint8_t)(on != 0);
    apply();
    tape_word(t, k);
    app_say(t, on ? "MUTE" : "UNMUTE");
    dbg_log("tape %u %s", k + 1u, on ? "muted" : "unmuted");
    ui.redraw = ui.redraw_set = 1;              /* (SOLO's dials: the mutes, from the keys too) */
}

/* SEL held: the selected tape soloed, every other muted (it unmuted); already the only one on, every tape unmuted.
 * (SEL pressed: the SOLO page, each tape's MUTE on a dial) */
static int soloed(uint32_t k)                   /* it alone is on */
{
    uint32_t i, alone = !st.mute[k];
    for (i = 0; i < TP_DECKS; i++)
        if (i != k && !st.mute[i])
            alone = 0;
    return (int)alone;
}

static void solo_set(uint32_t s, int on)
{
    char t[8];
    uint32_t k;
    for (k = 0; k < TP_DECKS; k++)
        st.mute[k] = (uint8_t)(on && k != s);
    apply();
    tape_word(t, s);
    app_say(on ? "SOLO" : "SOLO OFF", on ? t : "ALL TAPES ON");
    dbg_log(on ? "tape %u soloed" : "solo off: every tape unmuted", s + 1u);
    ui.redraw = ui.redraw_set = 1;
}

static void solo(void) { solo_set(st.sel, !soloed(st.sel)); }

/* SEQ: the lock, pressed (every tape on one transport, as one machine: docs/DESIGN.md §4.2), and REWIND ALL, held.
 * Locked, each tape runs at its share of the transport's speed (its own as the lock came on) and keeps its place
 * against the others; PLAY, PRESET, SPEED, REVERSE, DRAG and PUSH, on any tape, move the transport (MUTE, the levels,
 * the sends, the character, THROW and DAMAGE stay each tape's). Unlocked, each tape goes on at its speed, its own */
#define HOLD_MS 500u                            /* a button held this long does its other thing (SEQ: REWIND ALL; REC on
                                                 * the library page: a dub), once a hold */
static void lock_speeds(void)                   /* each tape's speed, its share of the transport's (to hundredths) */
{
    uint32_t k;
    for (k = 0; k < TP_DECKS; k++) {
        float v = st.lk_ratio[k] * (float)st.lk_speed;
        st.speed[k] = (int16_t)(v >= 0.0f ? v + 0.5f : v - 0.5f);
        st.trim[k] = st.speed[k] ? v / (float)st.speed[k] : 1.0f;
    }
}

static int32_t lock_most(void)                  /* the transport's fastest, hundredths: no tape past x2 (x4 at most) */
{
    uint32_t k;
    float r = 0.5f;
    for (k = 0; k < TP_DECKS; k++) {
        float a = st.lk_ratio[k] < 0.0f ? -st.lk_ratio[k] : st.lk_ratio[k];
        r = a > r ? a : r;
    }
    return (int32_t)(200.0f / r);
}

static void lock_play(int on)                   /* the transport runs, or stops (every tape's motor glides) */
{
    uint32_t k, n = 0;
    for (k = 0; k < TP_DECKS; k++)
        if (eng.deck[k].loaded) {
            st.play[k] = (uint8_t)(on != 0);
            n++;
        }
    if (!n) {
        app_say("LOCK", "NO TAPES");
        return;
    }
    st.lk_play = (uint8_t)(on != 0);
    apply();
    app_say("ALL TAPES", on ? "PLAY" : "PAUSE");
    dbg_log("lock: the transport %s", on ? "plays" : "stops");
    dl.next = plat_ms() + 1000u;
    ui.redraw = 1;
}

static void lock_set(int on)
{
    uint32_t k;
    char a[4][12], b[12];
    if (on && !st.lk) {                         /* each tape's share, its speed now; the transport playing if any tape
                                                 * was (then a paused one starts with it) */
        st.lk_play = playing() != 0u;
        st.lk_speed = 100;
        for (k = 0; k < TP_DECKS; k++) {
            st.lk_ratio[k] = (float)st.speed[k] * 0.01f * st.trim[k];
            if (eng.deck[k].loaded)
                st.play[k] = st.lk_play;
        }
        lock_speeds();
    }
    st.lk = (uint8_t)(on != 0);
    apply();
    app_say("LOCK", on ? "ON" : "OFF");
    if (on)
        dbg_log("lock on: tapes at x%s x%s x%s x%s, %s", dbg_c2(st.speed[0], a[0]), dbg_c2(st.speed[1], a[1]),
                dbg_c2(st.speed[2], a[2]), dbg_c2(st.speed[3], a[3]), st.lk_play ? "playing" : "stopped");
    else
        dbg_log("lock off at x%s; lost places %u %u %u %u", dbg_c2(st.lk_speed, b), eng.deck[0].lk_lost,
                eng.deck[1].lk_lost, eng.deck[2].lk_lost, eng.deck[3].lk_lost);
    ui.redraw = ui.redraw_head = ui.redraw_set = 1;
}

static void rewind_all(void)                    /* every tape to its loop's start (its end, backwards), at once */
{
    uint32_t k, n = 0;
    for (k = 0; k < TP_DECKS; k++)
        n += eng.deck[k].loaded;
    if (!n) {
        app_say("REWIND ALL", "NO TAPES");
        return;
    }
    tp_rewind(&eng);
    app_say("REWIND ALL", "");
    dbg_log("SEQ held: REWIND ALL, %u tapes%s", n, st.lk ? " (locked)" : "");
}

/* the settings page (GLO): a row a setting; SELECT picks one, K1-K4 change it (ALGO does nothing there); GLO again, or
 * a page's button, closes it, saving what changed. The rest (PLAY, PRESET, the keys) work on as ever */
enum { ST_LIVE1, ST_LIVE2, ST_LIVE3, ST_DRAG, ST_MOTOR, ST_STEP, ST_WAVLOOPS, ST_CHANGE, ST_ACCENT,
       ST_USB,                                  /* (drive.c's: the port, never saved) */
       ST_RESUME,                               /* (session.c's: the session kept on the stick) */
       ST_MIDI, ST_MIDICH, ST_MONITOR,          /* (midi.c's: what it takes; its five channels; the last message) */
       NST };
#define CFG_ROWS 5                              /* the rows the page shows at once */

#include "midi.c"                               /* MIDI in: the transport, control and program changes */

static void lib_open(int on);

static void settings_open(int on)
{
    if (!on == !ui.cfg_on)
        return;
    ui.cfg_on = (uint8_t)(on != 0);
    if (on) {
        lib_open(0);
        knob_flush();
        app_say("SETTINGS", "");
    } else if (ui.cfg_dirty) {                  /* (the store's erase is sliced: the sound plays on) */
        int err = plat_store_save(OBJ_SETTINGS, &cfg, sizeof cfg);
        ui.cfg_dirty = 0;
        app_say("SETTINGS", err ? "NOT SAVED" : "SAVED");
        cfg_log(err ? "NOT SAVED" : "saved");
    }
    lcd_fill(0, 0, 240, 240, C_BLACK);
    ui.redraw = ui.redraw_head = ui.redraw_set = ui.redraw_cfg = 1;
}

static void cfg_turn(int32_t e)                 /* the row's setting, a detent at a time (each stops at its ends) */
{
    uint32_t k;
    switch (ui.cur) {
    case ST_LIVE1:
    case ST_LIVE2:
    case ST_LIVE3:
        cfg.live[ui.cur - ST_LIVE1] = (uint8_t)clamp((int32_t)cfg.live[ui.cur - ST_LIVE1] + e, 0, NLB - 1);
        for (k = 0; k < TP_DECKS; k++)          /* (a key held as it changes takes up its new action, if it is one
                                                 * that acts while held) */
            st.held[k] &= (uint8_t)~(1u << (ui.cur - ST_LIVE1));
        break;
    case ST_DRAG:
        cfg.drag_ds = (uint8_t)clamp((int32_t)cfg.drag_ds + 5 * e, 5, 80);
        break;
    case ST_MOTOR:
        cfg.motor_ds = (uint8_t)clamp((int32_t)cfg.motor_ds + e, 0, 30);
        break;
    case ST_STEP:
        cfg.step = (uint8_t)clamp((int32_t)cfg.step + e, 0, NSTEPS - 1);
        break;
    case ST_WAVLOOPS:                           /* (from a tape's next load: here, the next start) */
        cfg.wav_loops = (uint8_t)clamp((int32_t)cfg.wav_loops + e, 0, 1);
        break;
    case ST_CHANGE:
        cfg.change = (uint8_t)clamp((int32_t)cfg.change + e, 0, 1);
        break;
    case ST_RESUME:
        cfg.resume = (uint8_t)clamp((int32_t)cfg.resume + e, 0, 1);
        break;
    case ST_MIDI:
        cfg.midi = (uint8_t)clamp((int32_t)cfg.midi + e, 0, NMI - 1);
        midi_rest();
        break;
    case ST_MIDICH:
        cfg.midi_ch = (uint8_t)clamp((int32_t)cfg.midi_ch + e, 0, (int32_t)MIDI_CH_MOST);
        midi_rest();
        break;
    case ST_MONITOR:                            /* (shown alone) */
        return;
    case ST_USB:                                /* the port: not a setting kept (every start is a device) */
        drv_switch((int)clamp((int32_t)drv.on + e, 0, 2));
        ui.redraw_cfg = 1;
        return;
    default:
        cfg.accent = (uint8_t)clamp((int32_t)cfg.accent + e, 0, NACCENTS - 1);
        accent = ACCENT_RGB[cfg.accent];
        ui.redraw_head = 1;
    }
    apply();
    ui.cfg_dirty = ui.redraw_cfg = 1;
}

/* the library page (SAVE), in place of the tapes: the folder listed, a row an entry (".." first, but at the stick's
 * top; then its folders, then its WAVs and its other sound files (dim, their extension shown: they do not play), each
 * by name; a WAV on the rack marked with its place). It opens on the stick's top, and then where it was left. A WAV is
 * read only when it is chosen: one refused (or a sound file not a WAV) says why and what to do over the last three
 * rows, till a control is used (lib_pop). SELECT picks a row; REC (let go within HOLD_MS) goes into a folder, or puts
 * a WAV on the rack, or takes it off; OCT- goes up a folder; REC held makes a dub of a WAV (dub.c: it asks the speed
 * first, SELECT; REC makes it, OCT- or REC held again does not; while one is made, REC held twice stops it); PLAY
 * plays it (preview.c). OCT+ and SEL do nothing there (SEL, a dub until 2026-12-15, read as "select"). SAVE again,
 * GLO or a page's button closes it. PRESET, K1 (the selected deck's tape, as HOME's TAPE), SHIFT + PLAY and the keys
 * work on as ever */
static void lib_open(int on)
{
    if (!on == !ui.lib_on)
        return;
    ui.lib_on = (uint8_t)(on != 0);
    ui.pop = 0;
    if (dub.state == DB_ASK)                    /* (the page closed: no dub) */
        dub.state = DB_NONE;
    if (!on)                                    /* (nor a preview) */
        pv_off();
    if (on) {
        settings_open(0);
        knob_flush();
        if (lib_ready && sl.state == SL_NONE)
            lib_list(sl.at);
        dbg_log("library: open%s", lib_ready ? "" : " (no stick)");
    }
    lcd_fill(0, 0, 240, 240, C_BLACK);
    ui.redraw = ui.redraw_head = ui.redraw_set = ui.redraw_lib = 1;
}

static void lib_turn(int32_t e)                 /* SELECT: the row (the page scrolls); asking a dub's speed, the speed */
{
    uint32_t n = lib_rows();
    lib_pop_off();
    if (dub.state == DB_ASK) {
        dub_speed(e);
        ui.redraw_lib = 1;
        return;
    }
    if (!n)
        return;
    if ((uint32_t)clamp((int32_t)ui.lib_cur + e, 0, (int32_t)n - 1) != ui.lib_cur)
        pv_moved();                             /* (a preview: the next once the cursor rests) */
    ui.lib_cur = (uint16_t)clamp((int32_t)ui.lib_cur + e, 0, (int32_t)n - 1);
    if (ui.lib_cur < ui.lib_top)
        ui.lib_top = ui.lib_cur;
    else if (ui.lib_cur >= ui.lib_top + LIB_ROWS)
        ui.lib_top = (uint16_t)(ui.lib_cur - LIB_ROWS + 1u);
    ui.redraw_lib = 1;
}

static void lib_up(void)                        /* OCT- (or ".."): the folder this one is in; asking a dub's speed, no dub */
{
    char a[SK_AT];
    uint32_t i, cut = 0;
    lib_pop_off();
    if (dub.state == DB_ASK) {
        dub.state = DB_NONE;
        ui.redraw_lib = 1;
        return;
    }
    if (!lib_ready || !sl.at[0])
        return;
    for (i = 0; sl.at[i]; i++)
        if (sl.at[i] == '/')
            cut = i;
    lib_back = sk_key("", sl.at + (cut ? cut + 1u : 0u));
    lib_back_on = 1;
    for (i = 0; i < cut; i++)
        a[i] = sl.at[i];
    a[i] = 0;
    lib_list(a);
}

/* the cursor's row played (preview.c: PLAY pressed on the page, or the cursor come to rest): a WAV from its start; a
 * WAV that will not play, or another sound file, says why (lib_pop); a folder, nothing */
static void lib_preview(void)
{
    uint32_t up = lib_up_row(), i;
    const char *f, *why;
    if (!ui.lib_on || !lib_ready || sl.state != SL_DONE || dub.state == DB_ASK || ui.lib_cur < up ||
        ui.lib_cur - up >= sl.n)
        return;
    i = ui.lib_cur - up;
    if (sl_dir(i))
        return;
    f = sl_name(i);
    if (sl_other(i))
        lib_pop("NOT PLAYED", f, lib_other(f), "CONVERT IT TO A PCM WAV");
    else if ((why = pv_begin(sl.at, f)) != 0)
        lib_pop("NOT PLAYED", f, why, sk_hint);
}

/* PLAY on the library page: the WAV under the cursor heard, and each one the cursor rests on after it; again, no more */
static void lib_play(void)
{
    lib_pop_off();
    if (pv.on)
        pv_off();
    else {
        pv.on = pv.now = 1;
        dbg_log("library: preview on");
    }
    ui.redraw_lib = 1;
}

static void lib_choose(void)                    /* REC: into the folder, or the WAV onto the rack or off it; asking a
                                                 * dub's speed, the dub made */
{
    uint32_t up = lib_up_row(), i, n = 0;
    const char *f;
    int r;
    char a[SK_AT];
    lib_pop_off();
    if (dub.state == DB_ASK) {
        dub_begin();
        ui.redraw_lib = 1;
        return;
    }
    if (ui.lib_cur >= lib_rows())
        return;
    if (up && ui.lib_cur == 0u) {
        lib_up();
        return;
    }
    i = ui.lib_cur - up;
    f = sl_name(i);
    if (sl_other(i)) {                          /* (a sound file not a WAV: listed so that this says so) */
        lib_pop("NOT ADDED", f, lib_other(f), "CONVERT IT TO A PCM WAV");
        return;
    }
    if (!sl_dir(i)) {
        r = sk_find(sk_key(sl.at, f));
        if (r >= 0)
            rack_remove((uint32_t)r);
        else
            rack_add(i);
        return;
    }
    while (sl.at[n] && n < SK_AT - 1u)
        a[n] = sl.at[n], n++;
    if (n)
        a[n++] = '/';
    while (*f && n < SK_AT - 1u)
        a[n++] = *f++;
    a[n] = 0;
    if (*f) {
        lib_pop("NOT OPENED", sl_name(i), "ITS PATH TOO LONG", "MOVE IT UP A FOLDER OR TWO");
        return;
    }
    lib_list(a);
}

static void lib_dub(void)                       /* REC held: a dub of the WAV the cursor is on (its speed asked
                                                 * first); asking, no dub; a dub being made, stopped (held twice) */
{
    uint32_t up = lib_up_row(), i;
    lib_pop_off();
    if (dub_making()) {
        if (ui.dub_stop_t && plat_ms() - ui.dub_stop_t < 3000u) {
            ui.dub_stop_t = 0;
            dub_fail(DUB_STOPPED);
        } else {
            ui.dub_stop_t = plat_ms() | 1u;
            app_say("HOLD REC AGAIN", "TO STOP THE DUB");
        }
        return;
    }
    ui.redraw_lib = 1;
    if (dub.state == DB_ASK) {
        dub.state = DB_NONE;
        return;
    }
    if (!lib_ready || ui.lib_cur >= lib_rows() || (up && ui.lib_cur == 0u))
        return;
    i = ui.lib_cur - up;
    if (sl_dir(i)) {
        app_say("DUB", "OF A WAV, NOT A FOLDER");
        return;
    }
    if (sl_other(i)) {
        lib_pop("NO DUB", sl_name(i), lib_other(sl_name(i)), "CONVERT IT TO A PCM WAV");
        return;
    }
    if (dub_ask(sl.at, sl_name(i)) && ui.lib_cur >= ui.lib_top + LIB_ROWS - 2u)
        ui.lib_top = (uint16_t)(ui.lib_cur - LIB_ROWS + 3u);   /* (the row above the two that ask) */
}

/* the keys: SHIFT the lowest and the highest (F3 and G5, either one), both at the mid light, both lit while either
 * is held; then five keys a tape, its three live buttons (cfg.live: PLAY, DRAG and MUTE at first) on the first, third
 * and fifth, the two between selecting it. Left to right they are tapes 1, 3, 2, 4: each half of the keyboard a
 * column of the screen, its top tape first, so the top tapes have the black live buttons and the bottom ones the
 * white: tape 1 F#3 .. A#3 (black live buttons; white G, A select), tape 3 C4 .. E4 (white C, D, E; black C#, D#),
 * tape 2 F#4 .. A#4, tape 4 C5 .. E5. PLAY, MUTE and REVERSE toggle on a press; the others act while held. They are
 * their tape's alone, SHIFT held or not. Lights: every tape's three at the mid light, the selected tape's lit; on
 * every tape the engaged ones (playing, muted, reversed, held) flash, a step down in the off half. (B3, F4, B4, F5
 * and F#5 unused, dark) */
#define SHIFT_KEYS (1u << 0 | 1u << (NKEYS - 1u))
static const uint8_t TAPE_KEY[TP_DECKS] = {1u, 13u, 7u, 19u};  /* its live button 1; 2 at +2, 3 at +4; select +1, +3 */

static int live_on(uint32_t k, uint32_t i)      /* tape k's live button i engaged: playing, muted, reversed or held */
{
    switch (cfg.live[i]) {
    case LB_PLAY:
        return (int)(playing() >> k & 1u);
    case LB_MUTE:
        return st.mute[k] != 0;
    case LB_REVERSE:
        return st.speed[k] < 0;
    default:
        return (int)(st.held[k] >> i & 1u);
    }
}

static int input(void)                          /* 1: a control was touched (a press, a turn, SHIFT down) */
{
    uint32_t btn = plat_buttons(), pressed = btn & ~ui.btn, keys = plat_keys(), kp = keys & ~ui.keys, k = st.sel, i;
    int32_t e;
    uint8_t shift = (keys & SHIFT_KEYS) != 0u;
    int act = pressed != 0u || kp != 0u;
    ui.keys = keys;
    if (shift != ui.shift) {                    /* every cassette lit while it is held */
        ui.shift = shift;
        ui.redraw = ui.redraw_head = ui.redraw_set = 1;
    }
    if ((e = plat_enc(EN_SELECT)) != 0 && ui.cfg_on) {   /* SELECT: the settings page's row (it scrolls) */
        ui.cur = (uint8_t)clamp((int32_t)ui.cur + e, 0, NST - 1);
        if (ui.cur < ui.cfg_top)
            ui.cfg_top = ui.cur;
        else if (ui.cur >= ui.cfg_top + CFG_ROWS)
            ui.cfg_top = (uint8_t)(ui.cur - CFG_ROWS + 1u);
        ui.redraw_cfg = 1;
        act = 1;
    } else if (e != 0 && ui.lib_on) {           /* SELECT: the library page's row */
        lib_turn(e);
        act = 1;
    } else if (e != 0) {                        /* SELECT: the tape (of the encoders, only SELECT changes it) */
        select_tape((uint32_t)wrap((int32_t)st.sel + e, TP_DECKS));
        act = 1;
    }
    k = st.sel;
    if (pressed >> B_PLAY & 1u) {               /* PLAY: the selected tape plays or pauses; SHIFT: every tape plays
                                                 * (none was playing) or pauses (some were); the library page: its
                                                 * preview (the cursor's WAV heard), on or off */
        if (shift)
            all_play(playing() == 0u);
        else if (ui.lib_on)
            lib_play();
        else
            tape_play(k, !st.play[k]);
    }
    for (k = 0; k < TP_DECKS; k++) {            /* a tape's keys (not SHIFT's: they are the tape's alone) */
        uint32_t b = TAPE_KEY[k];
        if ((kp >> (b + 1u) & 1u) || (kp >> (b + 3u) & 1u))
            select_tape(k);
        for (i = 0; i < NLIVE; i++) {           /* its live buttons */
            uint32_t at = b + 2u * i, a = cfg.live[i];
            if (LB_HELD(a)) {                   /* DRAG, PUSH, THROW, DAMAGE: while held */
                if ((keys >> at & 1u) != (st.held[k] >> i & 1u)) {
                    char t[12];
                    st.held[k] ^= (uint8_t)(1u << i);
                    apply();
                    if (st.held[k] >> i & 1u)
                        ui.held_t[k][i] = plat_ms();
                    else
                        dbg_log("tape %u %s held %u ms (at x%s)", k + 1u, LB_NAME[a], plat_ms() - ui.held_t[k][i],
                                dbg_c2((int32_t)(eng.deck[k].speed * 100.0f), t));
                }
            } else if (kp >> at & 1u) {         /* PLAY, MUTE, REVERSE: a press, on or off */
                if (a == LB_PLAY)
                    tape_play(k, !st.play[k]);
                else if (a == LB_MUTE)
                    tape_mute(k, !st.mute[k]);
                else
                    tape_reverse(k);
            }
        }
    }
    if ((e = plat_enc(EN_PRESET)) != 0) {       /* PRESET: its speed, through 0 into reverse; SHIFT: every tape's */
        speed_turn(e);
        act = 1;
    }
    if (pressed >> B_GLO & 1u)                  /* GLO: the settings page, or back */
        settings_open(!ui.cfg_on);
    if (pressed >> B_REC & 1u) {                /* the library page: REC let go within HOLD_MS chooses, held makes a
                                                 * dub (a press begun off the page does nothing) */
        ui.rec_at = plat_ms();
        ui.rec_long = (uint8_t)!ui.lib_on;
    } else if ((btn >> B_REC & 1u) && !ui.rec_long && plat_ms() - ui.rec_at >= HOLD_MS) {
        ui.rec_long = 1;
        if (ui.lib_on)
            lib_dub();
    } else if ((ui.btn >> B_REC & 1u) && !(btn >> B_REC & 1u) && !ui.rec_long && ui.lib_on) {
        lib_choose();
    }
    if (ui.lib_on && (pressed >> B_OCTDN & 1u)) /* OCT-: up a folder */
        lib_up();
    if ((pressed >> B_FX & 1u) && shift)        /* SHIFT + FX: the tape's effects reset, asked first */
        ask(st.sel);
    else if ((pressed >> B_SAVE & 1u) && shift) /* SHIFT + SAVE: every deck emptied, every tape's effects reset,
                                                 * asked first */
        ask(ASK_ALL);
    else if (ui.ask && (pressed || (kp & ~SHIFT_KEYS))) {   /* (any other press: nothing changes) */
        ui.ask = 0;
        ui.msg_until = plat_ms();
    }
    for (k = 0; k < NPAGES; k++)                /* a page's button: its options under the tapes, for K1-K4 */
        if (pressed >> PAGE_BTN[k] & 1u) {
            settings_open(0);                   /* (the settings and library pages close on any page's button) */
            lib_open(0);
            if (st.page != k) {
                knob_flush();
                st.page = (uint8_t)k;
                page_say();
                dbg_page_values();
                ui.redraw = ui.redraw_head = ui.redraw_set = 1;   /* (EDIT: the waveform in the cassettes' place) */
            }
        }
    if ((e = plat_enc(EN_ALGO)) != 0 && (ui.cfg_on || ui.lib_on)) {   /* (the settings and library pages: nothing) */
        act = 1;
    } else if (e != 0) {                        /* ALGO: the page's next set of four, or the one before */
        uint32_t b = (uint32_t)clamp((int32_t)st.bank[st.page] + e, 0, PAGE_SETS[st.page] - 1);
        if (b != st.bank[st.page]) {
            knob_flush();
            st.bank[st.page] = (uint8_t)b;
            page_say();
            dbg_page_values();
            ui.redraw_set = 1;
        }
        act = 1;
    }
    for (k = 0; k < 4u; k++)
        if ((e = plat_enc((int)(EN_K1 + k))) != 0) {
            if (ui.cfg_on)                      /* on the settings page, any of them turns its row's */
                cfg_turn(e);
            else if (!ui.lib_on)
                knob_turn(k, e);
            else if (k == 0u)                   /* (the library page: K1 the selected deck's tape, as HOME's TAPE is;
                                                 * the rest nothing, its settings not shown) */
                pick_turn(e);
            act = 1;
        }
    if (pressed >> B_SEL & 1u) {                /* SEL: the SOLO page (as a page's button, above); held, SOLO */
        ui.sel_at = plat_ms();
        ui.sel_long = 0;
    } else if ((btn >> B_SEL & 1u) && !ui.sel_long && plat_ms() - ui.sel_at >= HOLD_MS) {
        ui.sel_long = 1;
        solo();
    }
    if (pressed >> B_SEQ & 1u) {                /* SEQ: let go within HOLD_MS, the lock on or off; held, REWIND ALL */
        ui.seq_at = plat_ms();
        ui.seq_long = 0;
    } else if ((btn >> B_SEQ & 1u) && !ui.seq_long && plat_ms() - ui.seq_at >= HOLD_MS) {
        ui.seq_long = 1;
        rewind_all();
    } else if ((ui.btn >> B_SEQ & 1u) && !(btn >> B_SEQ & 1u) && !ui.seq_long) {
        lock_set(!st.lk);
    }
    if ((pressed >> B_SAVE & 1u) && !shift)     /* SAVE: the library page, or back, at once */
        lib_open(!ui.lib_on);
    ui.btn = btn;
    {                                           /* the page's button lit, the other pages' dim; PLAY green while the
                                                 * selected tape plays (SHIFT: while any does); the keys as above
                                                 * (TAPE_KEY), the flash 2 Hz */
        uint32_t use = 1u << B_SAVE | 1u << B_GLO | 1u << B_SEQ | LED_PLAY_GREEN, lit, sk = SHIFT_KEYS,
                 kl = shift ? sk : 0u, mid = shift ? 0u : sk, off = plat_ms() / 250u & 1u ? 0u : ~0u;
        for (k = 0; k < NPAGES; k++)
            use |= 1u << PAGE_BTN[k];
        if (ui.lib_on)                          /* (the library page's own: REC, OCT-) */
            use |= 1u << B_REC | 1u << B_OCTDN;
        lit = (btn & use) | 1u << (ui.cfg_on ? B_GLO : ui.lib_on ? B_SAVE : PAGE_BTN[st.page]) |
              (st.lk ? 1u << B_SEQ : 0u);       /* (SEQ: lit while locked) */
        if (ui.lib_on && !shift ? pv.on != 0u : shift ? playing() != 0u : st.play[st.sel] && eng.deck[st.sel].loaded)
            lit |= LED_PLAY_GREEN;              /* (the library page: while its preview is on) */
        for (k = 0; k < TP_DECKS; k++) {        /* a tape's three: the selected tape's lit, the others' at the mid
                                                 * light; an engaged one a step down in the flash's off half (lit to
                                                 * the mid light, the mid light to dark) */
            uint32_t b = TAPE_KEY[k], three = 1u << b | 1u << (b + 2u) | 1u << (b + 4u), en = 0;
            for (i = 0; i < NLIVE; i++)
                if (eng.deck[k].loaded && live_on(k, i))
                    en |= 1u << (b + 2u * i);
            if (k == st.sel) {
                kl |= three & ~(en & off);
                mid |= en & off;
            } else {
                mid |= three & ~(en & off);
            }
        }
        plat_lights(lit, kl, use & ~lit, 0u, 2);
        plat_lights_mid(0u, mid & ~kl);
    }
    return act;
}

void app_input_only(void) { (void)input(); }

/* drawing: 1-pixel outlines */
static void dot(int32_t x, int32_t y, uint16_t c) { cv_rect(x, y, 1, 1, c); }

static int32_t rnd(float v) { return (int32_t)(v + (v >= 0.0f ? 0.5f : -0.5f)); }

static void circle(int32_t cx, int32_t cy, int32_t r, uint16_t c)   /* a circle (the midpoint way) */
{
    int32_t x = r, y = 0, err = 1 - r;
    while (x >= y) {
        dot(cx + x, cy + y, c);
        dot(cx + y, cy + x, c);
        dot(cx - y, cy + x, c);
        dot(cx - x, cy + y, c);
        dot(cx - x, cy - y, c);
        dot(cx - y, cy - x, c);
        dot(cx + y, cy - x, c);
        dot(cx + x, cy - y, c);
        y++;
        if (err < 0) {
            err += 2 * y + 1;
        } else {
            x--;
            err += 2 * (y - x) + 1;
        }
    }
}

static void line(int32_t x0, int32_t y0, int32_t x1, int32_t y1, uint16_t c)   /* Bresenham */
{
    int32_t dx = x1 > x0 ? x1 - x0 : x0 - x1, dy = y1 > y0 ? y0 - y1 : y1 - y0, sx = x0 < x1 ? 1 : -1,
            sy = y0 < y1 ? 1 : -1, err = dx + dy;
    for (;;) {
        int32_t e2 = 2 * err;
        dot(x0, y0, c);
        if (x0 == x1 && y0 == y1)
            break;
        if (e2 >= dy) {
            err += dy;
            x0 += sx;
        }
        if (e2 <= dx) {
            err += dx;
            y0 += sy;
        }
    }
}

static void round_rect(int32_t x, int32_t y, int32_t w, int32_t h, int32_t r, uint16_t c)   /* corners of radius r */
{
    int32_t l = x + r, rt = x + w - 1 - r, t = y + r, b = y + h - 1 - r, px = r, py = 0, err = 1 - r;
    cv_rect(l, y, w - 2 * r, 1, c);
    cv_rect(l, y + h - 1, w - 2 * r, 1, c);
    cv_rect(x, t, 1, h - 2 * r, c);
    cv_rect(x + w - 1, t, 1, h - 2 * r, c);
    while (px >= py) {                          /* the corners: quarter circles (the midpoint way, as ring) */
        dot(rt + px, t - py, c);
        dot(rt + py, t - px, c);
        dot(l - px, t - py, c);
        dot(l - py, t - px, c);
        dot(l - px, b + py, c);
        dot(l - py, b + px, c);
        dot(rt + px, b + py, c);
        dot(rt + py, b + px, c);
        py++;
        if (err < 0) {
            err += 2 * py + 1;
        } else {
            px--;
            err += 2 * (py - px) + 1;
        }
    }
}

static void packs(uint32_t k, float *rl, float *rr)   /* the packs' radii: the tape's area shared by the position */
{
    tp_deck_t *d = &eng.deck[k];
    float f = d->loaded && d->tape.len ? (float)d->pos / (float)d->tape.len : 0.0f,
          h = SPOOL_R * SPOOL_R, a = PACK_R * PACK_R - h;
    f = fm_clampf(f, 0.0f, 1.0f);
    *rl = fm_sqrtf(h + (1.0f - f) * a);
    *rr = fm_sqrtf(h + f * a);
}

/* the tape off the outside of a pack (centre c, radius r1) to a roller (q, r2), on the line that has both on its
 * right: t = the point it leaves the pack, the point it meets the roller */
static void tangent(float cx, float cy, float r1, float qx, float qy, float r2, float *t)
{
    float dx = qx - cx, dy = qy - cy, dd = fm_sqrtf(dx * dx + dy * dy), ux = dx / dd, uy = dy / dd,
          k = (r2 - r1) / dd, w = fm_sqrtf(1.0f - k * k), nx = k * ux - w * uy, ny = k * uy + w * ux;
    if (k * ux + w * uy > nx) {
        nx = k * ux + w * uy;
        ny = k * uy - w * ux;
    }
    t[0] = cx - r1 * nx;
    t[1] = cy - r1 * ny;
    t[2] = qx - r2 * nx;
    t[3] = qy - r2 * ny;
}

static void hub(int32_t cx, int32_t cy, float turns, uint16_t c)
{
    uint32_t i;
    circle(cx, cy, (int32_t)SPOOL_R, c);          /* the spool the tape winds on */
    circle(cx, cy, 4, c);                         /* its hole, three teeth turning in it */
    for (i = 0; i < 3u; i++) {
        float a = 6.2831853f * (turns + (float)i / 3.0f);
        int32_t x = cx + rnd(fm_cosf(a) * 3.0f), y = cy + rnd(fm_sinf(a) * 3.0f);
        dot(x, y, c);
        dot(x + (x < cx ? 1 : x > cx ? -1 : 0), y + (y < cy ? 1 : y > cy ? -1 : 0), c);
    }
}

/* a cassette (a deck's, and the boot screen's), its corner at x0, y0: the shell (its corners rounded, 5 px, ~4.6 mm
 * on a real one), the tape (r: the packs' radii, their edges; 0: no tape) and its path, the rollers, the hubs (turns:
 * their angles). The right side is the left mirrored, x -> 107 - x */
static void cassette(int32_t x0, int32_t y0, const float *r, const float *turns, uint16_t ink, uint16_t tape)
{
    uint32_t i;
    round_rect(x0, y0, 108, 68, 5, ink);
    if (r) {                                    /* the tape: the packs, and its path */
        for (i = 0; i < 2u; i++) {
            int32_t bx = i ? x0 + 107 : x0, sg = i ? -1 : 1;
            float t[4];
            circle(bx + sg * HUB_X, y0 + HUB_Y, rnd(r[i]), tape);
            tangent((float)HUB_X, (float)HUB_Y, r[i], (float)ROLL_X, (float)ROLL_Y, (float)ROLL_R, t);
            line(bx + sg * rnd(t[0]), y0 + rnd(t[1]), bx + sg * rnd(t[2]), y0 + rnd(t[3]), tape);
        }
        cv_rect(x0 + ROLL_X, y0 + ROLL_Y + ROLL_R, 108 - 2 * ROLL_X, 1, tape);   /* along the bottom, past the heads */
    }
    for (i = 0; i < 2u; i++) {
        int32_t bx = i ? x0 + 107 : x0, sg = i ? -1 : 1;
        circle(bx + sg * ROLL_X, y0 + ROLL_Y, ROLL_R, ink);
        hub(bx + sg * HUB_X, y0 + HUB_Y, turns[i], ink);
    }
}

static void tri(int32_t x, int32_t y, int left, uint16_t c)   /* a play arrow, 9 high */
{
    int32_t i;
    for (i = 0; i < 9; i++) {
        int32_t w = (i <= 4 ? i : 8 - i) + 1;
        cv_rect(left ? x + 5 - w : x, y + i, w, 1, c);
    }
}

static void name_fit(char *d, const char *s, int32_t w, const felucca_font_t *f, uint32_t max)
{                                               /* s in capitals (max of it), cut to fit w pixels in f (".." at a cut) */
    uint32_t n;
    caps(d, s, max);
    for (n = 0; d[n]; n++)
        ;
    if (text_w(f, d) <= w)
        return;
    while (n > 1u) {
        d[--n] = 0;
        d[n - 1u] = '.';
        if (n >= 2u)
            d[n - 2u] = '.';
        if (text_w(f, d) <= w)
            return;
    }
}

static void name_text(char *d, const char *s, int32_t w)   /* (a tape's name, in FONT_T) */
{
    name_fit(d, s, w, &FONT_T, 31u);
}

/* a tape's state line (under its cassette, and under EDIT's waveform), at x .. xr, yb its top: an arrow (backwards: to
 * the left), a pause sign (paused) or a square (playing at speed 0), the speed; at the right the counter, or MUTE */
static void state_line(uint32_t k, int32_t x, int32_t xr, int32_t yb, uint16_t txt)
{
    const tp_deck_t *d = &eng.deck[k];
    int32_t sp = st.speed[k];
    char t[12];
    if (!d->loaded || !st.play[k]) {
        cv_rect(x, yb + 4, 2, 7, txt);
        cv_rect(x + 4, yb + 4, 2, 7, txt);
    } else if (sp != 0) {
        tri(x, yb + 3, sp < 0, txt);
    } else {
        cv_rect(x, yb + 4, 7, 7, txt);
    }
    t[0] = 'x';
    dbg_c2(sp < 0 ? -sp : sp, t + 1);
    cv_text(x + 11, yb, &FONT_XS, t, txt);
    if (st.mute[k]) {                           /* muted: that, where the counter was */
        cv_text(xr - text_w(&FONT_XS, "MUTE"), yb, &FONT_XS, "MUTE", C_WARN);
    } else if (d->next_on != TP_CHANGE_NONE) {  /* a change waiting (the tape playing comes round to it) */
        cv_text(xr - text_w(&FONT_XS, "CUED"), yb, &FONT_XS, "CUED", C_SEL);
    } else if (d->loaded) {
        uint32_t ten = (uint32_t)d->pos / (d->tape.rate / 10u);
        t[0] = (char)('0' + ten / 600u % 10u);
        t[1] = ':';
        t[2] = (char)('0' + ten / 100u % 6u);
        t[3] = (char)('0' + ten / 10u % 10u);
        t[4] = '.';
        t[5] = (char)('0' + ten % 10u);
        t[6] = 0;
        cv_text(xr - text_w(&FONT_XS, t), yb, &FONT_XS, t, txt);
    }
}

static void draw_deck(uint32_t k)
{
    tp_deck_t *d = &eng.deck[k];
    uint32_t now = plat_ms();
    const int32_t x0 = 6, y0 = 0;
    int on = k == st.sel || ui.shift;           /* (SHIFT held: every tape the controls reach) */
    uint16_t ink = now < ui.drop_until[k] ? C_WARN : on ? C_SEL : C_OUTLINE, tape = on ? C_TAPE_SEL : C_TAPE,
             txt = on ? C_TEXT : C_LABEL;
    char t[32];
    cv_begin(CELL_W, CELL_H, C_BLACK);
    {
        float r[2];
        if (d->loaded)
            packs(k, &r[0], &r[1]);
        cassette(x0, y0, d->loaded ? r : 0, ui.hub[k], ink, tape);
    }
    {                                           /* the name, on black where the packs run under it */
        int32_t w, x;
        int pick = ui.picking && k == ui.pick_deck;   /* (TAPE turning: the tape it would change to, or EMPTY) */
        int on = pick ? ui.pick >= 0 : d->loaded;
        name_text(t, on ? rack_name(pick ? (uint32_t)ui.pick : st.tape[k]) : pick ? "EMPTY" : "NO TAPE", 96);
        w = text_w(&FONT_T, t);
        x = x0 + 54 - w / 2;
        cv_rect(x - 2, y0 + 2, w + 4, 9, C_BLACK);
        cv_text(x, y0 + 1, &FONT_T, t, on || pick ? txt : C_LABEL);
    }
    state_line(k, 6, 114, 69, txt);           /* under it */
    cv_blit((k & 1u) * CELL_W, HEAD_H + (k >> 1) * CELL_H);
}

/* EDIT: the selected tape's waveform in place of the cassettes (240 x 168, four strips of 240 x 42). Its name, and the
 * loop's length of the tape's; the waveform, each column the loudest sample with its RMS inside it (lighter), scaled to
 * the tape's loudest; the loop's START and END in the accent, flagged at the top, the tape outside them faded; the
 * head, a white line; its state line under it. While START or END turns: zoomed in round it (zoom), the times shown
 * at the top right */
#define WV_X ((240 - WAVE_W) / 2)
#define WV_Y 36                                    /* the waveform: 36 .. 157, its middle 97 */
#define WV_H 122
#define C_WAVE C_TAPE_SEL
#define C_WAVE_RMS RGB(226, 186, 138)
#define C_WAVE_OUT RGB(58, 46, 36)                 /* outside the loop */
#define C_WAVE_OUT_RMS RGB(86, 68, 52)

static void draw_wave(void)
{
    const uint32_t k = st.sel, r = st.tape[k], rate = rack[r].rate;   /* (the deck's tape: a change cued, the new) */
    const tp_deck_t *d = &eng.deck[k];
    uint32_t len = d->loaded ? rack[r].len : 0u, s, c;
    const int32_t mid = WV_Y + WV_H / 2, half = WV_H / 2 - 1;
    static const uint8_t FLAT[WAVE_W];          /* (its waveform not read yet) */
    const uint32_t ws = wave.slot[r];
    int zoomed = len && zoom.until && zoom_view(r, zoom.end ? st.lend[r] : st.lstart[r]);
    const uint8_t *pk = zoomed ? zoom.pk : ws != WV_NONE ? wave.pk[ws] : FLAT,
                  *rm = zoomed ? zoom.rm : ws != WV_NONE ? wave.rm[ws] : FLAT;
    uint32_t top = ws != WV_NONE ? wave.top[ws] : 0u;
    float a0 = zoomed ? (float)zoom.at : 0.0f,                       /* the first sample shown, and columns a sample */
          per = zoomed ? 1.0f / (float)zoom.per : len ? (float)WAVE_W / (float)len : 0.0f, sc;
    int32_t xs = WV_X + rnd(((float)st.lstart[r] - a0) * per), xe = WV_X + rnd(((float)st.lend[r] - a0) * per),
            xh = d->tape.lba == rack[r].lba ? WV_X + (int32_t)(((float)d->pos - a0) * per) : -1;   /* (its own) */
    char t[40], v[12];
    if (ws != WV_NONE)                          /* (looked at: kept the longer) */
        wave.used[ws] = ++wave.clock;
    for (c = 0; zoomed && !top && c < WAVE_W; c++)   /* (zoomed before the whole tape is read: the view's own scale) */
        if (zoom.pk[c] > top)
            top = zoom.pk[c];
    sc = (float)half / (float)(top ? top : 1u);
    for (s = 0; s < 4u; s++) {
        const int32_t y0 = HEAD_H + 42 * (int32_t)s;
        cv_begin(240, 42, C_BLACK);
        if (s == 0u) {                          /* the name; the loop's length, of the tape's */
            int32_t w = 0;
            if (zoomed) {                       /* the times shown */
                uint32_t n = 0;
                n = cat(t, n, sizeof t, "ZOOM ");
                n = cat(t, n, sizeof t, dbg_c2((int32_t)(a0 * 100.0f / (float)rate + 0.5f), v));
                n = cat(t, n, sizeof t, " TO ");
                n = cat(t, n, sizeof t, dbg_c2((int32_t)((a0 + (float)WAVE_W / per) * 100.0f / (float)rate + 0.5f),
                                               v));
                cat(t, n, sizeof t, " S");
                w = text_w(&FONT_T, t);
                cv_text(234 - w, 4, &FONT_T, t, C_SEL);
            } else if (len) {
                uint32_t n = 0;
                n = cat(t, n, sizeof t, "LOOP ");
                n = cat(t, n, sizeof t, dbg_c2((int32_t)((float)(st.lend[r] - st.lstart[r]) * 100.0f / (float)rate +
                                                         0.5f), v));
                n = cat(t, n, sizeof t, " OF ");
                n = cat(t, n, sizeof t, dbg_c2((int32_t)((float)len * 100.0f / (float)rate + 0.5f), v));
                cat(t, n, sizeof t, " S");
                w = text_w(&FONT_T, t);
                cv_text(234 - w, 4, &FONT_T, t, C_LABEL);
            }
            name_text(t, len ? rack_name(r) : "NO TAPE", 228 - w - 10);
            cv_text(6, 4, &FONT_T, t, len ? C_TEXT : C_LABEL);
        }
        if (len) {
            cv_rect(WV_X, mid - y0, WAVE_W, 1, C_RULE);   /* the middle */
            for (c = 0; c < WAVE_W; c++) {
                float at = a0 + ((float)c + 0.5f) / per;
                int in = at >= (float)st.lstart[r] && at < (float)st.lend[r];
                int32_t hp = rnd((float)pk[c] * sc), hr = rnd((float)rm[c] * sc);
                if (hp > half)
                    hp = half;
                if (hr > hp)
                    hr = hp;
                if (hp)
                    cv_rect(WV_X + (int32_t)c, mid - hp - y0, 1, 2 * hp + 1, in ? C_WAVE : C_WAVE_OUT);
                if (hr)
                    cv_rect(WV_X + (int32_t)c, mid - hr - y0, 1, 2 * hr + 1, in ? C_WAVE_RMS : C_WAVE_OUT_RMS);
            }
            /* START and END: a line each, a flag at the top pointing into the loop */
            for (c = 0; c < 2u; c++) {          /* (zoomed: those in view) */
                int32_t x = c ? xe : xs, i;
                if (x < WV_X || x > WV_X + WAVE_W)
                    continue;
                cv_rect(x, WV_Y - 4 - y0, 1, WV_H + 8, C_SEL);
                for (i = 0; i < 4; i++)
                    cv_rect(c ? x - 4 + i : x + 1, WV_Y - 4 + i - y0, 4 - i, 1, C_SEL);
            }
            if (xh >= WV_X && xh < WV_X + WAVE_W)
                cv_rect(xh, WV_Y - y0, 1, WV_H, C_TEXT);   /* the head */
        } else if (s == 1u || s == 2u) {
            cv_text((240 - text_w(&FONT_T, "NO TAPE")) / 2, mid - 6 - y0, &FONT_T, "NO TAPE", C_LABEL);
        }
        if (s == 3u)
            state_line(k, 6, 234, WV_Y + WV_H + 6 - y0, C_TEXT);
        cv_blit(0, (uint32_t)y0);
    }
}

static void draw_head(void)
{
    uint32_t now = plat_ms(), k;
    int32_t x = 6, r = 234, l = 234 + 8;
    char t[16];
    cv_begin(240, HEAD_H, C_BLACK);
    if (now < ui.msg_until) {
        x = cv_text(x, 1, &FONT_T, ui.msg[0], C_TEXT);
        x = cv_text(x + 6, 1, &FONT_T, ui.msg[1], C_SEL);
    } else if (ui.cfg_on) {
        x = cv_text(x, 1, &FONT_T, "SETTINGS", C_SEL);
    } else if (ui.lib_on) {
        x = cv_text(x, 1, &FONT_T, "LIBRARY", C_SEL);
    } else if (ui.shift) {
        x = cv_text(x, 1, &FONT_T, "SHIFT: ALL TAPES", C_SEL);
    } else {                                    /* the tape; the page's set, when it has more than one (it stays) */
        tape_word(t, st.sel);
        x = cv_text(x, 1, &FONT_T, t, C_LABEL);
        if (PAGE_SETS[st.page] > 1u)
            x = cv_text(x + 8, 1, &FONT_T, SET_NAME[st.page][st.bank[st.page]], C_SEL);
    }
    if (st.lk && now >= ui.msg_until && !ui.cfg_on && !ui.lib_on) {   /* locked: LOCK and the transport's speed (as
                                                 * locked: X1.00), where the pages leave room for it */
        uint32_t n = cat(t, 0, sizeof t, "LOCK X");
        int32_t room = l;
        dbg_c2(st.lk_speed, t + n);
        for (k = 0; k < NPAGES; k++)
            room -= text_w(&FONT_T, PAGE_NAME[k]) + 8;
        if (x + 8 + text_w(&FONT_T, t) + 8 > room)   /* (no room: LOCK alone) */
            t[4] = 0;
        x = cv_text(x + 8, 1, &FONT_T, t, C_SEL);
    }
    if (ui.lib_on) {                            /* the library page: the folder listed, on the right (its start cut
                                                 * off to fit) */
        char p[SK_AT + 8u], q[sizeof p];
        uint32_t n = cat(q, 0, sizeof q, "/"), i = 0;
        if (lib_ready)
            cat(q, n, sizeof q, sl.at);
        caps(p, q, sizeof p - 1u);
        while (p[i] && text_w(&FONT_T, p + i) > 234 - (x + 8))
            i++;
        if (i && p[i] && p[i + 1u])             /* (".." where it is cut) */
            p[i] = p[i + 1u] = '.';
        if (p[i])
            cv_text(234 - text_w(&FONT_T, p + i), 1, &FONT_T, p + i, C_LABEL);
        cv_blit(0, 0);
        return;
    }
    if (ui.cfg_on) {                            /* the settings page: how to use it, on the right */
        static const char HINT[] = "SELECT: CHOOSE  K1: CHANGE";
        r = 234 - text_w(&FONT_T, HINT);
        if (x + 8 <= r)
            cv_text(r, 1, &FONT_T, HINT, C_LABEL);
        cv_blit(0, 0);
        return;
    }
    for (k = 0; k < NPAGES; k++)                /* the pages' room on the right */
        l -= text_w(&FONT_T, PAGE_NAME[k]) + 8;
    if (x + 8 <= l)                             /* (a long message has the line to itself) */
        for (k = NPAGES; k-- > 0u;) {           /* the pages, right to left: the one shown orange */
            r -= text_w(&FONT_T, PAGE_NAME[k]);
            cv_text(r, 1, &FONT_T, PAGE_NAME[k], k == st.page ? C_SEL : C_LABEL);
            r -= 8;
        }
    if (drops_total() && r - 3 >= x + 2)        /* dropouts since the start */
        cv_rect(r - 3, 5, 5, 5, C_WARN);
    cv_blit(0, 0);
}

/* the settings page: a row each (240 x 42, a canvas), its name (the chosen one's in the accent, a bar beside it), what
 * it does on the right, its value under the name; a line at the foot */
static void draw_cfg(void)
{
    static const char *const NAME[NST] = {"LIVE BUTTON 1", "LIVE BUTTON 2", "LIVE BUTTON 3", "DRAG AND PUSH",
                                          "MOTOR", "SPEED STEP", "WAV LOOPS", "CHANGE TAPE", "ACCENT", "USB PORT",
                                          "RESUME SESSION", "MIDI IN", "MIDI CHANNELS", "MIDI MONITOR"};
    static const char *const LB_DESC[NLB] = {"Plays or pauses", "Mutes, or back", "Held: slows to a stop",
                                             "Held: speeds up to x2", "Turns the tape round", "Held: all into the echo",
                                             "Held: dropouts, snags"};
    const int32_t y0 = HEAD_H + 2, rows_h = 42 * CFG_ROWS;
    uint32_t s, i;
    for (s = 0; s < CFG_ROWS; s++) {
        char t[20], from[32];
        const char *desc = "", *unit = "";
        int on;
        int32_t w, ta, tb;
        uint16_t c = C_TEXT;
        i = ui.cfg_top + s;
        on = i == ui.cur;
        switch (i) {
        case ST_LIVE1:
        case ST_LIVE2:
        case ST_LIVE3:
            caps(t, LB_NAME[cfg.live[i - ST_LIVE1]], 15u);
            desc = LB_DESC[cfg.live[i - ST_LIVE1]];
            break;
        case ST_DRAG:
        case ST_MOTOR: {                        /* seconds a speed unit, to tenths */
            uint32_t v = i == ST_DRAG ? cfg.drag_ds : cfg.motor_ds;
            t[0] = (char)('0' + v / 10u);
            t[1] = '.';
            t[2] = (char)('0' + v % 10u);
            t[3] = 0;
            unit = "S";
            desc = i == ST_DRAG ? "Time from x1 to a stop" : v ? "Play, pause, speed glide" : "No glide: at once";
            break;
        }
        case ST_STEP:
            dbg_c2(SPEED_STEP[cfg.step], t);
            desc = "PRESET and SPEED, a click";
            break;
        case ST_WAVLOOPS:
            caps(t, cfg.wav_loops ? "ON" : "OFF", 15u);
            desc = cfg.wav_loops ? "Loads a WAV's loop points" : "Loads the whole tape";
            break;
        case ST_CHANGE:
            caps(t, cfg.change ? "AT LOOP" : "AT ONCE", 15u);
            desc = cfg.change ? "As the loop comes round" : "As the TAPE dial rests";
            break;
        case ST_USB:
            caps(t, drv.on == 2u ? "STICK + TEST" : drv.on ? "STICK" : "COMPUTER", 15u);
            desc = drv.on ? drv.status : "A computer's, every start";
            break;
        case ST_RESUME:
            caps(t, cfg.resume ? "ON" : "OFF", 15u);
            desc = cfg.resume ? "The stick keeps it" : "Starts with an empty rack";
            break;
        case ST_MIDI:
            caps(t, MIDI_NAME[cfg.midi], 15u);
            desc = cfg.midi == MI_ALL ? "Transport and controls"
                   : cfg.midi ? "And continue, no controls" : "Nothing in is taken";
            break;
        case ST_MIDICH:                         /* ("1 TO 5") */
            cat_u(t, cat(t, cat_u(t, 0, sizeof t, cfg.midi_ch + 1u), sizeof t, " TO "), sizeof t, cfg.midi_ch + 5u);
            desc = "Tapes 1 to 4, then shared";
            break;
        case ST_MONITOR:
            midi_text(t, sizeof t);
            midi_from(from, sizeof from);
            desc = from;
            break;
        default:
            caps(t, ACCENT_NAME[cfg.accent], 15u);
            c = C_SEL;
            desc = "The highlight colour";
        }
        cv_begin(240, 42, C_BLACK);
        if (on)
            cv_rect(4, 5, 3, 31, C_SEL);
        cv_text(14, 5, &FONT_T, NAME[i], on ? C_SEL : C_LABEL);
        cv_text(232 - text_w(&FONT_XS, desc), 2, &FONT_XS, desc, C_OUTLINE);
        w = cv_text(14, 15, &FONT_M, t, c);
        if (*unit)
            cv_text(w + 1, 25, &FONT_T, unit, C_LABEL);
        cv_rect(4, 41, 232, 1, C_RULE);
        /* the scroll bar on the right: a line the rows' height, thicker where the rows shown are among all of them */
        ta = rows_h * (int32_t)ui.cfg_top / NST - 42 * (int32_t)s;
        tb = rows_h * ((int32_t)ui.cfg_top + CFG_ROWS) / NST - 42 * (int32_t)s;
        cv_rect(238, 0, 1, 42, C_RULE);
        if (ta < 42 && tb > 0)
            cv_rect(237, ta < 0 ? 0 : ta, 3, (tb > 42 ? 42 : tb) - (ta < 0 ? 0 : ta), C_OUTLINE);
        cv_blit(0, (uint32_t)(y0 + 42 * (int32_t)s));
    }
    cv_begin(240, 240 - y0 - rows_h, C_BLACK);
    {
        static const char FOOT[] = "GLO: BACK TO THE TAPES";
        cv_text((240 - text_w(&FONT_T, FOOT)) / 2, 1, &FONT_T, FOOT, C_LABEL);
    }
    cv_blit(0, (uint32_t)(y0 + rows_h));
}

/* the library page: a row each (240 x 21, a canvas; FONT_S, the screen's other text being FONT_T's), the chosen one's in the accent with a bar beside it: "..", the
 * folders (their names and "/"), the WAVs (their names; one on the rack, its place on the right; the one a dub is
 * being made of, how far it is); a scroll bar on the right; a line at the foot. No stick, or no listing: what there
 * is, in the middle. Asking a dub's speed: the last two rows its master and the speed (its rate, its file's size) */
#define LIB_H 21
#define LIB_Y 3                                 /* (the text's top in its row) */
static uint32_t lib_size(char *t, uint32_t n, uint32_t max, uint32_t b)   /* "2.6 MB", "740 KB": the new length */
{
    if (b < 1000000u) {
        n = cat_u(t, n, max, (b + 999u) / 1000u);
        return cat(t, n, max, " KB");
    }
    n = cat_u(t, n, max, b / 1000000u);
    n = cat(t, n, max, ".");
    n = cat_u(t, n, max, b / 100000u % 10u);
    return cat(t, n, max, " MB");
}

static void draw_lib(void)
{
    const int32_t y0 = HEAD_H + 2, rows_h = LIB_H * LIB_ROWS;
    uint32_t s, n = lib_rows(), up = lib_up_row(), ask = dub.state == DB_ASK;
    const char *say = 0, *hint = "";
    char h[32];
    int tapes = !sk_cmp(sl.at, "TAPES");
    if (!drv.on) {
        say = "NO STICK";
        hint = "GLO: USB PORT TO STICK";
    } else if (!drv.mounted) {
        say = "LOOKING FOR A STICK";
        caps(h, drv.status, sizeof h - 1u);
        hint = h;
    } else if (!lib_ready) {
        say = "TESTING THE STICK";
        hint = "ITS LIBRARY AFTER";
    } else if (sl.state == SL_FAILED || (sl.state == SL_DONE && !sl.n)) {
        int failed = sl.state == SL_FAILED, top = !sl.at[0];
        say = tapes ? "NO TAPES YET" : top ? failed ? "THE STICK NOT READ" : "NO WAVS ON THE STICK" :
              failed ? "FOLDER NOT OPENED" : "NO WAVS HERE";
        hint = tapes ? "HOLD REC ON A WAV FOR A DUB" : top ? failed ? "PULL IT OUT AND PUT IT BACK" :
               "PUT YOUR WAVS ON IT ON A COMPUTER" : "OCT-: UP";
    } else if (sl.state != SL_DONE) {
        say = "READING";
    }
    for (s = 0; s < LIB_ROWS; s++) {
        uint32_t i = ui.lib_top + s;
        cv_begin(240, LIB_H, C_BLACK);
        if (ui.pop && !ask && s >= LIB_ROWS - 3u) {   /* a refusal: what, to which file; why; what to do */
            char t[48];
            if (s == LIB_ROWS - 3u) {
                name_fit(t, ui.pop_a, 220, &FONT_S, sizeof t - 1u);
                cv_rect(4, 0, 232, 1, C_OUTLINE);
                cv_text(14, LIB_Y, &FONT_S, t, C_TEXT);
            } else {
                name_fit(t, s == LIB_ROWS - 2u ? ui.pop_why : ui.pop_hint, 220, &FONT_S, sizeof t - 1u);
                if (s == LIB_ROWS - 2u)
                    cv_rect(4, LIB_Y + 1, 3, 13, C_WARN);
                cv_text(14, LIB_Y, &FONT_S, t, s == LIB_ROWS - 2u ? C_WARN : C_LABEL);
            }
        } else if (ask && s >= LIB_ROWS - 2u) { /* the dub asked for: its master; the speed, its rate and size */
            char t[48];
            uint32_t k;
            if (s == LIB_ROWS - 2u) {
                k = cat(t, 0, sizeof t, "DUB OF ");
                caps(t + k, dub.label, sizeof t - 1u - k);
                name_fit(t, t, 220, &FONT_S, sizeof t - 1u);
                cv_rect(4, 0, 232, 1, C_OUTLINE);
                cv_text(14, LIB_Y, &FONT_S, t, C_TEXT);
            } else {
                k = cat(t, 0, sizeof t, dub.sh ? "< " : "  ");
                k = cat(t, k, sizeof t, DUB_IPS[dub.sh]);
                k = cat(t, k, sizeof t, "  ");
                k = cat_u(t, k, sizeof t, sk.w[SK_SRC].rate >> dub.sh);
                k = cat(t, k, sizeof t, " HZ  ");
                k = lib_size(t, k, sizeof t, dub_size(dub.sh));
                if (dub.sh < dub.sh_max)
                    cat(t, k, sizeof t, " >");
                cv_rect(4, LIB_Y + 1, 3, 13, C_SEL);
                cv_text(14, LIB_Y, &FONT_S, t, C_SEL);
            }
        } else if (say && s == LIB_ROWS / 2u - 1u)
            cv_text((240 - text_w(&FONT_S, say)) / 2, LIB_Y, &FONT_S, say, C_TEXT);
        else if (say && s == LIB_ROWS / 2u)
            cv_text((240 - text_w(&FONT_S, hint)) / 2, LIB_Y, &FONT_S, hint, C_LABEL);
        else if (i < n && (!say || lib_ready)) {
            char t[48], m[12] = "";
            uint32_t k = 0, len;
            int on = i == ui.lib_cur, dir = 1, other = 0;
            const char *f = "..";
            int32_t right = 232;
            if (!(up && i == 0u)) {
                uint32_t e = i - up, key;
                int r;
                f = sl_name(e);
                dir = sl_dir(e);
                other = sl_other(e);
                key = dir || other ? 0u : sk_key(sl.at, f);
                if (key && dub_making() && key == dub.key) {   /* a dub being made of it: how far */
                    k = cat(m, 0, sizeof m, "DUB ");
                    k = cat_u(m, k, sizeof m, dub.shown);
                    cat(m, k, sizeof m, "%");
                } else if (key && key == pv.key) {   /* heard (the preview) */
                    cat(m, 0, sizeof m, "PLAYING");
                } else if (key && (r = sk_find(key)) >= 0) {   /* on the rack: its place */
                    k = cat(m, 0, sizeof m, "RACK ");
                    cat_u(m, k, sizeof m, (uint32_t)r + 1u);
                }
            }
            for (len = 0; f[len]; len++)
                ;
            if (!dir && !other && len > 4u)
                len -= 4u;                      /* (".wav"; another sound file keeps its own, MP3 or AIFF) */
            for (k = 0; k < len && k < sizeof t - 3u; k++)
                t[k] = f[k];
            if (dir && !(up && i == 0u))
                t[k++] = '/';
            t[k] = 0;
            caps(t, t, sizeof t - 1u);
            if (m[0]) {
                right = 232 - text_w(&FONT_S, m);
                cv_text(right, LIB_Y, &FONT_S, m, C_SEL);
                right -= 8;
            }
            while (k > 2u && text_w(&FONT_S, t) > right - 14) {   /* cut to fit (".." at the cut) */
                t[--k] = 0;
                t[k - 1u] = t[k - 2u] = '.';
            }
            if (on)
                cv_rect(4, LIB_Y + 1, 3, 13, ask ? C_OUTLINE : C_SEL);
            cv_text(14, LIB_Y, &FONT_S, t, on && !ask ? C_SEL : dir ? C_LABEL : other ? C_OUTLINE : C_TEXT);
            cv_rect(4, LIB_H - 1, 232, 1, C_RULE);
        }
        if (!say && n > LIB_ROWS && !(ask && s >= LIB_ROWS - 2u) && !(ui.pop && s >= LIB_ROWS - 3u)) {   /* the scroll bar: thicker where the rows shown
                                                                       * are among them all */
            int32_t ta = rows_h * (int32_t)ui.lib_top / (int32_t)n - LIB_H * (int32_t)s,
                    tb = rows_h * ((int32_t)ui.lib_top + LIB_ROWS) / (int32_t)n - LIB_H * (int32_t)s;
            cv_rect(238, 0, 1, LIB_H, C_RULE);
            if (ta < LIB_H && tb > 0)
                cv_rect(237, ta < 0 ? 0 : ta, 3, (tb > LIB_H ? LIB_H : tb) - (ta < 0 ? 0 : ta), C_OUTLINE);
        }
        cv_blit(0, (uint32_t)(y0 + LIB_H * (int32_t)s));
    }
    cv_begin(240, 240 - y0 - rows_h, C_BLACK);
    {                                           /* the foot: how to use it, and the rack's count; or the dub's */
        char f[52];
        uint32_t k;
        if (ask)
            cat(f, 0, sizeof f, "SELECT: SPEED  REC: MAKE  OCT-: NO");
        else if (dub_making()) {
            k = cat(f, 0, sizeof f, "MAKING A DUB ");
            k = cat_u(f, k, sizeof f, dub.shown);   /* (the row's figure too: dub_tick's, so the two agree) */
            cat(f, k, sizeof f, "%   HOLD REC: STOP");
        } else {
            k = cat(f, 0, sizeof f, pv.on ? "PLAY: STOP  REC: ON/OFF  HOLD REC: DUB  RACK " :
                    "PLAY: HEAR  REC: ON/OFF  HOLD REC: DUB  RACK ");
            k = cat_u(f, k, sizeof f, rack_n);
            k = cat(f, k, sizeof f, "/");
            cat_u(f, k, sizeof f, RACK_MAX);
        }
        cv_text((240 - text_w(&FONT_T, f)) / 2, 2, &FONT_T, f, C_LABEL);
    }
    cv_blit(0, (uint32_t)(y0 + rows_h));
}

/* the set of four shown, in two halves (the canvas is a cassette's): each a name, a value, a bar (PAN and SPEED:
 * from the middle); a page with more than one set has a tick for each on the right, the one shown orange */
static void draw_set(void)
{
    uint32_t h, j, n = PAGE_SETS[st.page];
    for (h = 0; h < 2u; h++) {
        cv_begin(120, SET_H, C_BLACK);
        cv_rect(h ? 0 : 6, 1, 114, 1, C_RULE);
        for (j = 2u * h; j < 2u * h + 2u; j++) {
            int32_t x = 6 + 58 * (int32_t)j - 120 * (int32_t)h, w;
            uint32_t d = dial(j);
            char t[12];
            const char *u;
            float f;
            if (d == D_NONE)                    /* (an empty place) */
                continue;
            knob_text(j, t, &u);
            cv_text(x, 6, &FONT_T, DIAL_NAME[d], C_LABEL);
            w = cv_text(x, 17, &FONT_M, t, C_TEXT);
            if (*u)
                cv_text(w + 1, 27, &FONT_T, u, C_LABEL);
            cv_rect(x, 46, 52, 2, C_RULE);
            f = knob_frac(j);
            if (d == S_PAN || d == S_FILTER || d == D_SPEED) {   /* from the middle (marked), left below it */
                int32_t b = rnd(26.0f * f);
                cv_rect(x + 26, 44, 1, 6, C_LABEL);
                cv_rect(b < 0 ? x + 26 + b : x + 26, 46, b < 0 ? -b : b, 2, C_SEL);
            } else {
                cv_rect(x, 46, rnd(52.0f * f), 2, C_SEL);
            }
        }
        if (h && n > 1u)                        /* the sets: a tick each, top to bottom */
            for (j = 0; j < n; j++)
                cv_rect(j == st.bank[st.page] ? 113 : 116, 20 + 7 * (int32_t)j - 3 * ((int32_t)n - 1),
                        j == st.bank[st.page] ? 7 : 4, 2, j == st.bank[st.page] ? C_SEL : C_OUTLINE);
        cv_blit(120u * h, SET_Y);
    }
}

/* the boot screen (APP_SPLASH): FLUTTER, and under it a cassette as a deck's. The platform shows it as it starts
 * (before app_init); once the main loop runs the cassette plays on, its motor gliding up to speed, for BOOT_MS, then
 * the UI. A control touched ends it at once (and does what it does) */
#define BOOT_MS 2500u
#define BOOT_TITLE_Y 61                            /* (FONT_L's capitals: its rows 4 .. 26) */
#define BOOT_X ((240 - 108) / 2)
#define BOOT_Y 107
#define BOOT_PACK 0.35f                            /* the share of the tape on the right */

static struct {
    uint8_t on;                                 /* 1: drawn (app_splash), 2: playing on (the main loop) */
    uint32_t t0, drawn_at, last;
    float hub[2];
} bootscr;

static void boot_cassette(void)
{
    const float h = SPOOL_R * SPOOL_R, a = PACK_R * PACK_R - h;
    float r[2];
    r[0] = fm_sqrtf(h + (1.0f - BOOT_PACK) * a);
    r[1] = fm_sqrtf(h + BOOT_PACK * a);
    cv_begin(108, 68, C_BLACK);
    cassette(0, 0, r, bootscr.hub, C_SEL, C_TAPE_SEL);
    cv_blit(BOOT_X, BOOT_Y);
}

static void boot_draw(void)                        /* all of it, on black */
{
    static const char NAME[] = "FLUTTER";
    char c[2] = {0, 0};
    int32_t w = 0, x, i;
    for (i = 0; NAME[i]; i++) {                 /* the name, its letters spaced out */
        c[0] = NAME[i];
        w += text_w(&FONT_L, c) + (NAME[i + 1] ? 6 : 0);
    }
    cv_begin(240, 36, C_BLACK);
    for (x = (240 - w) / 2, i = 0; NAME[i]; i++) {
        c[0] = NAME[i];
        x = cv_text(x, 0, &FONT_L, c, C_SEL) + 6;
    }
    cv_blit(0, BOOT_TITLE_Y);
    boot_cassette();
    cv_begin(240, 16, C_BLACK);                 /* BETA under it, as every build is for now (D7) */
    cv_text((240 - text_w(&FONT_XS, "BETA")) / 2, 0, &FONT_XS, "BETA", C_LABEL);
    cv_blit(0, BOOT_Y + 68 + 14);
}

void app_splash(void)
{
    cfg_load();                                 /* (the accent colour, before the first thing drawn) */
    accent = ACCENT_RGB[cfg.accent];
    lcd_fill(0, 0, 240, 240, C_BLACK);
    boot_draw();
    bootscr.on = 1;
}

static int boot_frame(uint32_t now, int touched)    /* 1: the boot screen is still up (the UI not drawn) */
{
    float dt = (float)(now - bootscr.last) * 0.001f, v;
    uint32_t i;
    if (touched || now - bootscr.t0 >= BOOT_MS) {
        bootscr.on = 0;
        dbg_log("boot screen %s", touched ? "skipped" : "done");
        lcd_fill(0, 0, 240, 240, C_BLACK);
        ui.redraw = ui.redraw_head = ui.redraw_set = 1;
        return 0;
    }
    bootscr.last = now;
    if (dt > 0.1f)
        dt = 0.1f;
    v = (float)(now - bootscr.t0) * (1.0f / 600.0f);   /* the motor up to speed over 0.6 s */
    v = (v < 1.0f ? v : 1.0f) * dt * (51.2f / 6.2831853f);
    for (i = 0; i < 2u; i++) {                  /* (as app_frame turns a deck's: the fuller pack slower) */
        const float h = SPOOL_R * SPOOL_R, a = PACK_R * PACK_R - h;
        bootscr.hub[i] -= v / fm_sqrtf(h + (i ? BOOT_PACK : 1.0f - BOOT_PACK) * a);
        if (bootscr.hub[i] < -1.0f)
            bootscr.hub[i] += 1.0f;
    }
    if (now - bootscr.drawn_at >= 33u) {
        bootscr.drawn_at = now;
        boot_cassette();
    }
    return 1;
}

void app_ui_init(void)
{
    if (bootscr.on == 1) {                      /* the boot screen up: it plays on (drawn again: the host simulator
                                                 * has cleared the screen, the device has the same pixels) */
        bootscr.on = 2;
        bootscr.t0 = bootscr.last = bootscr.drawn_at = plat_ms();
        boot_draw();
        return;
    }
    lcd_fill(0, 0, 240, 240, C_BLACK);
    if (bootscr.on) {                           /* (a platform screen came and went while it played) */
        boot_draw();
        return;
    }
    ui.redraw = ui.redraw_head = ui.redraw_set = 1;
}

void app_frame(void)
{
    static uint32_t last_ms;
    uint32_t t0 = plat_ticks24(), now = plat_ms(), k, moving = 0;
    float dt = (float)(now - last_ms) * 0.001f;
    int touched;
    last_ms = now;
    if (dt > 0.1f)
        dt = 0.1f;
    touched = input();
    stream_pump();
    wave_step();                                /* (the waveforms: a page a frame till all are read) */
    dbg_console();
    dbg_tick();
    drv_tick();                                 /* (the stick's probe: the host's news, the test's commands) */
    deck_tick();                                /* (decks being emptied: their tapes off, faded out) */
    ses_tick();                                 /* (the session: put back, or saved once a change rests) */
    ann_tick(now);
    if (bootscr.on && boot_frame(now, touched))
        return;
    if (wave.news) {                            /* the selected deck's tape's waveform read: shown whole */
        uint32_t ws = wave.slot[st.tape[st.sel]];
        if (ws != WV_NONE && (wave.news >> ws & 1u))
            ui.redraw = 1;
        wave.news = 0;
    }
    if (zoom.ready && zoom.until && st.page == PG_EDIT)   /* a stick's zoomed view read: shown (draw_wave) */
        ui.redraw = 1;
    if (ui.picking && now - ui.pick_at >= PICK_MS)   /* TAPE at rest: the tape changes (or comes off) */
        pick_go();
    {
        uint8_t cued = 0;                       /* a cued change come (or called off): its counter again */
        for (k = 0; k < TP_DECKS; k++)
            if (eng.deck[k].next_on != TP_CHANGE_NONE)
                cued |= (uint8_t)(1u << k);
        if (cued != ui.cued) {
            ui.cued = cued;
            ui.redraw = 1;
        }
    }
    for (k = 0; k < TP_DECKS; k++) {
        float s = eng.deck[k].speed, rl, rr, v;
        uint32_t i;
        packs(k, &rl, &rr);
        v = s * dt * (51.2f / 6.2831853f);      /* 4.76 cm/s at this scale (px), over 2 pi: turns = v / r */
        ui.hub[k][0] -= v / rl;                 /* anticlockwise, as a cassette's reels turn playing forwards */
        ui.hub[k][1] -= v / rr;
        for (i = 0; i < 2u; i++)
            if (ui.hub[k][i] > 1.0f || ui.hub[k][i] < -1.0f)
                ui.hub[k][i] -= (float)(int32_t)ui.hub[k][i];
        if (fm_fabsf(s) > 0.001f)
            moving = 1;
        if (eng.deck[k].underruns != ui.drop_seen[k]) {
            ui.drop_seen[k] = eng.deck[k].underruns;
            ui.drop_until[k] = now + 1000u;
            ui.redraw = ui.redraw_head = 1;
        }
    }
    if (ui.msg_until && now >= ui.msg_until) {
        ui.msg_until = 0;
        ui.redraw_head = 1;
    }
    if (zoom.until && now >= zoom.until) {     /* EDIT's zoom over: the whole tape again */
        zoom.until = 0;
        ui.redraw = 1;
    }
    if (ui.redraw_head) {
        ui.redraw_head = 0;
        ui.head_at = now;
        draw_head();
    }
    if (ui.cfg_on) {                            /* the settings page, in place of the tapes */
        if (ui.redraw_cfg) {
            ui.redraw_cfg = 0;
            draw_cfg();
        }
    } else if (ui.lib_on) {                     /* the library page, the same */
        if (ui.redraw_lib) {
            ui.redraw_lib = 0;
            draw_lib();
        }
    } else {
        if (st.page == PG_EDIT) {               /* EDIT: the selected tape's waveform in place of the cassettes */
            if (ui.redraw || (fm_fabsf(eng.deck[st.sel].speed) > 0.001f && now - ui.drawn_at >= 33u)) {
                ui.redraw = 0;
                ui.drawn_at = now;
                draw_wave();
            }
        } else if (ui.redraw || (moving && now - ui.drawn_at >= 33u)) {
            ui.redraw = 0;
            ui.drawn_at = now;
            for (k = 0; k < TP_DECKS; k++)
                draw_deck(k);
        }
        if (ui.redraw_set) {
            ui.redraw_set = 0;
            draw_set();
        }
    }
    stream_pump();
    t0 = plat_ticks24() - t0;
    if (t0 > dl.frame_max)
        dl.frame_max = t0;
}
