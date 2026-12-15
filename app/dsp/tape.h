/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 flutter contributors */
/* The tape engine: four decks, each a tape loop played from (and recorded onto) a tape file on the USB drive
 * through a small page cache in RAM. Portable C with no hardware access: the firmware and the PC tests run the same
 * code (docs/DESIGN.md §4).
 *
 * Who calls what:
 *   tp_render (audio interrupt)   reads the heads' samples from the cache's pages and writes what they record into
 *                                 them. A page that is not in the cache is a dropout (silence, counted).
 *   tp_stream (main loop)         moves pages between the drive and the cache, one transfer at a time and never
 *                                 waiting: the pages the heads will reach soonest are read first, and the pages
 *                                 they recorded on are written back once the heads have left them.
 *   everything else (main loop)   tp_load, tp_change, tp_seek, tp_rewind, the parameters (tp_deck_t.p), the lock
 *                                 (tp_engine_t.lock, tp_lock), tp_sync.
 *
 * A tape is a run of contiguous sectors on the drive (a tape file's samples: docs/DESIGN.md §3), mono int16 at the
 * rate it was recorded at. The cache is keyed by sector, so a page left dirty by a tape that was unloaded is still
 * written back to the right place. */
#pragma once
#include <stdint.h>
#include "fx.h"

#define TP_DECKS 4u
#define TP_PAGE_LOG2 11u
#define TP_PAGE (1u << TP_PAGE_LOG2)            /* samples in a page: 2048 = 4 KiB */
#define TP_PAGE_MASK (TP_PAGE - 1u)
#define TP_SECTOR 512u
#define TP_PAGE_SECTORS (TP_PAGE * 2u / TP_SECTOR)   /* 8 */
#ifndef TP_SLOTS
#define TP_SLOTS 12u                            /* pages each deck keeps: 48 KiB a deck, 192 KiB for four */
#endif
#define TP_BLOCK_MAX 256u                       /* frames tp_render works in at a time */
#define TP_MAX_SPEED 4.0f
#define TP_MIN_LOOP 64u                         /* samples */
#define TP_NONE 0xFFFFFFFFu

/* a page slot's state (tp_cache_t.st) */
enum { TP_EMPTY, TP_LOADING, TP_CLEAN, TP_DIRTY, TP_FLUSHING };
/* when a tape change (tp_change) happens: none waiting, at once, as the head comes round its loop; BUSY: tp_change is
 * writing it (the render neither changes nor takes the loop's new ends) */
enum { TP_CHANGE_NONE, TP_CHANGE_NOW, TP_CHANGE_LOOP, TP_CHANGE_BUSY };

typedef struct {
    int16_t s[TP_PAGE];
} tp_page_t;

/* where a tape is on the drive. The sectors [lba, lba + pages * TP_PAGE_SECTORS) must all belong to the tape's file,
 * the last page's padding included (tape files are made a whole number of pages long) */
typedef struct {
    uint32_t lba;                               /* the sector holding sample 0 */
    uint32_t len;                               /* samples */
    uint32_t rate;                              /* samples a second, as recorded */
    uint8_t writable;                           /* 0: the record head never writes (a tape from the library) */
} tp_tape_t;

/* a deck's settings: the main loop writes them at any time, the render reads them each block */
typedef struct {
    float speed;                                /* the motor's set speed, -4 .. 4: 1 as recorded, < 0 backwards */
    float ratio;                                /* while the lock is on (tp_lock_t): the deck's speed as a share of the
                                                 * lock's (its own set speed as it was locked) */
    float motor;                                /* seconds to reach a new speed (0: at once). Stop and start glide */
    float level;                                /* 0 .. 1; the gain is level squared */
    float pan;                                  /* 0 left .. 0.5 centre (both sides at full) .. 1 right */
    float pre;                                  /* while recording: what stays of the tape (the erase head), 0 .. 1 */
    float rec;                                  /* while recording: how much of the input goes on, 0 .. 1 */
    float wow;                                  /* slow pitch drift, 0 .. 1 (up to +-1.2 %) */
    float flutter;                              /* fast pitch wobble, 0 .. 1 (up to +-0.3 %) */
    float sat;                                  /* tape saturation on playback, 0 .. 1 */
    float age;                                  /* playback dulled (high end lost) with hiss, 0 .. 1 */
    float drops;                                /* playback dropouts and motor snags, 0 .. 1 */
    float filter;                               /* -1 .. 1: below 0 a low-pass closing (20 kHz .. 120 Hz), above 0 a
                                                 * high-pass opening (20 Hz .. 6 kHz), 0 none. After the character,
                                                 * before the level and the sends */
    float wear;                                 /* while recording: each pass printed duller, noisier, flaking */
    float echo, verb;                           /* sends to the tape echo and the reverb (after the level), 0 .. 1 */
    float chorus, flange;                       /* sends to the chorus and the flanger (after the level), 0 .. 1 */
    float fade;                                 /* seconds: crossfade at the loop point (0: seamless; at most 46 ms) */
    uint32_t loop_start, loop_end;              /* samples; loop_end 0 (or past the tape): the tape's end */
    uint8_t play;                               /* the motor runs (stopped: it glides to a halt over `motor`) */
    uint8_t rec_on;                             /* the record head is down */
} tp_params_t;

/* the lock (tp_engine_t.lock; docs/DESIGN.md §4.2): every deck on one transport, as one tape machine. The main loop
 * writes it at any time; the render reads it each block. Each deck runs at its ratio (tp_params_t.ratio) of the
 * transport's speed, one motor gliding them all, so their speeds keep their proportions; and each has a place the
 * lock holds for it, moved by the transport, its head (with its wow, flutter and snags) pulled back to it within a
 * fraction of a second, so their places keep theirs. A deck whose motor is not at its share as the lock comes on
 * (paused, or gliding) glides to it on its own and joins there. Off, each deck's own motor goes on from its speed */
typedef struct {
    uint8_t on;
    uint8_t play;                               /* the transport runs (stopped: it glides to a halt over `motor`) */
    float speed;                                /* its set speed, -4 .. 4: 1 as locked, < 0 backwards */
    float motor;                                /* seconds to change its speed by 1 (0: at once) */
} tp_lock_t;

/* a deck's pages: the render owns a slot in CLEAN, DIRTY or FLUSHING (it reads them, and marks one it writes DIRTY, or
 * `again` while it is being written back); tp_stream owns EMPTY and LOADING */
typedef struct {
    tp_page_t *page;                            /* TP_SLOTS pages */
    volatile uint32_t lba[TP_SLOTS];            /* the drive sector the slot holds (or is loading) */
    volatile uint8_t st[TP_SLOTS];
    volatile uint8_t again[TP_SLOTS];           /* written while FLUSHING: dirty again */
} tp_cache_t;

typedef struct {
    tp_params_t p;
    tp_tape_t tape;
    tp_cache_t c;
    volatile uint8_t loaded;                    /* a tape is on (tp_load) */
    volatile int32_t seek;                      /* -1, or where the head goes once the pages there are in (tp_seek);
                                                 * -2 its loop's start, with the others (tp_rewind) */
    uint32_t seek_wait;                         /* frames the seek has waited for them */
    /* a tape change (tp_change): the tape the head goes onto, when (TP_CHANGE_*: the render clears it as it changes),
     * the frames it has waited for the pages; and the loop the head runs round meanwhile (the render's copy of
     * p.loop_start and loop_end, taken while no change waits: the main loop sets the new tape's straight away) */
    tp_tape_t next;
    volatile uint8_t next_on;
    uint32_t next_wait;
    uint32_t rs, re;
    /* the head: a sample of the tape and a fraction (16 bits) */
    volatile int32_t pos;
    uint32_t frac;
    float speed;                                /* the motor's speed now (the set speed reached over `motor`) */
    float move_g;                               /* the playback's gain from the tape's motion, the last block's */
    float g_last[6];                            /* the last block's gains: left, right, then the sends (echo, reverb,
                                                 * chorus, flanger): each block glides from them */
    uint8_t g_fresh;                            /* tp_load: the first block takes its gains at once */
    int32_t inc_last;                           /* the last block's step, Q16.16 */
    int8_t dir;                                 /* the direction it last moved: 1 or -1 */
    /* the splice's crossfade: the head that carries on past the loop point, fading out (on the tape it was on: across
     * a change, the old one) */
    tp_tape_t tail_tape;
    int32_t tail_pos;
    uint32_t tail_frac, tail_left, tail_n, fade_len;   /* (tail_n: its fade's length, frames) */
    /* the record head, two samples behind the play head */
    int32_t w_idx;
    float w_acc, w_last, w_lp;
    uint32_t w_n;
    uint8_t w_fresh;
    /* character */
    float mod_last;                             /* wow + flutter + snag, the last block's */
    float wow_ph, wow_drift, wow_target, fl_ph, fl2_ph;
    uint32_t wow_next;                          /* frames until the drift picks a new target */
    float lp1, lp2;                             /* playback's dulling */
    float drop_env, drop_gain, snag;
    float flt, flt_s1, flt_s2, flt_w;           /* the filter: its setting now (gliding to p->filter), its state, the
                                                 * last block's share of it in the sound (near 0 the rest is dry) */
    uint32_t drop_left, snag_left;
    float flake_env, flake_gain;
    uint32_t flake_left;
    uint32_t rng;
    /* the page lookups' memory within a render: two pages, by their first sector */
    uint32_t h_lba[2];
    uint8_t h_slot[2];
    /* the lock's: the deck held by it (its speed the transport's times its ratio), the place it holds for the head (a
     * sample and a fraction), and the loop it was in. A tape change at once on a held deck lands where that place
     * puts it, cued a moment ahead (land: the new tape's sample, for the streamer; -1 none) for its pages to come in
     * by the time the place gets there (lk_cue: tape samples to go) */
    uint8_t lk_on;
    int32_t lk_pos, lk_ls, lk_le;
    float lk_frac, lk_cue;
    volatile int32_t land;
    /* counts since tp_load (the screen's) */
    volatile uint32_t underruns;                /* blocks in which the head read a page that was not there */
    volatile uint32_t lost_writes;              /* samples recorded onto a page that was not there */
    volatile uint32_t lk_lost;                  /* times the head was too far from the lock's place: put there */
} tp_deck_t;

/* the drive, as tp_stream uses it (the firmware: the USB drive's raw sectors; the tests: a simulated drive) */
typedef struct {
    /* start moving n sectors at lba from buf (write 1) or into it (write 0): 0 started, < 0 not now */
    int (*start)(void *ctx, int write, uint32_t lba, uint32_t n, void *buf);
    /* the transfer started last: 0 still going, 1 done, < 0 failed */
    int (*poll)(void *ctx);
    void *ctx;
} tp_io_t;

typedef struct {
    tp_deck_t deck[TP_DECKS];
    float out_rate;                             /* the output's samples a second (the FM-1: ~44,117.6) */
    /* tp_stream's transfer */
    uint8_t busy, op_deck, op_slot, op_write;
    uint32_t op_lba;
    uint8_t sync;                               /* tp_sync: write back every dirty page, the heads' own too */
    /* the lock (main loop), and the render's: the transport's speed now and at the block's start, whether it was on */
    tp_lock_t lock;
    float lk_v, lk_v0;
    uint8_t lk_was;
    /* tp_rewind: waiting for every deck's pages at its loop's start (render: then all go, in one block) */
    volatile uint8_t rewind;
    uint8_t rewind_go;
    uint32_t rewind_wait;
    /* counts */
    uint32_t reads, writes, io_errors;
    /* the send effects (fx.h): their settings (main loop), on once tp_fx_init gave them buffers */
    fx_params_t fx;
    uint8_t fx_on;
    float mix[2][TP_BLOCK_MAX];
    float bus[4][TP_BLOCK_MAX];                 /* the sends: echo, reverb, chorus, flanger */
} tp_engine_t;

/* main loop */
void tp_init(tp_engine_t *e, tp_page_t *pages, float out_rate);   /* pages: TP_DECKS * TP_SLOTS of them */
void tp_defaults(tp_params_t *p);
/* the send effects' buffers (fx_init): echo_buf 1 << echo_log2 int16, verb_buf FX_VERB_LEN int16; either may be 0 */
void tp_fx_init(tp_engine_t *e, int16_t *echo_buf, uint32_t echo_log2, int16_t *verb_buf);
void tp_load(tp_engine_t *e, uint32_t deck, const tp_tape_t *t, uint32_t pos);   /* t 0: unload */
/* tape t onto a deck that is playing another, with no gap and no click: when is TP_CHANGE_NOW (once the new tape's
 * pages are in, the old one fading out as a seek's place does) or TP_CHANGE_LOOP (as the head comes round its loop:
 * the loop point's splice crosses onto the new tape, its fade the old one's tail). loop_start and loop_end are the new
 * tape's (set in p here; until the change the head keeps the loop it runs round). The head starts at the new loop's
 * start (its end, going backwards). t 0 calls a change off: then they are the playing tape's. A tp_seek waiting is
 * dropped as the tape changes. On a deck with no tape: tp_load at 0 */
void tp_change(tp_engine_t *e, uint32_t deck, const tp_tape_t *t, int when, uint32_t loop_start, uint32_t loop_end);
/* the head to pos: the streamer loads the pages there first, and the head jumps once they are in (a quarter second at
 * most), the old place fading out over the splice's fade */
void tp_seek(tp_engine_t *e, uint32_t deck, uint32_t pos);
/* REWIND ALL: every deck's head to its loop's start (its end, going backwards), all in the same block once each one's
 * pages there are in (a quarter second at most), the old places fading out; locked, their places go there too */
void tp_rewind(tp_engine_t *e);
/* the lock on or off: set tp_engine_t.lock's speed, play and motor and each deck's ratio first (this keeps them in
 * place before the render sees it on) */
void tp_lock(tp_engine_t *e, int on);
int tp_stream(tp_engine_t *e, const tp_io_t *io);   /* 1 while a transfer is under way */
void tp_sync(tp_engine_t *e, int on);           /* on: write back every dirty page; done when tp_dirty is 0 */
uint32_t tp_dirty(const tp_engine_t *e);        /* pages recorded on and not yet on the drive */

/* audio interrupt: n frames of 24-bit stereo in (the record source; may be 0) and out (written, not added) */
void tp_render(tp_engine_t *e, const int32_t *in, int32_t *out, uint32_t n);
