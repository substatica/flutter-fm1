/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 flutter contributors */
/* The send effects (fx.h): the tape echo, Clouds' reverb (reverb.c, MIT, included here as one unit), the chorus and
 * the flanger. The echo follows murmur's (app/dsp/echo.c: the line in int16 at x 16384, TIME gliding like tape, the
 * loop's low-pass and soft limit) and adds the multi-head tape machine: three playback heads, the tape at half rate,
 * its wobble, drive. The chorus and the flanger are short lines of their own at the output's rate, their delays
 * worked out once a block and slid across it. */
#include "fx.h"
#include "dsp.h"

#include "reverb.c"

#define EC_SCALE 16384.0f                       /* the line stores +-2 of headroom */
#define EC_MIN 16.0f                            /* half-rate samples: the shortest delay */

static struct {
    int16_t *buf;
    uint32_t mask, w;
    float hs;                                   /* the line's rate: half the output's */
    float t;                                    /* the third head's delay now (half-rate samples), gliding */
    float lp, hp;                               /* the loop's filters */
    float ph_w, ph_f, drift, drift_t;
    uint32_t drift_next, rng;
    float acc;                                  /* the input frame waiting for its pair */
    uint32_t odd;
    float yl[2], yr[2];                         /* the last two half-rate outputs, for the upsampling */
    rv_t rv;
    uint8_t ec_on, rv_on;
    float out_rate;
    float tl[256], tr[256];                     /* the reverb's block */
    /* the chorus and the flanger: their lines, the swaying delays (the last block's, in samples), and the samples
     * since their send last had anything in it (past a second they rest, their lines cleared) */
    int16_t ch_buf[FX_CHORUS_LEN], fl_buf[FX_FLANGE_LEN];
    uint32_t ch_w, fl_w, ch_quiet, fl_quiet;
    float ch_ph, ch_ph2, ch_d[2], ch_lp, fl_ph, fl_d[2], fl_hp;
    uint8_t ch_fresh, fl_fresh;
} F;

void fx_defaults(fx_params_t *p)
{
    p->echo_time = 0.45f;
    p->echo_fdbk = 0.45f;
    p->echo_tone = 0.6f;
    p->echo_wobble = 0.25f;
    p->echo_drive = 0.3f;
    p->echo_level = 0.7f;
    p->echo_verb = 0.3f;
    p->echo_heads = 4u;                         /* head 3 */
    p->verb_level = 0.6f;
    p->verb_decay = 0.6f;
    p->verb_damp = 0.4f;
    p->chorus_rate = 0.3f;
    p->chorus_depth = 0.4f;
    p->chorus_level = 0.8f;
    p->flange_rate = 0.25f;
    p->flange_depth = 0.6f;
    p->flange_fdbk = 0.5f;
    p->flange_level = 0.8f;
}

static float fx_sin_rad(float x) { return tp_sin(x * (1.0f / 6.2831853f)); }

void fx_init(int16_t *echo_buf, uint32_t echo_log2, int16_t *verb_buf, float out_rate)
{
    uint32_t i;
    F.out_rate = out_rate;
    F.hs = 0.5f * out_rate;
    F.ec_on = echo_buf != 0;
    F.rv_on = verb_buf != 0;
    if (F.ec_on) {
        F.buf = echo_buf;
        F.mask = (1u << echo_log2) - 1u;
        for (i = 0; i <= F.mask; i++)
            echo_buf[i] = 0;
    }
    F.w = 0;
    F.t = 0.45f * F.hs;
    F.lp = F.hp = 0.0f;
    F.ph_w = F.ph_f = F.drift = F.drift_t = 0.0f;
    F.drift_next = 0;
    F.rng = 0x2545F491u;
    F.acc = 0.0f;
    F.odd = 0;
    F.yl[0] = F.yl[1] = F.yr[0] = F.yr[1] = 0.0f;
    if (F.rv_on)
        rv_init(&F.rv, verb_buf);
    for (i = 0; i < FX_CHORUS_LEN; i++)
        F.ch_buf[i] = 0;
    for (i = 0; i < FX_FLANGE_LEN; i++)
        F.fl_buf[i] = 0;
    F.ch_w = F.fl_w = 0;
    F.ch_quiet = F.fl_quiet = 0xFFFFFFFFu;      /* resting till something is sent */
    F.ch_ph = F.fl_ph = 0.0f;
    F.ch_ph2 = 0.25f;
    F.ch_lp = F.fl_hp = 0.0f;
    F.ch_fresh = F.fl_fresh = 1;
}

float fx_echo_max(void) { return F.ec_on ? ((float)F.mask - 8.0f) / F.hs : 0.0f; }

static inline float ec_tap(float back)          /* the line `back` half-rate samples ago, linear between samples */
{
    uint32_t i = (uint32_t)back;
    float f = back - (float)i;
    float a = (float)F.buf[(F.w - 1u - i) & F.mask], b = (float)F.buf[(F.w - 2u - i) & F.mask];
    return (a + (b - a) * f) * (1.0f / EC_SCALE);
}

/* one step of the echo tape at half rate: x in (+-1), the heads' stereo out */
static void ec_step(const fx_params_t *p, float x, float *ol, float *or_)
{
    static const float pan_l[3] = {1.0f, 0.3f, 0.7f}, pan_r[3] = {0.3f, 1.0f, 0.7f};
    float dt = 1.0f / F.hs, target, mod, wob, T, sum = 0.0f, l = 0.0f, r = 0.0f, fb, k, dp, drive, y;
    uint32_t heads = p->echo_heads & 7u, h, nh = 0;
    if (!heads)
        heads = 4u;
    /* the tape's wobble: a slow wow, a drift, a flutter */
    wob = tp_clampf(p->echo_wobble, 0.0f, 1.0f);
    mod = 0.0f;
    if (wob > 0.0f) {
        F.ph_w += 0.7f * dt;
        F.ph_f += 9.3f * dt;
        if (F.ph_w >= 1.0f)
            F.ph_w -= 1.0f;
        if (F.ph_f >= 1.0f)
            F.ph_f -= 1.0f;
        if (F.drift_next == 0u) {
            F.drift_t = tp_noise(&F.rng);
            F.drift_next = (uint32_t)((0.4f + tp_uni(&F.rng)) * F.hs);
        } else
            F.drift_next--;
        F.drift += (F.drift_t - F.drift) * (dt / 0.5f);
        mod = wob * wob * (0.006f * tp_sin(F.ph_w) + 0.004f * F.drift + 0.0015f * tp_sin(F.ph_f));
    }
    /* TIME glides (~0.15 s): the repeats bend in pitch as it turns */
    target = tp_clampf(p->echo_time * F.hs, EC_MIN, (float)F.mask - 8.0f);
    F.t += (target - F.t) * (dt / 0.15f);
    T = F.t * (1.0f + mod);
    if (T > (float)F.mask - 8.0f)
        T = (float)F.mask - 8.0f;
    for (h = 0; h < 3u; h++)
        if (heads & (1u << h)) {
            float v = ec_tap(T * (float)(h + 1u) * (1.0f / 3.0f));
            sum += v;
            l += v * pan_l[h];
            r += v * pan_r[h];
            nh++;
        }
    /* round the loop: the heads together, a low end kept from building up, the top end lost, the tape saturating */
    fb = sum / (float)nh;
    F.hp += (fb - F.hp) * (6.2831853f * 60.0f * dt);
    fb -= F.hp;
    k = (700.0f + 8300.0f * p->echo_tone * p->echo_tone) * 6.2831853f * dt;
    F.lp += (fb - F.lp) * (k > 1.0f ? 1.0f : k);
    dp = tp_clampf(p->echo_drive, 0.0f, 1.0f);
    drive = 1.0f + 3.0f * dp;                   /* driven harder, the tape squashes and sustains more */
    y = x + tp_clampf(p->echo_fdbk, 0.0f, 1.0f) * 1.1f * F.lp;
    y = tp_soft(y * drive) / drive * (1.0f + 0.6f * dp);
    y *= EC_SCALE;
    F.buf[F.w & F.mask] = (int16_t)(y > 32767.0f ? 32767.0f : y < -32768.0f ? -32768.0f : y);
    F.w++;
    *ol = l / (float)nh;
    *or_ = r / (float)nh;
}

/* a short line `back` samples before its write point, linear between samples (back at least 0) */
static inline float ln_tap(const int16_t *b, uint32_t mask, uint32_t w, float back)
{
    uint32_t i = (uint32_t)back;
    float f = back - (float)i;
    float x = (float)b[(w - 1u - i) & mask], y = (float)b[(w - 2u - i) & mask];
    return (x + (y - x) * f) * (1.0f / EC_SCALE);
}

/* the send's block in: 1 if it should run (something sent, or sent within a second), 0 resting. Going to rest
 * clears the line, so a send coming back starts from silence */
static int fx_awake(const float *in, uint32_t n, uint32_t *quiet, int16_t *buf, uint32_t len, uint8_t *fresh)
{
    uint32_t j;
    for (j = 0; j < n; j++)
        if (in[j] != 0.0f) {
            *quiet = 0;
            return 1;
        }
    if (*quiet == 0xFFFFFFFFu)
        return 0;
    *quiet += n;
    if (*quiet < (uint32_t)F.out_rate)
        return 1;
    for (j = 0; j < len; j++)
        buf[j] = 0;
    *quiet = 0xFFFFFFFFu;
    *fresh = 1;
    return 0;
}

static void fx_chorus(const fx_params_t *p, const float *in, float *l, float *r, uint32_t n)
{
    const float to1 = 1.0f / 8388608.0f, ms = 0.001f * F.out_rate, inv_n = 1.0f / (float)n;
    float rate = tp_clampf(p->chorus_rate, 0.0f, 1.0f), depth = tp_clampf(p->chorus_depth, 0.0f, 1.0f),
          lev = tp_clampf(p->chorus_level, 0.0f, 1.0f) * 8388608.0f, hz = 0.15f + 2.85f * rate * rate,
          sw = (0.3f + 5.7f * depth) * ms, d0[2], d1[2], k = 6.2831853f * 9000.0f / F.out_rate;
    uint32_t j, c;
    k = k / (1.0f + k);                         /* a one-pole's step: ~6 kHz */
    /* the sway at the block's end: a wave and a slower one under it; left and right in opposite phase */
    F.ch_ph += hz * (float)n / F.out_rate;
    F.ch_ph2 += 0.37f * hz * (float)n / F.out_rate;
    F.ch_ph -= (float)(int32_t)F.ch_ph;
    F.ch_ph2 -= (float)(int32_t)F.ch_ph2;
    for (c = 0; c < 2u; c++) {
        float s = 0.75f * tp_sin(F.ch_ph + 0.5f * (float)c) + 0.25f * tp_sin(F.ch_ph2 + 0.5f * (float)c);
        d1[c] = 7.0f * ms + sw * (1.0f + s);
        d0[c] = F.ch_fresh ? d1[c] : F.ch_d[c];
        F.ch_d[c] = d1[c];
    }
    F.ch_fresh = 0;
    for (j = 0; j < n; j++) {
        float t = (float)(j + 1u) * inv_n, y;
        /* the copies a touch darker than the tape (they were tape too) */
        F.ch_lp += (in[j] * to1 - F.ch_lp) * k;
        y = F.ch_lp * EC_SCALE;
        F.ch_buf[F.ch_w & (FX_CHORUS_LEN - 1u)] = (int16_t)(y > 32767.0f ? 32767.0f : y < -32768.0f ? -32768.0f : y);
        F.ch_w++;
        l[j] += ln_tap(F.ch_buf, FX_CHORUS_LEN - 1u, F.ch_w, d0[0] + (d1[0] - d0[0]) * t) * lev;
        r[j] += ln_tap(F.ch_buf, FX_CHORUS_LEN - 1u, F.ch_w, d0[1] + (d1[1] - d0[1]) * t) * lev;
    }
}

static void fx_flanger(const fx_params_t *p, const float *in, float *l, float *r, uint32_t n)
{
    const float to1 = 1.0f / 8388608.0f, ms = 0.001f * F.out_rate, inv_n = 1.0f / (float)n,
                hp = 6.2831853f * 40.0f / F.out_rate;
    float rate = tp_clampf(p->flange_rate, 0.0f, 1.0f), depth = tp_clampf(p->flange_depth, 0.0f, 1.0f),
          fb = 0.85f * tp_clampf(p->flange_fdbk, 0.0f, 1.0f), hz = 0.03f + 1.47f * rate * rate,
          lo = 0.25f * ms, hi = (0.75f + 7.25f * depth) * ms, lev, d0[2], d1[2];
    uint32_t j, c;
    lev = tp_clampf(p->flange_level, 0.0f, 1.0f) * (1.0f - 0.5f * fb) * 8388608.0f;   /* the feedback's build-up */
    F.fl_ph += hz * (float)n / F.out_rate;
    F.fl_ph -= (float)(int32_t)F.fl_ph;
    for (c = 0; c < 2u; c++) {
        /* the sweep spends longer at the short delays, where the comb's teeth are far apart and move fast */
        float u = 0.5f + 0.5f * tp_sin(F.fl_ph + 0.2f * (float)c);
        d1[c] = lo + (hi - lo) * u * u;
        d0[c] = F.fl_fresh ? d1[c] : F.fl_d[c];
        F.fl_d[c] = d1[c];
    }
    F.fl_fresh = 0;
    for (j = 0; j < n; j++) {
        float t = (float)(j + 1u) * inv_n, a, b, y;
        a = ln_tap(F.fl_buf, FX_FLANGE_LEN - 1u, F.fl_w, d0[0] + (d1[0] - d0[0]) * t);
        b = ln_tap(F.fl_buf, FX_FLANGE_LEN - 1u, F.fl_w, d0[1] + (d1[1] - d0[1]) * t);
        /* round the loop: the low end kept from building up, the tape limiting it */
        y = in[j] * to1 + fb * a;
        F.fl_hp += (y - F.fl_hp) * hp;
        y = tp_soft(y - F.fl_hp) * EC_SCALE;
        F.fl_buf[F.fl_w & (FX_FLANGE_LEN - 1u)] = (int16_t)(y > 32767.0f ? 32767.0f : y < -32768.0f ? -32768.0f : y);
        F.fl_w++;
        l[j] += a * lev;
        r[j] += b * lev;
    }
}

void fx_process(const fx_params_t *p, const float *echo_in, float *verb_in, const float *chorus_in,
                const float *flange_in, float *l, float *r, uint32_t n)
{
    const float to1 = 1.0f / 8388608.0f, to24 = 8388608.0f;
    uint32_t j;
    if (chorus_in && fx_awake(chorus_in, n, &F.ch_quiet, F.ch_buf, FX_CHORUS_LEN, &F.ch_fresh))
        fx_chorus(p, chorus_in, l, r, n);
    if (flange_in && fx_awake(flange_in, n, &F.fl_quiet, F.fl_buf, FX_FLANGE_LEN, &F.fl_fresh))
        fx_flanger(p, flange_in, l, r, n);
    if (F.ec_on && echo_in) {
        float lev = tp_clampf(p->echo_level, 0.0f, 1.0f) * to24, ev = tp_clampf(p->echo_verb, 0.0f, 1.0f) * to24;
        for (j = 0; j < n; j++) {
            float el, er;
            F.acc += echo_in[j] * to1;
            if (F.odd) {                        /* a pair in: the tape moves one step */
                F.yl[0] = F.yl[1];
                F.yr[0] = F.yr[1];
                ec_step(p, 0.5f * F.acc, &F.yl[1], &F.yr[1]);
                F.acc = 0.0f;
                el = 0.5f * (F.yl[0] + F.yl[1]);
                er = 0.5f * (F.yr[0] + F.yr[1]);
            } else {
                el = F.yl[1];
                er = F.yr[1];
            }
            F.odd ^= 1u;
            l[j] += el * lev;
            r[j] += er * lev;
            if (verb_in)
                verb_in[j] += 0.5f * (el + er) * ev;
        }
    }
    if (F.rv_on && verb_in) {
        float lev = tp_clampf(p->verb_level, 0.0f, 1.0f) * to24;
        uint32_t m;
        F.rv.amount = 1.0f;
        F.rv.diffusion = 0.7f;
        F.rv.input_gain = 0.2f;
        F.rv.reverb_time = 0.35f + 0.63f * tp_clampf(p->verb_decay, 0.0f, 1.0f);
        F.rv.lp = 0.97f - 0.37f * tp_clampf(p->verb_damp, 0.0f, 1.0f);
        for (j = 0; j < n; j += m) {
            uint32_t i;
            m = n - j > 256u ? 256u : n - j;
            for (i = 0; i < m; i++)
                F.tl[i] = F.tr[i] = verb_in[j + i] * to1;
            rv_process(&F.rv, F.tl, F.tr, m, fx_sin_rad);
            for (i = 0; i < m; i++) {
                l[j + i] += F.tl[i] * lev;
                r[j + i] += F.tr[i] * lev;
            }
        }
    }
}
