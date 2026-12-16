/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 flutter contributors */
/* The tape engine (tape.h; docs/DESIGN.md §4). Single-precision floats and 32-bit integers only: no doubles, no
 * 64-bit multiplies (the FM-1's CPU fault, felucca-bsp docs/CPU.md), no calls into the C library (so the render can
 * later run from RAM, as murmur's does). */
#include "tape.h"
#include "dsp.h"

/* the main loop's side of the handshake keeps its order: a call the compiler cannot see into (one core: no fence
 * needed; no inline asm, which fm1-base allows only in the BSP). Main loop only, never in the render */
static void tp_nop(void) {}
static void (*volatile const tp_fence)(void) = tp_nop;
#define TP_BARRIER() tp_fence()
#define TP_AHEAD (TP_SLOTS - 4u)                /* pages a head looks ahead (its own, the one behind and the splice's
                                                 * two make up the rest) */
#define TP_STILL 0.25f                          /* below this speed the playback fades with it: a stopped tape is silent */
#define TP_SEEK_WAIT 0.25f                      /* seconds a seek waits for its pages at most, then jumps anyway */
#define TP_RUNWAY ((int32_t)TP_PAGE - 1)        /* a jump's landing: tape the head has in before it goes (tp_lands) */
#define TP_FLUSH_SLACK 8192.0f                  /* output frames: a read needed later than this lets a write go first */
#define TP_SEEK_START (-2)                      /* tp_deck_t.seek: to the loop's start, with the others (tp_rewind) */
#define TP_LOCK_LEAD 0.15f                      /* seconds: a locked deck's change cued this far ahead of its place */
#define TP_LOCK_TAU 0.25f                       /* seconds: the lock pulls a head back to its place at this pace */
#define TP_LOCK_PULL 0.03f                      /* ... changing its speed by this share of it at most (a third of a
                                                 * semitone) */
#define TP_LOCK_LOST 0.5f                       /* seconds of tape: a head this far from its place is put there */

/* ------------------------------------------------------------------------------------------------ helpers --- */
static inline float tp_sinq(float x) { return tp_sin(0.25f * x); }   /* sin(pi x / 2): a fade's gain, x 0..1 */

/* untouched below half scale, then a soft knee to full scale: what a recording saturates through */
static inline float tp_knee(float x)
{
    float a = tp_abs(x);
    if (a <= 0.5f)
        return x;
    a = 0.5f + 0.5f * tp_soft((a - 0.5f) * 2.0f);
    return x < 0.0f ? -a : a;
}

static inline int16_t tp_i16(float y)
{
    y += y >= 0.0f ? 0.5f : -0.5f;
    return y > 32767.0f ? 32767 : y < -32768.0f ? -32768 : (int16_t)y;
}

static inline int32_t tp_wrap(int32_t i, int32_t ls, int32_t le)
{
    int32_t l = le - ls;
    if (i >= le) {
        i -= l;
        if (i >= le)
            i = ls + (i - ls) % l;
    } else if (i < ls) {
        i += l;
        if (i < ls) {
            i = ls + (i - ls) % l;
            if (i < ls)
                i += l;
        }
    }
    return i;
}

/* the loop [ls, le) on a tape len samples long, its ends set at s and e (loop_start, loop_end): at least TP_MIN_LOOP,
 * else the whole tape; 0 when the tape is shorter than that */
static int tp_span(uint32_t len, uint32_t s, uint32_t e, int32_t *ls, int32_t *le)
{
    if (len < TP_MIN_LOOP)
        return 0;
    if (e == 0u || e > len)
        e = len;
    if (s >= e || e - s < TP_MIN_LOOP) {
        s = 0;
        e = len;
    }
    *ls = (int32_t)s;
    *le = (int32_t)e;
    return 1;
}

/* the loop the head runs round: the parameters', or while a change waits, the render's copy of them from before it */
static int tp_region(const tp_deck_t *d, int32_t *ls, int32_t *le)
{
    int w = d->next_on != TP_CHANGE_NONE;
    return tp_span(d->tape.len, w ? d->rs : d->p.loop_start, w ? d->re : d->p.loop_end, ls, le);
}

/* the way the tape moves; at a standstill, the way it will */
static int32_t tp_way(const tp_deck_t *d)
{
    if (tp_abs(d->speed) < 0.001f && d->p.play && d->p.speed != 0.0f)
        return d->p.speed > 0.0f ? 1 : -1;
    return d->dir;
}

/* ------------------------------------------------------------------------------------------- page lookups --- */
/* the first sector of the page holding sample i of tape t */
static inline uint32_t tp_lba(const tp_tape_t *t, int32_t i)
{
    return t->lba + ((uint32_t)i >> TP_PAGE_LOG2) * TP_PAGE_SECTORS;
}

/* the slot holding the page that starts at sector lba, or -1. The two most recent hits are remembered within a render
 * (the main loop cannot change a slot while the render runs) */
static int tp_slot(tp_deck_t *d, uint32_t lba)
{
    uint32_t s;
    if (lba == d->h_lba[0])
        return d->h_slot[0];
    if (lba == d->h_lba[1])
        return d->h_slot[1];
    for (s = 0; s < TP_SLOTS; s++)
        if (d->c.lba[s] == lba && d->c.st[s] >= TP_CLEAN) {
            d->h_lba[1] = d->h_lba[0];
            d->h_slot[1] = d->h_slot[0];
            d->h_lba[0] = lba;
            d->h_slot[0] = (uint8_t)s;
            return (int)s;
        }
    return -1;
}

/* the page holding sample i of tape t is in (or there is none: i is past the tape) */
static int tp_has(tp_deck_t *d, const tp_tape_t *t, int32_t i)
{
    return (uint32_t)i >= t->len || tp_slot(d, tp_lba(t, i)) >= 0;
}

/* a jump (a seek, a change) lands at s, in [ls, le), the head going `way`: the tape round s in, and a page's run past
 * it, so the head is not off the landing page before the next comes in (a stick's comes some ms after it is asked;
 * the flash's at once). At most two pages: the streamer asks for them together (tp_need) */
static int tp_lands(tp_deck_t *d, const tp_tape_t *t, int32_t s, int32_t way, int32_t ls, int32_t le)
{
    return tp_has(d, t, tp_wrap(s - 2, ls, le)) && tp_has(d, t, tp_wrap(s + 2, ls, le)) &&
           tp_has(d, t, tp_wrap(s + (way < 0 ? -TP_RUNWAY : TP_RUNWAY), ls, le));
}

static inline float tp_get(tp_deck_t *d, const tp_tape_t *t, int32_t i, int *miss)
{
    int s;
    if ((uint32_t)i >= t->len)
        return 0.0f;
    s = tp_slot(d, tp_lba(t, i));
    if (s < 0) {
        *miss = 1;
        return 0.0f;
    }
    return (float)d->c.page[s].s[(uint32_t)i & TP_PAGE_MASK];
}

/* 4-point Hermite at i + frac / 65536 on tape tp: round the loop (wrap), or straight along the tape (the splice's
 * tail) */
static float tp_read(tp_deck_t *d, const tp_tape_t *tp, int32_t i, uint32_t frac, int32_t ls, int32_t le, int wrap,
                     int *miss)
{
    float xm1, x0, x1, x2, t, c1, c2, c3;
    if (i - 1 >= ls && i + 2 < le && ((uint32_t)(i - 1) >> TP_PAGE_LOG2) == ((uint32_t)(i + 2) >> TP_PAGE_LOG2)) {
        const int16_t *p;
        int s = tp_slot(d, tp_lba(tp, i));
        if (s < 0) {
            *miss = 1;
            return 0.0f;
        }
        p = d->c.page[s].s + ((uint32_t)i & TP_PAGE_MASK);
        xm1 = p[-1];
        x0 = p[0];
        x1 = p[1];
        x2 = p[2];
    } else if (wrap) {
        xm1 = tp_get(d, tp, tp_wrap(i - 1, ls, le), miss);
        x0 = tp_get(d, tp, tp_wrap(i, ls, le), miss);
        x1 = tp_get(d, tp, tp_wrap(i + 1, ls, le), miss);
        x2 = tp_get(d, tp, tp_wrap(i + 2, ls, le), miss);
    } else {
        xm1 = tp_get(d, tp, i - 1, miss);
        x0 = tp_get(d, tp, i, miss);
        x1 = tp_get(d, tp, i + 1, miss);
        x2 = tp_get(d, tp, i + 2, miss);
    }
    if (frac == 0u)
        return x0;
    t = (float)frac * (1.0f / 65536.0f);
    c1 = 0.5f * (x1 - xm1);
    c2 = xm1 - 2.5f * x0 + 2.0f * x1 - 0.5f * x2;
    c3 = 0.5f * (x2 - xm1) + 1.5f * (x0 - x1);
    return ((c3 * t + c2) * t + c1) * t + x0;
}

/* the record head leaves sample i: what stays of the tape there, worn, and the input on top */
static void tp_commit(tp_deck_t *d, int32_t i, float in, float pre, float rec, float wear)
{
    int miss = 0, s;
    float old = tp_get(d, &d->tape, i, &miss), y;
    uint8_t st;
    if (miss || (s = tp_slot(d, tp_lba(&d->tape, i))) < 0) {
        d->lost_writes++;
        return;
    }
    if (wear > 0.0f) {
        /* generation loss: the old signal through a one-pole low-pass along the tape, flaking (a printed dropout)
         * now and then, and a little noise, every pass */
        d->w_lp += (1.0f - 0.7f * wear) * (old - d->w_lp);
        old = d->w_lp;
        if (d->flake_left) {
            d->flake_left--;
            d->flake_env += (d->flake_gain - d->flake_env) * 0.01f;
        } else {
            d->flake_env += (1.0f - d->flake_env) * 0.01f;
            if (tp_uni(&d->rng) < wear * wear * wear * 2e-5f) {
                d->flake_left = 100u + (tp_rand(&d->rng) % 1400u);
                d->flake_gain = 0.15f + 0.45f * tp_uni(&d->rng);
            }
        }
        old = old * d->flake_env + tp_noise(&d->rng) * wear * 24.0f;
    }
    y = old * pre + in * rec;
    y = 32767.0f * tp_knee(y * (1.0f / 32767.0f));
    d->c.page[s].s[(uint32_t)i & TP_PAGE_MASK] = tp_i16(y);
    st = d->c.st[s];
    if (st == TP_CLEAN)
        d->c.st[s] = TP_DIRTY;
    else if (st == TP_FLUSHING)
        d->c.again[s] = 1;
}

/* ------------------------------------------------------------------------------------------------ the deck --- */
/* wow, flutter and snags: the speed's deviation at the end of this block */
static float tp_mod(tp_engine_t *e, tp_deck_t *d, uint32_t n)
{
    float dt = (float)n / e->out_rate, m = 0.0f;
    const tp_params_t *p = &d->p;
    if (p->wow > 0.0f) {
        d->wow_ph += 0.53f * dt;
        if (d->wow_ph >= 1.0f)
            d->wow_ph -= 1.0f;
        if (d->wow_next <= n) {
            d->wow_target = tp_noise(&d->rng);
            d->wow_next = (uint32_t)((0.3f + 0.9f * tp_uni(&d->rng)) * e->out_rate);
        } else
            d->wow_next -= n;
        d->wow_drift += (d->wow_target - d->wow_drift) * tp_clampf(dt / 0.35f, 0.0f, 1.0f);
        m += p->wow * p->wow * 0.012f * (0.6f * tp_sin(d->wow_ph) + 0.6f * d->wow_drift);
    }
    if (p->flutter > 0.0f) {
        d->fl_ph += 7.9f * dt;
        d->fl2_ph += 13.1f * dt;
        if (d->fl_ph >= 1.0f)
            d->fl_ph -= 1.0f;
        if (d->fl2_ph >= 1.0f)
            d->fl2_ph -= 1.0f;
        m += p->flutter * p->flutter * 0.003f *
             (tp_sin(d->fl_ph) + 0.35f * tp_sin(d->fl2_ph) + 0.15f * tp_noise(&d->rng));
    }
    if (p->drops > 0.0f && d->drop_left == 0u && tp_uni(&d->rng) < p->drops * p->drops * 0.03f) {
        /* a dropout: the level dips for 20 .. 150 ms; half of them snag the tape (the speed dips) */
        d->drop_left = (uint32_t)((0.02f + 0.13f * tp_uni(&d->rng)) * e->out_rate);
        d->drop_gain = 0.05f + 0.45f * tp_uni(&d->rng);
        if (tp_uni(&d->rng) < 0.5f) {
            d->snag = -(0.02f + 0.06f * tp_uni(&d->rng)) * p->drops;
            d->snag_left = (uint32_t)((0.03f + 0.07f * tp_uni(&d->rng)) * e->out_rate);
        }
    }
    if (d->snag_left) {
        m += d->snag;
        d->snag_left = d->snag_left > n ? d->snag_left - n : 0u;
    }
    return m;
}

static inline int32_t tp_q16(float x) { return (int32_t)(x * 65536.0f + (x >= 0.0f ? 0.5f : -0.5f)); }

/* the lock's place for a held deck's head, on the new tape of a change: as far into its loop as the place is into the
 * old one's (scaled by the tapes' rates), `ahead` tape samples on */
static int32_t tp_lk_place(const tp_deck_t *d, int32_t ls, int32_t le, int32_t nls, int32_t nle, float ahead)
{
    float off = ((float)(d->lk_pos - ls) + d->lk_frac + ahead) * (float)d->next.rate / (float)d->tape.rate;
    int32_t l = nle - nls, o = (int32_t)off;
    (void)le;
    if (o >= l || o < 0) {
        o %= l;
        if (o < 0)
            o += l;
    }
    return nls + o;
}

/* a change at once (TP_CHANGE_NOW), as a seek: once the new tape's pages at its loop's start are in (or it has waited
 * TP_SEEK_WAIT), the head goes there, and the old tape's place becomes the tail (its fade the caller's). On a held
 * deck (land set: tp_lk_cued), where its lock's place is now, just past the cue */
static int tp_change_now(tp_engine_t *e, tp_deck_t *d, uint32_t n)
{
    int32_t ls, le, s = 0, ols, ole;
    if (tp_span(d->next.len, d->p.loop_start, d->p.loop_end, &ls, &le)) {
        s = d->land >= 0 ? tp_wrap(d->land, ls, le) : tp_way(d) < 0 ? le - 1 : ls;
        if (!tp_lands(d, &d->next, s, tp_way(d), ls, le) && (float)d->next_wait < TP_SEEK_WAIT * e->out_rate) {
            d->next_wait += n;
            return 0;
        }
        if (d->land >= 0 && tp_region(d, &ols, &ole))
            s = tp_lk_place(d, ols, ole, ls, le, 0.0f);
    }
    d->land = -1;
    if (d->tape.rate && d->next.rate != d->tape.rate)   /* (the motor's glide goes on from the same speed) */
        d->inc_last = (int32_t)((float)d->inc_last * (float)d->next.rate / (float)d->tape.rate);
    d->tail_tape = d->tape;
    d->tail_pos = d->pos;
    d->tail_frac = d->frac;
    d->tail_left = 0;
    d->tape = d->next;
    d->pos = s;
    d->frac = 0;
    d->seek = -1;
    d->w_fresh = 1;
    d->next_on = TP_CHANGE_NONE;
    return 1;
}

/* a change at once on a held deck (the lock on): cued TP_LOCK_LEAD ahead of its place on the transport (land, so the
 * streamer loads the pages there first); 1 once the place has come to it, or it has waited that and TP_SEEK_WAIT
 * more (the transport stopped or turned: then where the place is, the pages there or not) */
static int tp_lk_cued(tp_engine_t *e, tp_deck_t *d, uint32_t n)
{
    int32_t ls, le, nls, nle;
    if (!tp_region(d, &ls, &le) || !tp_span(d->next.len, d->p.loop_start, d->p.loop_end, &nls, &nle))
        return 1;
    if (d->land < 0) {
        float v = d->p.ratio * e->lk_v * (float)d->tape.rate / e->out_rate, ahead = v * TP_LOCK_LEAD * e->out_rate;
        d->land = tp_lk_place(d, ls, le, nls, nle, ahead);
        d->lk_cue = tp_abs(ahead);
        d->next_wait = 0;
    }
    if (d->lk_cue > 0.0f) {                     /* (the place's advance counts it down: come to it, the wait for the
                                                 * pages starts afresh, tp_change_now's) */
        if ((float)d->next_wait < (TP_LOCK_LEAD + TP_SEEK_WAIT) * e->out_rate) {
            d->next_wait += n;
            return 0;
        }
        d->lk_cue = 0.0f;                       /* (waited it all: at once) */
        d->next_wait = (uint32_t)(TP_SEEK_WAIT * e->out_rate) + 1u;
    }
    return 1;
}

/* the lock's transport, each block: its speed gliding toward its set speed (0 stopped) at 1 a `motor`; the lock just
 * on, it starts at its set speed (the decks at their shares join at once); just off, every deck is its own again */
static void tp_lock_step(tp_engine_t *e, uint32_t n)
{
    const tp_lock_t *L = &e->lock;
    float target, step;
    uint32_t k;
    if (!L->on) {
        if (e->lk_was)
            for (k = 0; k < TP_DECKS; k++) {
                e->deck[k].lk_on = 0;
                e->deck[k].land = -1;
            }
        e->lk_was = 0;
        return;
    }
    target = L->play ? tp_clampf(L->speed, -TP_MAX_SPEED, TP_MAX_SPEED) : 0.0f;
    if (!e->lk_was) {
        e->lk_v = target;
        e->lk_was = 1;
    }
    e->lk_v0 = e->lk_v;
    if (L->motor <= 0.0f)
        e->lk_v0 = e->lk_v = target;            /* (the whole block at it, as the heads' steps jump) */
    else {
        step = (float)n / (L->motor * e->out_rate);
        if (e->lk_v < target)
            e->lk_v = e->lk_v + step < target ? e->lk_v + step : target;
        else if (e->lk_v > target)
            e->lk_v = e->lk_v - step > target ? e->lk_v - step : target;
    }
}

/* REWIND ALL (tp_rewind): go (rewind_go, this block) once every deck sent has its pages at its loop's start (its end,
 * going backwards), or TP_SEEK_WAIT on */
static void tp_rewind_ready(tp_engine_t *e, uint32_t n)
{
    uint32_t k;
    int ready = 1;
    for (k = 0; k < TP_DECKS; k++) {
        tp_deck_t *d = &e->deck[k];
        int32_t ls, le, way;
        if (!d->loaded || d->seek != TP_SEEK_START || !tp_region(d, &ls, &le))
            continue;
        way = tp_way(d);
        if (!tp_lands(d, &d->tape, way < 0 ? le - 1 : ls, way, ls, le))
            ready = 0;
    }
    if (ready || (float)e->rewind_wait >= TP_SEEK_WAIT * e->out_rate)
        e->rewind_go = 1;
    else
        e->rewind_wait += n;
}

static void tp_deck_render(tp_engine_t *e, tp_deck_t *d, const int32_t *in, uint32_t n)
{
    const tp_params_t *p = &d->p;
    int32_t ls, le, l, len, pos, inc0, inc1, nls = 0, nle = 0, way = 0;
    uint32_t j, frac, fade_len;
    float base, target, step, sp, mod, g0, g1, gain, gl, gr, pan, pre, rec, wear, age_a = 0.0f, hiss = 0.0f, sat_g = 0.0f,
          sat_m = 0.0f, inv_n = 1.0f / (float)n, se, sv, sc, sf, cg[6], dg[6], fg = 0.0f, fr2 = 0.0f, finv = 0.0f,
          s1, s2, fw, dfw, motor, pull = 0.0f;
    int miss = 0, writing, ignore = 0, fmode, fprime = 0, changed = 0, ready = 0, jumped = 0;
    const int lk = e->lock.on != 0;             /* (the lock: the transport's motor, and the place it holds) */

    d->h_lba[0] = d->h_lba[1] = TP_NONE;
    if (d->next_on == TP_CHANGE_NOW && (!lk || !d->lk_on || tp_lk_cued(e, d, n)))
        changed = tp_change_now(e, d, n);
    if (d->next_on == TP_CHANGE_NONE) {         /* the loop's ends as set (while a change waits, the old tape's) */
        d->rs = p->loop_start;
        d->re = p->loop_end;
    }
    len = (int32_t)d->tape.len;
    if (!tp_region(d, &ls, &le))
        return;
    l = le - ls;
    fade_len = p->fade > 0.0f ? (uint32_t)(p->fade * e->out_rate) : 0u;
    if (fade_len > TP_PAGE)                     /* 46 ms: the tail past the loop point stays within two pages */
        fade_len = TP_PAGE;
    if (fade_len > (uint32_t)l / 2u)
        fade_len = (uint32_t)l / 2u;
    d->fade_len = fade_len;
    if (changed && fade_len)                    /* the old tape fades out behind the new one */
        d->tail_left = d->tail_n = fade_len;
    /* a change as the head comes round its loop: ready once the new tape's pages where it lands are in */
    if (d->next_on == TP_CHANGE_LOOP && tp_span(d->next.len, p->loop_start, p->loop_end, &nls, &nle)) {
        int32_t s;
        way = tp_way(d);
        s = way < 0 ? nle - 1 : nls;
        ready = tp_lands(d, &d->next, s, way, nls, nle);
    }
    /* a seek (tp_seek) jumps once the pages there are in (the streamer loads them first), or TP_SEEK_WAIT on; the
     * old place fades out behind it as the loop point's tail does. REWIND ALL's (tp_rewind), to the loop's start (its
     * end, going backwards), as the others go (rewind_go: tp_rewind_ready) */
    if (d->seek >= 0 || (d->seek == TP_SEEK_START && e->rewind_go)) {
        int rw = d->seek == TP_SEEK_START;
        int32_t s = rw ? (tp_way(d) < 0 ? le - 1 : ls) : tp_wrap(d->seek < len ? d->seek : len - 1, ls, le);
        if (rw || tp_lands(d, &d->tape, s, tp_way(d), ls, le) || (float)d->seek_wait >= TP_SEEK_WAIT * e->out_rate) {
            d->tail_tape = d->tape;
            d->tail_pos = d->pos;
            d->tail_frac = d->frac;
            d->tail_left = d->tail_n = fade_len;
            d->pos = s;
            d->frac = 0;
            d->w_fresh = 1;
            d->seek = -1;
            d->seek_wait = 0;
            jumped = 1;
        } else {
            d->seek_wait += n;
        }
    }
    pos = d->pos;
    frac = d->frac;
    if (pos < ls || pos >= le)
        pos = tp_wrap(pos, ls, le);

    /* the motor: toward the set speed at 1 (speed unit) per `motor` seconds. Locked: a held deck at its share of the
     * transport's (tp_lock_step); one not held yet glides to that on its own, and is held from where it gets there */
    base = (float)d->tape.rate / e->out_rate;
    motor = lk ? e->lock.motor : p->motor;
    if (lk && d->lk_on)
        d->speed = tp_clampf(p->ratio * e->lk_v, -TP_MAX_SPEED, TP_MAX_SPEED);
    else {
        target = lk ? tp_clampf(p->ratio * e->lk_v, -TP_MAX_SPEED, TP_MAX_SPEED)
                    : p->play ? tp_clampf(p->speed, -TP_MAX_SPEED, TP_MAX_SPEED) : 0.0f;
        if (motor <= 0.0f)
            d->speed = target;
        else {
            step = (float)n / (motor * e->out_rate);
            if (d->speed < target)
                d->speed = d->speed + step < target ? d->speed + step : target;
            else if (d->speed > target)
                d->speed = d->speed - step > target ? d->speed - step : target;
        }
        if (lk && d->speed == target) {
            d->lk_on = 1;
            jumped = 1;                         /* (its place where it is: below) */
        }
    }
    sp = d->speed;
    /* held: the head pulled toward its place (a share of the speed at most; none at a standstill), or put there if it
     * is far off (it should never be) */
    if (lk && d->lk_on && !jumped && !changed && d->lk_ls == ls && d->lk_le == le) {
        float err = (float)(d->lk_pos - pos) + d->lk_frac - (float)frac * (1.0f / 65536.0f), most;
        if (err > 0.5f * (float)l)
            err -= (float)l;
        else if (err < -0.5f * (float)l)
            err += (float)l;
        if (tp_abs(err) > TP_LOCK_LOST * (float)d->tape.rate) {
            d->lk_lost++;
            jumped = 1;
        } else {
            most = TP_LOCK_PULL * tp_abs(sp * base);
            pull = tp_clampf(err * (1.0f / (TP_LOCK_TAU * e->out_rate)), -most, most);
        }
    }
    /* the step glides across the block from the last block's (the motor and the wobble, no zipper); an instant motor
     * jumps to its speed */
    inc0 = motor <= 0.0f ? tp_q16(sp * base * (1.0f + d->mod_last) + pull) : d->inc_last;
    mod = tp_mod(e, d, n);
    inc1 = tp_q16(sp * base * (1.0f + mod) + pull);
    d->inc_last = inc1;
    d->mod_last = mod;
    /* the head hears the tape move: near a standstill it fades with the speed (no level held from a stopped tape) */
    g1 = tp_abs(sp) >= TP_STILL ? 1.0f : tp_abs(sp) * (1.0f / TP_STILL);
    g0 = motor <= 0.0f ? g1 : d->move_g;
    d->move_g = g1;

    pre = tp_clampf(p->pre, 0.0f, 1.0f);
    rec = tp_clampf(p->rec, 0.0f, 1.0f);
    wear = tp_clampf(p->wear, 0.0f, 1.0f);
    writing = p->rec_on && d->tape.writable && !(pre >= 1.0f && (rec <= 0.0f || !in) && wear <= 0.0f);
    if (!writing)
        d->w_fresh = 1;
    if (p->age > 0.0f) {
        float a = tp_clampf(p->age, 0.0f, 1.0f);
        age_a = 0.95f - 0.7f * a;
        hiss = a * a * 300.0f;
    }
    if (p->sat > 0.0f) {
        float s = tp_clampf(p->sat, 0.0f, 1.0f);
        sat_g = (1.0f + 5.0f * s * s) * (1.0f / 32768.0f);
        sat_m = 32768.0f / tp_sqrt(1.0f + 5.0f * s * s);
    }
    /* the filter (a trapezoidal state-variable filter, after Zavalishin): its setting glides (~30 ms, so a turn makes
     * no steps), its cutoff is the block's. 0: none (and its state at rest). Near 0 (within 0.1) it is blended with
     * the dry sound, all dry at 0: turning out of 0, or through it from one side to the other, the filter starts
     * fresh (the low-pass from the sound's own level, the high-pass from rest) where it is barely heard, so nothing
     * clicks (the high-pass at 20 Hz still turns a low note's phase a little) */
    {
        float ft = tp_clampf(p->filter, -1.0f, 1.0f), was = d->flt;
        int changed;
        d->flt += (ft - d->flt) * tp_clampf((float)n / (0.03f * e->out_rate), 0.0f, 1.0f);
        if (ft == 0.0f && tp_abs(d->flt) < 0.002f)
            d->flt = 0.0f;
        fmode = d->flt < 0.0f ? -1 : d->flt > 0.0f ? 1 : 0;
        changed = fmode != (was < 0.0f ? -1 : was > 0.0f ? 1 : 0);
        if (changed) {
            d->flt_s1 = d->flt_s2 = 0.0f;
            fprime = fmode < 0;
        }
        fw = changed ? 0.0f : d->flt_w;
        d->flt_w = tp_clampf(10.0f * tp_abs(d->flt), 0.0f, 1.0f);
        dfw = (d->flt_w - fw) * inv_n;
        if (fmode) {
            float fc = fmode < 0 ? 20000.0f * tp_exp2(7.4f * d->flt) : 20.0f * tp_exp2(8.2f * d->flt), t;
            fc = tp_clampf(fc, 10.0f, 0.45f * e->out_rate);
            t = fc / (2.0f * e->out_rate);
            fg = tp_sin(t) / tp_sin(t + 0.25f);   /* tan(pi fc / fs) */
            fr2 = 0.8f + fg;                    /* 2R + g; R 0.4: a little resonance (Q 1.25) */
            finv = 1.0f / (1.0f + 0.8f * fg + fg * fg);
        }
    }
    s1 = d->flt_s1;
    s2 = d->flt_s2;
    gain = tp_clampf(p->level, 0.0f, 1.0f);
    gain = gain * gain * 256.0f;                /* 16-bit tape to the 24-bit mix */
    pan = tp_clampf(p->pan, 0.0f, 1.0f);
    gl = gain * (pan <= 0.5f ? 1.0f : 2.0f * (1.0f - pan));
    gr = gain * (pan >= 0.5f ? 1.0f : 2.0f * pan);
    se = e->fx_on ? gain * tp_clampf(p->echo, 0.0f, 1.0f) : 0.0f;   /* the sends, after the level */
    sv = e->fx_on ? gain * tp_clampf(p->verb, 0.0f, 1.0f) : 0.0f;
    sc = e->fx_on ? gain * tp_clampf(p->chorus, 0.0f, 1.0f) : 0.0f;
    sf = e->fx_on ? gain * tp_clampf(p->flange, 0.0f, 1.0f) : 0.0f;
    /* the gains glide across the block from the last block's: a level or pan turned, or a send switched off, makes no
     * step (no zipper, no click going round the echo). A tape just loaded starts at its own */
    {
        const float g[6] = {gl, gr, se, sv, sc, sf};
        for (j = 0; j < 6u; j++) {
            cg[j] = d->g_fresh ? g[j] : d->g_last[j];
            dg[j] = (g[j] - cg[j]) * inv_n;
            d->g_last[j] = g[j];
        }
        d->g_fresh = 0;
    }

    for (j = 0; j < n; j++) {
        float fi = (float)inc0 + (float)(inc1 - inc0) * (float)(j + 1u) * inv_n;
        int32_t inc = inc0 == inc1 ? inc1 : (int32_t)(fi + (fi >= 0.0f ? 0.5f : -0.5f));
        float x = tp_read(d, &d->tape, pos, frac, ls, le, 1, &miss), xin;
        uint32_t f;
        if (d->tail_left) {
            float g = 1.0f - (float)d->tail_left / (float)d->tail_n,
                  xt = tp_read(d, &d->tail_tape, d->tail_pos, d->tail_frac, 0, (int32_t)d->tail_tape.len, 0, &ignore);
            x = x * tp_sinq(g) + xt * tp_sinq(1.0f - g);
            f = d->tail_frac + ((uint32_t)inc & 0xFFFFu);
            d->tail_pos += (inc >> 16) + (int32_t)(f >> 16);
            d->tail_frac = f & 0xFFFFu;
            d->tail_left--;
        }
        /* advance */
        f = frac + ((uint32_t)inc & 0xFFFFu);
        pos += (inc >> 16) + (int32_t)(f >> 16);
        frac = f & 0xFFFFu;
        if (pos >= le || pos < ls) {
            int fwd = pos >= le;
            if (fade_len && fade_len <= (uint32_t)l) {
                d->tail_tape = d->tape;
                d->tail_pos = pos;              /* carries on past the loop point, unwrapped */
                d->tail_frac = frac;
                d->tail_left = d->tail_n = fade_len;
            }
            if (ready && fwd == (way > 0)) {    /* a change: onto the new tape, as far into its loop as this one's */
                int32_t over = fwd ? pos - le : ls - 1 - pos;
                uint32_t r0 = d->tape.rate;
                d->tape = d->next;
                d->rs = p->loop_start;
                d->re = p->loop_end;
                d->next_on = TP_CHANGE_NONE;
                ready = 0;
                ls = nls;
                le = nle;
                l = le - ls;
                pos = tp_wrap(fwd ? ls + over : le - 1 - over, ls, le);
                d->seek = -1;
                d->w_fresh = 1;
                jumped = 1;                     /* (held: its place goes on from here) */
                writing = 0;                    /* (the record head lifts across it, down again next block) */
                if (r0 && d->tape.rate != r0) { /* the step at the new tape's rate */
                    float k = (float)d->tape.rate / (float)r0;
                    inc0 = (int32_t)((float)inc0 * k);
                    inc1 = (int32_t)((float)inc1 * k);
                    d->inc_last = inc1;
                }
            } else
                pos = tp_wrap(pos, ls, le);
        }
        if (inc)
            d->dir = inc > 0 ? 1 : -1;
        /* record: the record head trails the play head by two samples */
        if (writing && inc) {
            int32_t dr = inc > 0 ? 1 : -1, wi = tp_wrap(pos - 2 * dr, ls, le);
            xin = in ? ((float)in[2u * j] + (float)in[2u * j + 1u]) * (0.5f / 256.0f) : 0.0f;
            if (d->w_fresh) {                   /* the head comes down here: from the next frame on */
                d->w_idx = wi;
                d->w_acc = 0.0f;
                d->w_n = 0;
                d->w_last = xin;
                d->w_fresh = 0;
            } else {
                d->w_acc += xin;
                d->w_n++;
            }
            if (wi != d->w_idx && d->w_n) {
                int32_t steps = dr > 0 ? wi - d->w_idx : d->w_idx - wi, k;
                float v = d->w_acc / (float)d->w_n;
                if (steps < 0)
                    steps += l;
                if (steps <= 8) {
                    for (k = 1; k <= steps; k++) {
                        tp_commit(d, d->w_idx, d->w_last + (v - d->w_last) * (float)k / (float)steps, pre, rec, wear);
                        d->w_idx = tp_wrap(d->w_idx + dr, ls, le);
                    }
                } else
                    d->w_idx = wi;              /* a jump (a turn, a seek): nothing written across it */
                d->w_last = v;
                d->w_acc = 0.0f;
                d->w_n = 0;
            }
        }
        /* playback's character */
        if (d->drop_left || d->drop_env != 1.0f) {
            float tgt = d->drop_left ? d->drop_gain : 1.0f;
            d->drop_env += (tgt - d->drop_env) * 0.004f;
            if (d->drop_left)
                d->drop_left--;
            else if (tp_abs(d->drop_env - 1.0f) < 1e-4f)
                d->drop_env = 1.0f;
            x *= d->drop_env;
        }
        if (age_a > 0.0f) {
            d->lp1 += age_a * (x - d->lp1);
            d->lp2 += age_a * (d->lp1 - d->lp2);
            x = d->lp2 + tp_noise(&d->rng) * hiss;
        }
        if (sat_g > 0.0f)
            x = tp_soft(x * sat_g) * sat_m;
        if (fmode) {
            float hp, bp, lp;
            if (fprime) {                       /* (the low-pass's state as if this sound had always been there) */
                s2 = x;
                fprime = 0;
            }
            hp = (x - fr2 * s1 - s2) * finv;
            bp = fg * hp + s1;
            s1 = fg * hp + bp;
            lp = fg * bp + s2;
            s2 = fg * bp + lp;
            fw += dfw;
            x += ((fmode < 0 ? lp : hp) - x) * fw;
        }
        if (g0 != 1.0f || g1 != 1.0f)
            x *= g0 + (g1 - g0) * (float)(j + 1u) * inv_n;
        cg[0] += dg[0];
        cg[1] += dg[1];
        cg[2] += dg[2];
        cg[3] += dg[3];
        cg[4] += dg[4];
        cg[5] += dg[5];
        e->mix[0][j] += x * cg[0];
        e->mix[1][j] += x * cg[1];
        e->bus[0][j] += x * cg[2];
        e->bus[1][j] += x * cg[3];
        e->bus[2][j] += x * cg[4];
        e->bus[3][j] += x * cg[5];
    }
    d->pos = pos;
    d->frac = frac;
    d->flt_s1 = s1;
    d->flt_s2 = s2;
    /* the lock's place: held, moved on by the transport (its speed across the block, as the head's glides), round the
     * loop as the head goes; else, or after a jump (a seek, a change, the loop's ends moved, just held), where the head
     * is. A change cued (tp_lk_cued) counts down as the place comes to it */
    if (lk && d->lk_on && !jumped && !changed && d->lk_ls == ls && d->lk_le == le) {
        float adv = p->ratio * base * (float)n * 0.5f * (e->lk_v0 + e->lk_v), f = d->lk_frac + adv;
        int32_t w = (int32_t)f;
        if ((float)w > f)
            w--;
        d->lk_pos = tp_wrap(d->lk_pos + w, ls, le);
        d->lk_frac = f - (float)w;
        if (d->land >= 0 && d->lk_cue > 0.0f) {
            d->lk_cue -= tp_abs(adv);
            if (d->lk_cue <= 0.0f)
                d->next_wait = 0;
        }
    } else {
        d->lk_pos = pos;
        d->lk_frac = (float)frac * (1.0f / 65536.0f);
    }
    d->lk_ls = ls;
    d->lk_le = le;
    if (miss && (g0 > 0.0f || g1 > 0.0f))      /* (a stopped head is silent: a page it waits for is not heard, as at
                                                 * its loop's start, END turned onto pages not yet in) */
        d->underruns++;
}

void tp_render(tp_engine_t *e, const int32_t *in, int32_t *out, uint32_t n)
{
    while (n) {
        uint32_t m = n > TP_BLOCK_MAX ? TP_BLOCK_MAX : n, j, k;
        for (j = 0; j < m; j++)
            e->mix[0][j] = e->mix[1][j] = e->bus[0][j] = e->bus[1][j] = e->bus[2][j] = e->bus[3][j] = 0.0f;
        tp_lock_step(e, m);
        if (e->rewind)
            tp_rewind_ready(e, m);
        for (k = 0; k < TP_DECKS; k++)
            if (e->deck[k].loaded)
                tp_deck_render(e, &e->deck[k], in, m);
        if (e->rewind_go) {                     /* (REWIND ALL done: every deck sent has gone) */
            e->rewind = e->rewind_go = 0;
            e->rewind_wait = 0;
        }
        if (e->fx_on)
            fx_process(&e->fx, e->bus[0], e->bus[1], e->bus[2], e->bus[3], e->mix[0], e->mix[1], m);
        for (j = 0; j < m; j++) {
            float l = tp_clampf(e->mix[0][j], -8388608.0f, 8388607.0f),
                  r = tp_clampf(e->mix[1][j], -8388608.0f, 8388607.0f);
            out[2u * j] = (int32_t)(l + (l >= 0.0f ? 0.5f : -0.5f));
            out[2u * j + 1u] = (int32_t)(r + (r >= 0.0f ? 0.5f : -0.5f));
        }
        if (in)
            in += 2u * m;
        out += 2u * m;
        n -= m;
    }
}

/* --------------------------------------------------------------------------------------------- main loop --- */
void tp_defaults(tp_params_t *p)
{
    p->speed = p->ratio = 1.0f;
    p->motor = 0.3f;
    p->level = 0.85f;
    p->pan = 0.5f;
    p->pre = 0.85f;
    p->rec = 1.0f;
    p->wow = p->flutter = p->sat = p->age = p->drops = p->wear = p->filter = 0.0f;
    p->echo = p->verb = p->chorus = p->flange = 0.0f;
    p->fade = 0.01f;
    p->loop_start = p->loop_end = 0;
    p->play = p->rec_on = 0;
}

void tp_init(tp_engine_t *e, tp_page_t *pages, float out_rate)
{
    uint32_t k, s;
    uint8_t *b = (uint8_t *)e;
    for (s = 0; s < sizeof *e; s++)
        b[s] = 0;
    e->out_rate = out_rate;
    for (k = 0; k < TP_DECKS; k++) {
        tp_deck_t *d = &e->deck[k];
        d->c.page = pages + k * TP_SLOTS;
        for (s = 0; s < TP_SLOTS; s++) {
            d->c.lba[s] = TP_NONE;
            d->c.st[s] = TP_EMPTY;
        }
        tp_defaults(&d->p);
        d->seek = -1;
        d->land = -1;
        d->dir = 1;
        d->drop_env = d->flake_env = 1.0f;
        d->rng = 0x9E3779B9u * (k + 1u);
    }
}

void tp_fx_init(tp_engine_t *e, int16_t *echo_buf, uint32_t echo_log2, int16_t *verb_buf)
{
    e->fx_on = 0;
    TP_BARRIER();
    fx_defaults(&e->fx);
    fx_init(echo_buf, echo_log2, verb_buf, e->out_rate);
    TP_BARRIER();
    e->fx_on = echo_buf != 0 || verb_buf != 0;
}

void tp_load(tp_engine_t *e, uint32_t deck, const tp_tape_t *t, uint32_t pos)
{
    tp_deck_t *d = &e->deck[deck];
    d->loaded = 0;
    TP_BARRIER();
    if (!t) {                                   /* (off: its motor stopped, which the render no longer sees to) */
        d->speed = d->move_g = 0.0f;            /* (nor the step it glides from: the next tape on starts at rest) */
        d->inc_last = 0;
        d->lk_on = 0;
        return;
    }
    d->tape = *t;
    d->pos = (int32_t)(pos < t->len ? pos : 0u);
    d->frac = 0;
    d->seek = -1;
    d->seek_wait = 0;
    d->next_on = TP_CHANGE_NONE;
    d->tail_left = 0;
    d->w_fresh = 1;
    d->w_lp = 0.0f;
    d->g_fresh = 1;
    d->lk_on = 0;                               /* (locked: it joins as its motor gets to its share) */
    d->land = -1;
    d->underruns = d->lost_writes = d->lk_lost = 0;
    TP_BARRIER();
    d->loaded = 1;
}

void tp_change(tp_engine_t *e, uint32_t deck, const tp_tape_t *t, int when, uint32_t loop_start, uint32_t loop_end)
{
    tp_deck_t *d = &e->deck[deck];
    if (t && !d->loaded) {
        d->p.loop_start = loop_start;
        d->p.loop_end = loop_end;
        tp_load(e, deck, t, loop_start);        /* (on its loop, not the tape's first sample) */
        return;
    }
    d->next_on = TP_CHANGE_BUSY;                /* (the render leaves it, and the loop's ends, alone meanwhile) */
    TP_BARRIER();
    if (t) {
        d->next = *t;
        d->next_wait = 0;
    }
    d->land = -1;                               /* (held: cued afresh, tp_lk_cued) */
    d->p.loop_start = loop_start;
    d->p.loop_end = loop_end;
    TP_BARRIER();
    d->next_on = (uint8_t)(!t ? TP_CHANGE_NONE : when == TP_CHANGE_LOOP ? TP_CHANGE_LOOP : TP_CHANGE_NOW);
}

void tp_seek(tp_engine_t *e, uint32_t deck, uint32_t pos) { e->deck[deck].seek = (int32_t)pos; }

void tp_rewind(tp_engine_t *e)
{
    uint32_t k;
    e->rewind = 0;
    TP_BARRIER();
    for (k = 0; k < TP_DECKS; k++)
        if (e->deck[k].loaded)
            e->deck[k].seek = TP_SEEK_START;
    e->rewind_wait = 0;
    TP_BARRIER();
    e->rewind = 1;
}

void tp_lock(tp_engine_t *e, int on)
{
    TP_BARRIER();
    e->lock.on = (uint8_t)(on != 0);
}

void tp_sync(tp_engine_t *e, int on) { e->sync = on != 0; }

uint32_t tp_dirty(const tp_engine_t *e)
{
    uint32_t k, s, n = 0;
    for (k = 0; k < TP_DECKS; k++)
        for (s = 0; s < TP_SLOTS; s++)
            n += e->deck[k].c.st[s] == TP_DIRTY || e->deck[k].c.st[s] == TP_FLUSHING;
    return n;
}

/* the pages a deck wants, most urgent first: a seek's or a change's, a fading tail's, its head's, the one behind it,
 * then ahead round the loop, the splice's tail past the loop point as the head comes to it. dist: tape samples until
 * the head reaches it */
typedef struct {
    uint32_t lba[TP_SLOTS];
    uint32_t dist[TP_SLOTS];
    uint32_t n;
} tp_need_t;

static void tp_need_add(const tp_tape_t *t, tp_need_t *w, int32_t i, uint32_t dist)
{
    uint32_t k, lba;
    if (w->n >= TP_SLOTS || i < 0 || (uint32_t)i >= t->len)
        return;
    lba = tp_lba(t, i);
    for (k = 0; k < w->n; k++)
        if (w->lba[k] == lba)
            return;
    w->lba[w->n] = lba;
    w->dist[w->n++] = dist;
}

static void tp_needs(const tp_deck_t *d, tp_need_t *w)
{
    const tp_tape_t *t = &d->tape;
    int32_t ls, le, q, dir = tp_way(d), nls, nle, sk = d->seek;
    uint32_t k, dist = 0, wrapped = 0, fade = d->fade_len;
    uint8_t when = d->next_on;
    w->n = 0;
    if (!tp_region(d, &ls, &le))
        return;
    if (sk >= 0 || sk == TP_SEEK_START) {       /* a seek's pages first: the head waits for them (REWIND ALL's: at the
                                                 * loop's start, or its end going backwards) */
        int32_t len = (int32_t)d->tape.len,
                s = sk == TP_SEEK_START ? (dir < 0 ? le - 1 : ls) : tp_wrap(sk < len ? sk : len - 1, ls, le);
        tp_need_add(t, w, tp_wrap(s - 2, ls, le), 0);
        tp_need_add(t, w, tp_wrap(s + 2, ls, le), 0);
        tp_need_add(t, w, tp_wrap(s + dir * TP_RUNWAY, ls, le), 0);
    }
    if ((when == TP_CHANGE_NOW || when == TP_CHANGE_LOOP) &&
        tp_span(d->next.len, d->p.loop_start, d->p.loop_end, &nls, &nle)) {   /* a change's, where the head lands (a
                                                 * held deck's: where it is cued, tp_lk_cued) */
        int32_t land = d->land,
                s = when == TP_CHANGE_NOW && land >= 0 ? tp_wrap(land, nls, nle) : dir < 0 ? nle - 1 : nls;
        tp_need_add(&d->next, w, tp_wrap(s - 2, nls, nle), 0);
        tp_need_add(&d->next, w, tp_wrap(s + 2, nls, nle), 0);
        tp_need_add(&d->next, w, tp_wrap(s + dir * TP_RUNWAY, nls, nle), 0);
    }
    if (d->tail_left) {                         /* a tail fading, on the tape it reads (across a change, the old) */
        tp_need_add(&d->tail_tape, w, d->tail_pos, 0);
        tp_need_add(&d->tail_tape, w, d->tail_pos + dir * (int32_t)d->tail_left, 0);
    }
    q = tp_wrap(d->pos, ls, le);
    tp_need_add(t, w, q, 0);
    tp_need_add(t, w, tp_wrap(q - 3 * dir, ls, le), 0);
    for (k = 0; k < TP_AHEAD; k++) {
        int32_t pg = q >> TP_PAGE_LOG2;
        if (dir > 0) {
            int32_t end = (pg + 1) << TP_PAGE_LOG2;
            if (end > le)
                end = le;
            dist += (uint32_t)(end - q);
            q = end;
            if (q >= le) {                      /* round the loop: the splice's tail past its end, as urgent */
                q = ls;
                if (!wrapped++ && fade) {
                    tp_need_add(t, w, le, dist);
                    tp_need_add(t, w, le + (int32_t)fade - 1, dist);
                }
            }
        } else {
            int32_t start = pg << TP_PAGE_LOG2;
            if (start < ls)
                start = ls;
            dist += (uint32_t)(q - start + 1);
            q = start - 1;
            if (q < ls) {
                q = le - 1;
                if (!wrapped++ && fade) {
                    tp_need_add(t, w, ls - 1, dist);
                    tp_need_add(t, w, ls - (int32_t)fade, dist);
                }
            }
        }
        tp_need_add(t, w, q, dist);
    }
}

static int tp_needed(const tp_need_t *w, uint32_t lba)
{
    uint32_t k;
    for (k = 0; k < w->n; k++)
        if (w->lba[k] == lba)
            return 1;
    return 0;
}

static int tp_start(tp_engine_t *e, const tp_io_t *io, uint32_t deck, uint32_t slot, int write, uint32_t lba)
{
    tp_cache_t *c = &e->deck[deck].c;
    if (write) {
        c->again[slot] = 0;
        c->st[slot] = TP_FLUSHING;
    } else {
        c->st[slot] = TP_LOADING;
        TP_BARRIER();
        c->lba[slot] = lba;
    }
    TP_BARRIER();
    if (io->start(io->ctx, write, lba, TP_PAGE_SECTORS, c->page[slot].s) < 0) {
        if (write)
            c->st[slot] = TP_DIRTY;
        else {
            c->st[slot] = TP_EMPTY;
            c->lba[slot] = TP_NONE;
        }
        return 0;
    }
    e->busy = 1;
    e->op_deck = (uint8_t)deck;
    e->op_slot = (uint8_t)slot;
    e->op_write = (uint8_t)write;
    e->op_lba = lba;
    return 1;
}

static void tp_finish(tp_engine_t *e, int r)
{
    tp_cache_t *c = &e->deck[e->op_deck].c;
    uint32_t s = e->op_slot;
    if (!e->op_write) {
        TP_BARRIER();
        if (r > 0) {
            c->st[s] = TP_CLEAN;
            e->reads++;
        } else {
            c->st[s] = TP_EMPTY;
            c->lba[s] = TP_NONE;
            e->io_errors++;
        }
    } else if (r > 0) {
        c->st[s] = TP_CLEAN;                    /* then `again`: a write by the render in between is not lost */
        TP_BARRIER();
        if (c->again[s]) {
            c->again[s] = 0;
            c->st[s] = TP_DIRTY;
        }
        e->writes++;
    } else {
        c->st[s] = TP_DIRTY;                    /* tried again later */
        e->io_errors++;
    }
    e->busy = 0;
}

/* a dirty page to write back: not one a head is recording on (unless syncing) */
static int tp_flush_one(tp_engine_t *e, const tp_io_t *io)
{
    uint32_t k, s;
    for (k = 0; k < TP_DECKS; k++) {
        tp_deck_t *d = &e->deck[k];
        uint32_t hot0 = TP_NONE, hot1 = TP_NONE;
        if (d->loaded && !e->sync) {
            hot0 = d->tape.lba + ((uint32_t)d->pos >> TP_PAGE_LOG2) * TP_PAGE_SECTORS;
            hot1 = d->tape.lba + ((uint32_t)d->w_idx >> TP_PAGE_LOG2) * TP_PAGE_SECTORS;
        }
        for (s = 0; s < TP_SLOTS; s++)
            if (d->c.st[s] == TP_DIRTY && d->c.lba[s] != hot0 && d->c.lba[s] != hot1)
                return tp_start(e, io, k, s, 1, d->c.lba[s]);
    }
    return 0;
}

int tp_stream(tp_engine_t *e, const tp_io_t *io)
{
    tp_need_t w[TP_DECKS];
    uint32_t k, s, best_k = TP_NONE, best_lba = 0;
    float best_t = 3.4e38f;
    if (e->busy) {
        int r = io->poll(io->ctx);
        if (r == 0)
            return 1;
        tp_finish(e, r);
    }
    /* the most urgent page not in the cache */
    for (k = 0; k < TP_DECKS; k++) {
        tp_deck_t *d = &e->deck[k];
        float rate;
        w[k].n = 0;
        if (!d->loaded)
            continue;
        tp_needs(d, &w[k]);
        rate = tp_abs(d->speed);
        if (d->p.play && tp_abs(d->p.speed) > rate)
            rate = tp_abs(d->p.speed);
        rate *= (float)d->tape.rate / e->out_rate;
        if (rate < 0.01f)
            rate = 0.01f;
        for (s = 0; s < w[k].n; s++) {
            uint32_t i, have = 0;
            for (i = 0; i < TP_SLOTS; i++)
                if (d->c.lba[i] == w[k].lba[s] && d->c.st[i] != TP_EMPTY)
                    have = 1;
            if (!have) {
                float t = (float)w[k].dist[s] / rate;
                if (t < best_t) {
                    best_t = t;
                    best_k = k;
                    best_lba = w[k].lba[s];
                }
                break;
            }
        }
    }
    if (best_k != TP_NONE && (best_t < TP_FLUSH_SLACK || !tp_flush_one(e, io))) {
        tp_deck_t *d = &e->deck[best_k];
        uint32_t empty = TP_NONE, clean = TP_NONE, dirty = TP_NONE;
        for (s = 0; s < TP_SLOTS; s++) {
            uint8_t st = d->c.st[s];
            if (st == TP_EMPTY) {
                empty = s;
                break;
            }
            if (tp_needed(&w[best_k], d->c.lba[s]))
                continue;
            if (st == TP_CLEAN && clean == TP_NONE)
                clean = s;
            else if (st == TP_DIRTY && dirty == TP_NONE)
                dirty = s;
        }
        if (empty != TP_NONE)
            return tp_start(e, io, best_k, empty, 0, best_lba);
        if (clean != TP_NONE)
            return tp_start(e, io, best_k, clean, 0, best_lba);
        if (dirty != TP_NONE)                   /* room is made by writing a page back first */
            return tp_start(e, io, best_k, dirty, 1, d->c.lba[dirty]);
    }
    if (!e->busy)
        tp_flush_one(e, io);                    /* nothing to read: write back */
    return e->busy;
}
