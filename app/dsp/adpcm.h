/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 flutter contributors */
/* IMA ADPCM pages, as tools/make_loops.py writes them for a flash build's built-in loops: each page is TP_PAGE
 * (2048) samples, a 4-byte header (the decoder's state at the page's start: predictor, int16 little-endian, then
 * the step index) and 1024 bytes of 4-bit codes, the low nibble first. Every page decodes on its own, so the
 * streamer can take any page in any order. 32-bit integers only. */
#pragma once
#include <stdint.h>

#define ADPCM_PAGE_SAMPLES 2048u
#define ADPCM_PAGE_BYTES (4u + ADPCM_PAGE_SAMPLES / 2u)

static const int16_t ADPCM_STEP[89] = {
    7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31, 34, 37, 41, 45, 50, 55, 60, 66, 73, 80, 88, 97,
    107, 118, 130, 143, 157, 173, 190, 209, 230, 253, 279, 307, 337, 371, 408, 449, 494, 544, 598, 658, 724, 796,
    876, 963, 1060, 1166, 1282, 1411, 1552, 1707, 1878, 2066, 2272, 2499, 2749, 3024, 3327, 3660, 4026, 4428, 4871,
    5358, 5894, 6484, 7132, 7845, 8630, 9493, 10442, 11487, 12635, 13899, 15289, 16818, 18500, 20350, 22385,
    24623, 27086, 29794, 32767};
static const int8_t ADPCM_INDEX[16] = {-1, -1, -1, -1, 2, 4, 6, 8, -1, -1, -1, -1, 2, 4, 6, 8};

/* one code (4 bits) on from the decoder's state (*pred, *idx): the next sample */
static inline int32_t adpcm_next(int32_t *pred, int32_t *idx, uint32_t code)
{
    int32_t step = ADPCM_STEP[*idx], diff = step >> 3, p = *pred, i = *idx + ADPCM_INDEX[code];
    if (code & 4u)
        diff += step;
    if (code & 2u)
        diff += step >> 1;
    if (code & 1u)
        diff += step >> 2;
    p += code & 8u ? -diff : diff;
    *pred = p = p > 32767 ? 32767 : p < -32768 ? -32768 : p;
    *idx = i < 0 ? 0 : i > 88 ? 88 : i;
    return p;
}

/* a page's header: the decoder's state at its start; 0, or -1 for a header no encoder writes */
static inline int adpcm_head(const uint8_t *src, int32_t *pred, int32_t *idx)
{
    *pred = (int16_t)(uint16_t)(src[0] | (uint32_t)src[1] << 8);
    *idx = src[2];
    return *idx > 88 || src[3] != 0 ? -1 : 0;
}

/* one page, src ADPCM_PAGE_BYTES -> dst ADPCM_PAGE_SAMPLES: 0, or -1 for a header no encoder writes */
static int adpcm_page(const uint8_t *src, int16_t *dst)
{
    int32_t pred, idx;
    uint32_t i;
    if (adpcm_head(src, &pred, &idx))
        return -1;
    src += 4;
    for (i = 0; i < ADPCM_PAGE_SAMPLES / 2u; i++) {
        uint32_t b = src[i];
        *dst++ = (int16_t)adpcm_next(&pred, &idx, b & 15u);
        *dst++ = (int16_t)adpcm_next(&pred, &idx, b >> 4);
    }
    return 0;
}
