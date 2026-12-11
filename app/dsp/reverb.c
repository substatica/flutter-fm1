/* SPDX-License-Identifier: MIT
 * Copyright 2014 Emilie Gillet.
 *
 * Author: Emilie Gillet (emilie.o.gillet@gmail.com)
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy
 * of this software and associated documentation files (the "Software"), to deal
 * in the Software without restriction, including without limitation the rights
 * to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
 * copies of the Software, and to permit persons to whom the Software is
 * furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in
 * all copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 * AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 * OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN
 * THE SOFTWARE.
 *
 * See http://creativecommons.org/licenses/MIT/ for more information.
 */
/* Clouds' reverb (github.com/pichenettes/eurorack, f4cfa76: clouds/dsp/fx/reverb.h and the parts of
 * clouds/dsp/fx/fx_engine.h it uses), ported to C for murmur (2026): the same Griesinger / Dattorro topology, delay
 * lengths, modulation and 12-bit storage (int16 at x 4096: +-8 of headroom). Changed: plain C over one int16 buffer of
 * RV_SIZE; the LFOs a sine at the same rates in Hz at 44.1 kHz (Clouds: 32 kHz), still updated every 32 samples and
 * running 0..1; float in and out, +-1. Included by grain.c (one unit); no libm (rv_sin is passed in).
 * (flutter) Taken unchanged from murmur (github.com/substatica/murmur-fm1, app/dsp/reverb.c) but for this note:
 * included by fx.c, which feeds it the reverb send bus at amount 1 (all wet) and adds it back as a return. */
#define RV_SIZE 16384u                                   /* samples (a power of two) */
#define RV_MASK (RV_SIZE - 1u)

/* the delay lines: their lengths, and their bases in the buffer (each after the last, plus one, as FxEngine) */
enum { RV_AP1, RV_AP2, RV_AP3, RV_AP4, RV_DAP1A, RV_DAP1B, RV_DEL1, RV_DAP2A, RV_DAP2B, RV_DEL2, RV_N };
static const int32_t RV_LEN[RV_N] = {113, 162, 241, 399, 1653, 2038, 3411, 1913, 1663, 4782};
static const int32_t RV_BASE[RV_N] = {0, 114, 277, 519, 919, 2573, 4612, 8024, 9938, 11602};
_Static_assert(11602 + 4782 <= (int)RV_SIZE, "the reverb's lines fit its buffer");

typedef struct {
    int16_t *buf;
    int32_t wp;                                          /* the write pointer, counting down */
    float amount, input_gain, reverb_time, diffusion, lp;
    float lp_decay_1, lp_decay_2;
    float lfo_ph[2], lfo_inc[2], lfo_val[2];
    /* one sample's context (FxEngine::Context) */
    float acc, prev;
} rv_t;

static inline float rv_dec(int16_t v) { return (float)v * (1.0f / 4096.0f); }
static inline int16_t rv_enc(float x)
{
    int32_t v = (int32_t)(x * 4096.0f);
    return (int16_t)(v < -32768 ? -32768 : v > 32767 ? 32767 : v);
}
static inline int32_t rv_at(const rv_t *R, int line, int32_t offset)   /* offset -1: the line's tail */
{
    return (R->wp + RV_BASE[line] + (offset == -1 ? RV_LEN[line] - 1 : offset)) & (int32_t)RV_MASK;
}
static inline void rv_read(rv_t *R, int line, int32_t offset, float scale)
{
    float r = rv_dec(R->buf[rv_at(R, line, offset)]);
    R->prev = r;
    R->acc += r * scale;
}
static inline void rv_write(rv_t *R, int line, int32_t offset, float scale)
{
    R->buf[rv_at(R, line, offset)] = rv_enc(R->acc);
    R->acc *= scale;
}
static inline void rv_write_ap(rv_t *R, int line, float scale)
{
    rv_write(R, line, 0, scale);
    R->acc += R->prev;
}
static inline void rv_interp(rv_t *R, int line, float offset, int lfo, float amplitude, float scale)
{
    int32_t i;
    float f, a, b, x;
    offset += amplitude * R->lfo_val[lfo];
    i = (int32_t)offset;
    f = offset - (float)i;
    a = rv_dec(R->buf[(R->wp + i + RV_BASE[line]) & (int32_t)RV_MASK]);
    b = rv_dec(R->buf[(R->wp + i + RV_BASE[line] + 1) & (int32_t)RV_MASK]);
    x = a + (b - a) * f;
    R->prev = x;
    R->acc += x * scale;
}
static inline void rv_lp(rv_t *R, float *state, float k)
{
    *state += k * (R->acc - *state);
    R->acc = *state;
}

static void rv_init(rv_t *R, int16_t *buf)
{
    uint32_t i;
    R->buf = buf;
    for (i = 0; i < RV_SIZE; i++)
        buf[i] = 0;
    R->wp = 0;
    R->lp = 0.7f;
    R->diffusion = 0.625f;
    R->amount = 0.0f;
    R->input_gain = 0.2f;
    R->reverb_time = 0.5f;
    R->lp_decay_1 = R->lp_decay_2 = 0.0f;
    R->lfo_ph[0] = R->lfo_ph[1] = 0.0f;
    R->lfo_inc[0] = 6.2831853f * 0.5f / 44100.0f * 32.0f;   /* 0.5 Hz and 0.3 Hz, a step every 32 samples */
    R->lfo_inc[1] = 6.2831853f * 0.3f / 44100.0f * 32.0f;
    R->lfo_val[0] = R->lfo_val[1] = 0.5f;
}

/* l, r: n samples each, +-1, processed in place (Reverb::Process) */
static void rv_process(rv_t *R, float *l, float *r, uint32_t n, float (*rv_sin)(float))
{
    const float kap = R->diffusion, klp = R->lp, krt = R->reverb_time, amount = R->amount, gain = R->input_gain;
    float lp_1 = R->lp_decay_1, lp_2 = R->lp_decay_2;
    uint32_t s;
    for (s = 0; s < n; s++) {
        float wet, apout;
        if (--R->wp < 0)                                 /* engine_.Start */
            R->wp += (int32_t)RV_SIZE;
        if ((R->wp & 31) == 0) {
            int k;
            for (k = 0; k < 2; k++) {
                R->lfo_ph[k] += R->lfo_inc[k];
                if (R->lfo_ph[k] > 6.2831853f)
                    R->lfo_ph[k] -= 6.2831853f;
                R->lfo_val[k] = 0.5f + 0.5f * rv_sin(R->lfo_ph[k] + 1.5707963f);   /* a cosine, 0..1 */
            }
        }
        R->acc = 0.0f;
        R->prev = 0.0f;

        /* smear AP1 inside the loop */
        rv_interp(R, RV_AP1, 10.0f, 0, 60.0f, 1.0f);
        rv_write(R, RV_AP1, 100, 0.0f);

        R->acc += (l[s] + r[s]) * gain;

        /* diffuse through 4 allpasses */
        rv_read(R, RV_AP1, -1, kap);
        rv_write_ap(R, RV_AP1, -kap);
        rv_read(R, RV_AP2, -1, kap);
        rv_write_ap(R, RV_AP2, -kap);
        rv_read(R, RV_AP3, -1, kap);
        rv_write_ap(R, RV_AP3, -kap);
        rv_read(R, RV_AP4, -1, kap);
        rv_write_ap(R, RV_AP4, -kap);
        apout = R->acc;

        /* main reverb loop */
        R->acc = apout;
        rv_interp(R, RV_DEL2, 4680.0f, 1, 100.0f, krt);
        rv_lp(R, &lp_1, klp);
        rv_read(R, RV_DAP1A, -1, -kap);
        rv_write_ap(R, RV_DAP1A, kap);
        rv_read(R, RV_DAP1B, -1, kap);
        rv_write_ap(R, RV_DAP1B, -kap);
        rv_write(R, RV_DEL1, 0, 2.0f);
        wet = R->acc;
        R->acc = 0.0f;
        l[s] += (wet - l[s]) * amount;

        R->acc = apout;
        rv_read(R, RV_DEL1, -1, krt);
        rv_lp(R, &lp_2, klp);
        rv_read(R, RV_DAP2A, -1, kap);
        rv_write_ap(R, RV_DAP2A, -kap);
        rv_read(R, RV_DAP2B, -1, -kap);
        rv_write_ap(R, RV_DAP2B, kap);
        rv_write(R, RV_DEL2, 0, 2.0f);
        wet = R->acc;
        R->acc = 0.0f;
        r[s] += (wet - r[s]) * amount;
    }
    R->lp_decay_1 = lp_1;
    R->lp_decay_2 = lp_2;
}
