/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 flutter contributors */
/* render: the tape engine (app/dsp, the firmware's code) over a WAV file on a PC, to hear it.
 *
 *   render IN.wav OUT.wav [name=value ...]
 *
 * The input is recorded onto a tape (the engine's own record head, so tape_rate's lower tape speeds decimate as
 * the FM-1 will), optionally worn by `worn` passes of WEAR, then played for `seconds` by `loops` decks, each a loop of
 * the tape at a different length (Eno's loops drifting apart), and the send effects.
 *
 * Deck (all of them): speed motor level wow flutter sat age drops filter fade echo verb chorus flange (tape.h)
 * Tape: tape_rate (44100 15 ips, 22050 7.5 ips, 11025 3.75 ips), worn (passes printed with WEAR), wear (its amount),
 *       loops (1..4 decks), loop (seconds: the first deck's loop length; 0 the whole input)
 * FX:   echo_time echo_fdbk echo_tone echo_wobble echo_drive echo_level echo_verb echo_heads (1..7)
 *       verb_level verb_decay verb_damp chorus_rate chorus_depth chorus_level flange_rate flange_depth
 *       flange_fdbk flange_level (fx.h)
 * Time: seconds (of output), stop_at (seconds: the tape stops, over `motor`)
 * The input should be 44.1 kHz; other rates are taken as if they were. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "tape.h"
#include "sim_drive.h"
#include "wav.h"

#define RATE 44100.0f
#define BLOCK 256u

static tp_page_t pages[TP_DECKS * TP_SLOTS];
static int16_t echo_buf[1u << 15], verb_buf[FX_VERB_LEN];
static tp_engine_t E;
static sim_drive_t D;
static tp_io_t IO = {sim_start, sim_poll, &D};

static void step(const int32_t *in, int32_t *out, uint32_t n)
{
    tp_render(&E, in, out, n);
    sim_advance(&D, &E, &IO, (double)n / RATE);
}

int main(int argc, char **argv)
{
    tp_params_t p;
    wav_t w;
    tp_tape_t tape;
    int32_t *out, blk[2u * BLOCK];
    uint32_t i, k, tape_rate = 44100, loops = 1, worn = 0, len, frames, stop_at = 0xFFFFFFFFu, verbose = 0,
             seen[TP_DECKS] = {0};
    float seconds = 20.0f, loop_s = 0.0f, wear = 0.6f;
    if (argc < 3) {
        fprintf(stderr, "usage: render IN.wav OUT.wav [name=value ...]\n");
        return 2;
    }
    tp_init(&E, pages, RATE);
    fx_defaults(&E.fx);
    tp_defaults(&p);
    p.play = 1;
    for (i = 3; i < (uint32_t)argc; i++) {
        char *eq = strchr(argv[i], '=');
        float v;
        if (!eq) {
            fprintf(stderr, "render: %s is not name=value\n", argv[i]);
            return 2;
        }
        *eq = 0;
        v = (float)atof(eq + 1);
#define P(name, field) else if (!strcmp(argv[i], name)) field = v
        if (0) {
        }
        P("speed", p.speed); P("motor", p.motor); P("level", p.level); P("wow", p.wow); P("flutter", p.flutter);
        P("sat", p.sat); P("age", p.age); P("drops", p.drops); P("filter", p.filter); P("fade", p.fade); P("echo", p.echo);
        P("verb", p.verb); P("chorus", p.chorus); P("flange", p.flange); P("wear", wear); P("seconds", seconds);
        P("loop", loop_s);
        P("echo_time", E.fx.echo_time); P("echo_fdbk", E.fx.echo_fdbk); P("echo_tone", E.fx.echo_tone);
        P("echo_wobble", E.fx.echo_wobble); P("echo_drive", E.fx.echo_drive); P("echo_level", E.fx.echo_level);
        P("echo_verb", E.fx.echo_verb); P("verb_level", E.fx.verb_level); P("verb_decay", E.fx.verb_decay);
        P("verb_damp", E.fx.verb_damp);
        P("chorus_rate", E.fx.chorus_rate); P("chorus_depth", E.fx.chorus_depth);
        P("chorus_level", E.fx.chorus_level); P("flange_rate", E.fx.flange_rate);
        P("flange_depth", E.fx.flange_depth); P("flange_fdbk", E.fx.flange_fdbk);
        P("flange_level", E.fx.flange_level);
        else if (!strcmp(argv[i], "echo_heads")) E.fx.echo_heads = (uint8_t)v;
        else if (!strcmp(argv[i], "tape_rate")) tape_rate = (uint32_t)v;
        else if (!strcmp(argv[i], "loops")) loops = v < 1 ? 1u : v > 4 ? 4u : (uint32_t)v;
        else if (!strcmp(argv[i], "worn")) worn = (uint32_t)v;
        else if (!strcmp(argv[i], "stop_at")) stop_at = (uint32_t)(v * RATE);
        else if (!strcmp(argv[i], "verbose")) verbose = (uint32_t)v;
        else {
            fprintf(stderr, "render: no parameter %s\n", argv[i]);
            return 2;
        }
#undef P
    }
    if (wav_read(argv[1], &w))
        return 1;
    /* thread the input onto a tape: the record head at speed 1, at the tape's rate */
    len = (uint32_t)((double)w.frames * tape_rate / RATE) + TP_PAGE;
    sim_init(&D, 2048u + len / 256u + 64u, 1e6, 0.0005);
    tape.lba = 1024;
    tape.len = len;
    tape.rate = tape_rate;
    tape.writable = 1;
    {
        fx_params_t keep = E.fx;                /* (the FX's settings above, kept over their buffers' set-up) */
        tp_fx_init(&E, echo_buf, 15, verb_buf);
        E.fx = keep;
    }
    tp_load(&E, 0, &tape, 0);
    tp_defaults(&E.deck[0].p);
    E.deck[0].p.motor = 0.0f;
    E.deck[0].p.play = E.deck[0].p.rec_on = 1;
    E.deck[0].p.pre = 0.0f;
    E.deck[0].p.level = 0.0f;
    sim_settle(&D, &E, &IO);
    for (i = 0; i < w.frames; i += BLOCK) {
        uint32_t m = w.frames - i > BLOCK ? BLOCK : w.frames - i;
        step(w.lr + 2u * i, blk, m);
    }
    E.deck[0].p.rec_on = 0;
    step(0, blk, BLOCK);
    if (worn) {                                 /* the loop worn: passes printed with WEAR, nothing new on */
        tp_seek(&E, 0, 0);
        E.deck[0].p.rec_on = 1;
        E.deck[0].p.pre = 1.0f;
        E.deck[0].p.rec = 0.0f;
        E.deck[0].p.wear = wear;
        for (k = 0; k < worn; k++)
            for (i = 0; i < len; i += BLOCK)
                step(0, blk, BLOCK);
        E.deck[0].p.rec_on = 0;
        step(0, blk, BLOCK);
    }
    tp_sync(&E, 1);
    while (tp_dirty(&E) || E.busy) {
        tp_stream(&E, &IO);
        D.now += 0.00025;
    }
    tp_sync(&E, 0);
    /* play: `loops` decks round loops of different lengths, panned apart */
    tape.writable = 0;
    for (k = 0; k < loops; k++) {
        static const float ratio[4] = {1.0f, 0.8371f, 0.7129f, 0.6247f}, pan[4] = {0.5f, 0.2f, 0.8f, 0.35f};
        uint32_t l = loop_s > 0.0f ? (uint32_t)(loop_s * (float)tape_rate) : len - TP_PAGE;
        tp_load(&E, k, &tape, 0);
        E.deck[k].p = p;
        E.deck[k].p.loop_end = (uint32_t)((float)(l < len ? l : len) * ratio[k]);
        E.deck[k].p.pan = loops > 1 ? pan[k] : p.pan;
        E.deck[k].p.level = p.level / (loops > 1 ? 1.4f : 1.0f);
    }
    sim_settle(&D, &E, &IO);
    frames = (uint32_t)(seconds * RATE);
    out = malloc(sizeof(int32_t) * 2u * frames);
    for (i = 0; i < frames; i += BLOCK) {
        uint32_t m = frames - i > BLOCK ? BLOCK : frames - i;
        if (i >= stop_at)
            for (k = 0; k < loops; k++)
                E.deck[k].p.play = 0;
        step(0, out + 2u * i, m);
        for (k = 0; verbose && k < loops; k++)
            if (E.deck[k].underruns != seen[k]) {
                seen[k] = E.deck[k].underruns;
                printf("  dropout: deck %u at %.3f s, head %d, speed %.3f\n", k + 1u, i / RATE, E.deck[k].pos,
                       E.deck[k].speed);
            }
    }
    for (k = 0, i = 0; k < loops; k++)
        i += E.deck[k].underruns;
    if (wav_write(argv[2], out, frames, (uint32_t)RATE))
        return 1;
    printf("render: %u frames in, %.1f s out, tape at %u Hz, %u deck(s), %u dropouts\n", w.frames, seconds, tape_rate,
           loops, i);
    free(out);
    free(w.lr);
    sim_free(&D);
    return 0;
}
