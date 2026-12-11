/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 flutter contributors */
/* Small helpers shared by the engine's units: no libm, single-precision floats, 32-bit integers. */
#pragma once
#include <stdint.h>

static inline uint32_t tp_rand(uint32_t *s)    /* xorshift32 */
{
    uint32_t x = *s;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    return *s = x;
}
static inline float tp_noise(uint32_t *s) { return (float)(int32_t)tp_rand(s) * (1.0f / 2147483648.0f); }   /* -1..1 */
static inline float tp_uni(uint32_t *s) { return (float)(tp_rand(s) >> 8) * (1.0f / 16777216.0f); }        /* 0..1 */
static inline float tp_abs(float x) { return x < 0.0f ? -x : x; }
static inline float tp_clampf(float x, float lo, float hi) { return x < lo ? lo : x > hi ? hi : x; }

/* sin(2 pi t), t in turns; max error ~0.001 */
static inline float tp_sin(float t)
{
    float x, y;
    t -= (float)(int32_t)t;
    if (t < 0.0f)
        t += 1.0f;
    if (t >= 0.5f)
        t -= 1.0f;
    x = 2.0f * t;                               /* sin(pi x), x in [-1, 1) */
    y = 4.0f * x * (1.0f - tp_abs(x));
    return 0.225f * (y * tp_abs(y) - y) + y;
}

/* 2 to the x, x in -30 .. 30 (clamped); error ~0.02 %. Per block only */
static inline float tp_exp2(float x)
{
    union {
        float f;
        uint32_t u;
    } v;
    int32_t i;
    float f;
    x = tp_clampf(x, -30.0f, 30.0f);
    i = (int32_t)x;
    if ((float)i > x)
        i--;                                    /* the floor */
    f = x - (float)i;
    v.f = 1.0f + f * (0.6960656f + f * (0.2244635f + f * 0.0790209f));   /* 2^f, f in [0, 1) */
    v.u += (uint32_t)i << 23;                   /* times 2^i, in the exponent */
    return v.f;
}

/* tanh-like soft clip (close to tanh to 3, then 1) */
static inline float tp_soft(float x)
{
    if (x > 3.0f)
        return 1.0f;
    if (x < -3.0f)
        return -1.0f;
    return x * (27.0f + x * x) / (27.0f + 9.0f * x * x);
}

static inline float tp_sqrt(float x)            /* per block only: Newton's */
{
    float r = x > 1.0f ? x : 1.0f;
    int i;
    if (x <= 0.0f)
        return 0.0f;
    for (i = 0; i < 8; i++)
        r = 0.5f * (r + x / r);
    return r;
}
