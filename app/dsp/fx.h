/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 flutter contributors */
/* The send effects after the decks (docs/DESIGN.md §4.6): each deck sends to them (tp_params_t.echo, .verb,
 * .chorus, .flange) and their returns are added to the mix. All four return only what they add (no dry signal): the
 * tape's own sound is in the mix already.
 *   ECHO    a tape echo after the multi-head machines (the Space Echo's head selector): one tape loop, a record
 *           head and three playback heads at 1/3, 2/3 and all of TIME. The tape runs at half the output's rate (twice
 *           the time in the same RAM, and darker, as an echo tape is); it wobbles (its own wow and flutter), TIME glides
 *           so turning it bends the repeats' pitch, and the loop saturates and loses top end each time round. FDBK
 *           past ~0.9 runs away into the howl, held by the saturation.
 *   REVERB  Mutable Instruments Clouds' reverb (MIT, reverb.c, as murmur ported it), all wet, on its own send. The
 *           echoes can go on into it (echo_verb).
 *   CHORUS  tape double-tracking: the send played back twice, ~7 .. 19 ms late, each copy's delay swaying (a slow
 *           wave with a slower one under it, so it doesn't sound like a machine), left and right in opposite phase.
 *   FLANGER tape flanging, as two machines run with a thumb on one reel: the send ~0.25 .. 8 ms late, swept slowly,
 *           with feedback. Mixed with the tape's own sound it makes the swept comb.
 * Single instance (the firmware has one). Audio interrupt: fx_process; main loop: the rest. */
#pragma once
#include <stdint.h>

typedef struct {
    float echo_time;                            /* seconds from the record head to the third playback head */
    float echo_fdbk;                            /* 0 .. 1: the repeats going round (0.9 .. 1: runs away) */
    float echo_tone;                            /* 0 .. 1: the loop's low-pass, dark (700 Hz) .. open (9 kHz) */
    float echo_wobble;                          /* 0 .. 1: the echo tape's wow and flutter */
    float echo_drive;                           /* 0 .. 1: saturation in the loop */
    float echo_level;                           /* 0 .. 1: the echoes' return to the mix */
    float echo_verb;                            /* 0 .. 1: the echoes sent on into the reverb */
    uint8_t echo_heads;                         /* the heads that sound and feed back: bit 0 head 1 (1/3 of TIME),
                                                 * bit 1 head 2 (2/3), bit 2 head 3 (all of it); 0 = head 3 */
    float verb_level;                           /* 0 .. 1: the reverb's return */
    float verb_decay;                           /* 0 .. 1: Clouds' reverb time 0.35 .. 0.98 */
    float verb_damp;                            /* 0 .. 1: its loop's low-pass, open .. dark */
    float chorus_rate;                          /* 0 .. 1: its sway, 0.15 .. 3 Hz */
    float chorus_depth;                         /* 0 .. 1: how far the delay sways, 0.3 .. 6 ms either side */
    float chorus_level;                         /* 0 .. 1: its return */
    float flange_rate;                          /* 0 .. 1: the sweep, 0.03 .. 1.5 Hz */
    float flange_depth;                         /* 0 .. 1: how far it sweeps, to 0.75 .. 8 ms */
    float flange_fdbk;                          /* 0 .. 1: the feedback, sharper (to 0.85) */
    float flange_level;                         /* 0 .. 1: its return */
} fx_params_t;

void fx_defaults(fx_params_t *p);
/* the buffers, the caller's (the pool): the echo's line, 1 << echo_log2 int16 at half rate (15: 64 KiB, 1.49 s);
 * the reverb's FX_VERB_LEN int16 (32 KiB). Either may be 0 (that effect off) */
#define FX_VERB_LEN 16384u
void fx_init(int16_t *echo_buf, uint32_t echo_log2, int16_t *verb_buf, float out_rate);
float fx_echo_max(void);                        /* the longest echo_time the line holds, in seconds */
/* the chorus's and the flanger's lines are their own (fx.c, FX_CHORUS_LEN and FX_FLANGE_LEN int16) */
#define FX_CHORUS_LEN 1024u                     /* 23 ms at 44.1 kHz */
#define FX_FLANGE_LEN 512u                      /* 11.6 ms */
/* audio interrupt: the send buses (24-bit, mono; verb_in gets the echoes added; any may be 0) and the mix the
 * returns are added to; n at most 256 */
void fx_process(const fx_params_t *p, const float *echo_in, float *verb_in, const float *chorus_in,
                const float *flange_in, float *l, float *r, uint32_t n);
