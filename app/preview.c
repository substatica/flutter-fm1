/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 flutter contributors */
/* The library's preview (docs/DESIGN.md §6; M2): PLAY on the library page plays the WAV under the cursor, from its
 * start and round again at its end, and then each WAV the cursor rests on, till PLAY again (or the page closes). It
 * is heard as it is on the stick, mixed into the output at a deck's LEVEL 80, without the decks' tape or effects,
 * while the decks play on.
 *   - main loop: its header read and where it lies mapped (stick.c's sk_probe, into SK_PRE: a map of its own, so a
 *     dub being made goes on), then its pages read as a tape's are (sk_page: mono 16-bit, whatever the file is) into
 *     a ring of PV_PAGES, as the stick has time (side_pump: the engine wanting no page, before a dub's and the
 *     waveforms' next);
 *   - the render (app_render, the audio interrupt, after the engine): the ring played at the file's rate, linearly
 *     interpolated to the output's 44.1 kHz, a slot given back as the head leaves its page. A page not there yet:
 *     the head held, silent, and counted (after the first page: the start's wait is not a dropout).
 * The ring's slots are the only handshake: the main loop fills an empty slot, then (after a fence) marks it full; the
 * render plays it and empties it. pv.play and pv.stop start and stop the render's side, with a 6 ms fade either way:
 * the main loop changes nothing the render reads while pv.play is set, but for pv.stop. Part of the unity build: app.c
 * includes it, after dub.c */

#define PV_PAGES 4u                             /* the ring's pages: 186 ms of a 44.1 kHz file (power of two) */
#define PV_MAP 128u                             /* its map, words: up to 63 pieces */
#define PV_OUT 44100.0f                         /* (the output's rate: app_init's tp_init) */
#define PV_GAIN (0.64f * 256.0f)                /* a deck's at LEVEL 80 (tape.c: level squared, 16-bit to the mix) */
#define PV_FADE (1.0f / 256.0f)                 /* the gain's step a frame, in or out: 5.8 ms */
#define PV_REST_MS 300u                         /* the cursor resting this long on another WAV: it plays */

static int16_t pv_buf[PV_PAGES][TP_PAGE] PLAT_POOL;
static uint32_t pv_map[PV_MAP];

static void pv_nop(void) {}
static void (*volatile const pv_fence)(void) = pv_nop;   /* (tape.c's TP_BARRIER: the slot's samples before its mark) */

static struct {
    /* the render's side (the main loop sets them up while pv.play is clear) */
    volatile uint8_t play;                      /* the render plays it (the main loop sets it; the render clears it,
                                                 * faded out, once asked to stop) */
    volatile uint8_t stop;                      /* (main loop) fade out and stop */
    volatile uint8_t full[PV_PAGES];            /* a slot's page there (main loop sets, the render clears) */
    volatile uint32_t seq;                      /* the slot the head is in: its place in the ring's sequence */
    volatile uint32_t under;                    /* frames held, their page not there (after the first) */
    uint8_t heard;                              /* (the render: its first page played) */
    uint32_t pg[PV_PAGES];                      /* the file's page each slot holds */
    uint32_t at, frac, inc, len;                /* the head: its frame, and the fraction past it (Q16); the step a
                                                 * frame of the output (Q16.16); the file's frames */
    float g;                                    /* the fade */
    /* the main loop's */
    uint8_t on;                                 /* PLAY pressed on the page: the cursor's WAV plays (once it rests) */
    uint8_t now;                                /* (the cursor's to play at once: PLAY pressed) */
    uint8_t reading, slot;                      /* a page being read off the stick, into slot */
    uint32_t fill, fill_pg, pages;              /* the next slot's place in the sequence, the file's page for it; its
                                                 * pages */
    uint32_t key;                               /* the file playing (sk_key: its row's mark), 0 none */
    uint32_t rest;                              /* when the cursor came to rest (plat_ms | 1), 0 none */
    uint32_t read_n, errors, n;                 /* (pages read; failed reads; files played) */
    uint32_t t0;                                /* (plat_ms as it began: its first page late, logged once) */
    uint8_t late;
} pv;

/* --------------------------------------------------------------------------------------- the render (ISR) --- */
static void pv_render(int32_t *lr, uint32_t n)
{
    uint32_t i;
    if (!pv.play)
        return;
    for (i = 0; i < n; i++) {
        uint32_t s = pv.seq & (PV_PAGES - 1u), p = pv.at >> TP_PAGE_LOG2, nx = pv.at + 1u, s1;
        int32_t a, b, v;
        if (!pv.full[s] || pv.pg[s] != p) {     /* (its page not there: held, silent) */
            if (pv.stop) {
                pv.play = 0;
                return;
            }
            pv.under += pv.heard;
            continue;
        }
        pv.heard = 1;
        if (pv.stop) {
            pv.g -= PV_FADE;
            if (pv.g <= 0.0f) {
                pv.g = 0.0f;
                pv.play = 0;
                return;
            }
        } else if (pv.g < 1.0f)
            pv.g = pv.g + PV_FADE > 1.0f ? 1.0f : pv.g + PV_FADE;
        a = pv_buf[s][pv.at & TP_PAGE_MASK];
        if (nx >= pv.len)                       /* (the next frame: round to the start) */
            nx = 0;
        if (nx > pv.at && nx >> TP_PAGE_LOG2 == p)
            b = pv_buf[s][nx & TP_PAGE_MASK];
        else {                                  /* (in the next slot, if it is there) */
            s1 = (pv.seq + 1u) & (PV_PAGES - 1u);
            b = pv.full[s1] && pv.pg[s1] == nx >> TP_PAGE_LOG2 ? pv_buf[s1][nx & TP_PAGE_MASK] : a;
        }
        v = (int32_t)(((float)a + (float)(b - a) * (float)pv.frac * (1.0f / 65536.0f)) * pv.g * PV_GAIN);
        a = lr[2u * i] + v;
        b = lr[2u * i + 1u] + v;
        lr[2u * i] = a > 8388607 ? 8388607 : a < -8388608 ? -8388608 : a;
        lr[2u * i + 1u] = b > 8388607 ? 8388607 : b < -8388608 ? -8388608 : b;
        pv.frac += pv.inc;
        while (pv.frac >= 65536u) {             /* the head on: a page left, its slot given back */
            pv.frac -= 65536u;
            if (++pv.at >= pv.len)
                pv.at = 0;
            if (!(pv.at & TP_PAGE_MASK)) {
                pv.full[s] = 0;
                pv.seq++;
                s = pv.seq & (PV_PAGES - 1u);
            }
        }
    }
}

/* ----------------------------------------------------------------------------------------- the main loop --- */
static int pv_poll(void) { return sk.on && sk.tag == 2u ? sk_poll() : sk.pre_r; }   /* (its own end, after a settle) */
static int pv_busy(void) { return pv.reading; }
static int pv_wants(void)                       /* a slot empty for the next page */
{
    return pv.play && !pv.stop && !pv.reading && pv.fill - pv.seq < PV_PAGES && !pv.full[pv.fill & (PV_PAGES - 1u)];
}

static void pv_stop(void)                       /* the one playing faded out (the render stops it) */
{
    if (pv.play && !pv.stop)
        pv.stop = 1;
    if (pv.key) {
        pv.key = 0;
        ui.redraw_lib = 1;
    }
}

static void pv_moved(void)                      /* the cursor moved: the one playing stopped, the next once it rests */
{
    if (!pv.on)
        return;
    pv_stop();
    pv.now = 0;
    pv.rest = plat_ms() | 1u;
}

static void pv_off(void)                        /* no more: PLAY again, the page closed, the stick gone */
{
    if (pv.on)
        dbg_log("library: preview off (%u played, %u pages read, %u frames held)", pv.n, pv.read_n, pv.under);
    pv.on = pv.now = 0;
    pv.rest = 0;
    pv_stop();
}

/* its turn on the stick (side_pump): its page under way ended (the slot marked full), then the next begun (not in a
 * pass in which the engine asked for a page) */
static void pv_pump(void)
{
    int r;
    if (pv.reading) {
        if ((r = pv_poll()) == 0)
            return;
        pv.reading = 0;
        if (!pv.play || pv.stop)                /* (stopping: the page not wanted) */
            return;
        if (r < 0) {
            pv.errors++;
            dbg_log("library: preview: page %u not read", pv.fill_pg);
            pv_stop();
            return;
        }
        pv_fence();
        pv.full[pv.slot] = 1;
        pv.fill++;
        pv.fill_pg = pv.fill_pg + 1u >= pv.pages ? 0u : pv.fill_pg + 1u;
        pv.read_n++;
    }
    if (io_asked || !pv_wants())
        return;
    pv.slot = (uint8_t)(pv.fill & (PV_PAGES - 1u));
    pv.pg[pv.slot] = pv.fill_pg;
    if (sk_page(SK_PRE, pv.fill_pg, pv_buf[pv.slot]) == 0) {
        sk.tag = 2;
        pv.reading = 1;
    }
}

/* WAV f in the folder at played from its start (nothing playing: pv.play clear): 0, or why not (sk_hint: what to do) */
static const char *pv_begin(const char *at, const char *f)
{
    mw_info_t *w = &sk.w[SK_PRE];
    const char *why;
    uint32_t i;
    sk_settle();                                /* (FatFs: nothing under way on the stick) */
    pv.reading = 0;
    sk.pre_map = pv_map;
    if ((why = sk_probe(at, f, pv_map, PV_MAP, w)) != 0)
        return why;
    pv.len = w->len;
    pv.pages = (w->len + TP_PAGE - 1u) >> TP_PAGE_LOG2;
    pv.inc = (uint32_t)((float)w->rate * (65536.0f / PV_OUT) + 0.5f);
    pv.at = pv.frac = 0;
    pv.seq = pv.fill = pv.fill_pg = 0;
    for (i = 0; i < PV_PAGES; i++)
        pv.full[i] = 0;
    pv.g = 0.0f;
    pv.heard = pv.stop = 0;
    pv.key = sk_key(at, f);
#ifdef PLAT_HOST
    sk.made[SK_PRE] = (uint8_t)sk_in_tapes(at); /* (/TAPES's are not ramps) */
#endif
    pv.n++;
    pv.t0 = plat_ms();
    pv.late = 0;
    {
        char a[12];
        dbg_log("library: playing \"%s%s%s\": %u-bit %s %u Hz, %s s", at, at[0] ? "/" : "", f, w->bits,
                w->ch == 1u ? "mono" : "stereo", w->rate, dbg_c2((int32_t)(w->len / (w->rate / 100u)), a));
    }
    pv_fence();
    pv.play = 1;
    ui.redraw_lib = 1;
    return 0;
}

static void lib_preview(void);                  /* (app.c: the cursor's row played, or said why not) */

/* (main loop, each frame) the one playing stopped; the cursor's WAV played once PLAY is pressed or the cursor rests */
static void pv_tick(void)
{
    if (pv.play && !pv.stop && !pv.heard && !pv.late && plat_ms() - pv.t0 >= 1000u) {   /* (not heard yet: why) */
        pv.late = 1;
        dbg_log("library: preview: no page heard after 1 s (%u read, %u failed, reading %u, slot 0 %s, stick %s)",
                pv.read_n, pv.errors, pv.reading, pv.full[0] ? "full" : "empty", sk.on ? "busy" : "idle");
    }
    if (pv.play)                                /* (playing, or fading out) */
        return;
    pv.stop = 0;
    if (pv.reading) {                           /* (a page of the last one still coming: let end) */
        if (pv_poll() == 0)
            return;
        pv.reading = 0;
    }
    if (!pv.on || (!pv.now && (!pv.rest || (int32_t)(plat_ms() - pv.rest) < (int32_t)PV_REST_MS)) ||
        sl.state == SL_READING)
        return;
    pv.now = 0;
    pv.rest = 0;
    lib_preview();
}
