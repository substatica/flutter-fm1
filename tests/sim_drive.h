/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 flutter contributors */
/* A simulated drive for the PC tests and the render tool: sectors in memory, a transfer taking the drive's command
 * overhead plus its bytes at its throughput, and now and then a write that stalls (a USB stick's flash management).
 * The test moves the clock (sim_advance); tp_stream's poll sees a transfer done once the clock has passed its end.
 * Not part of the firmware. */
#pragma once
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "tape.h"

typedef struct {
    uint8_t *mem;
    uint32_t sectors;
    double now, busy_until;                    /* seconds */
    double bps;                                /* bytes a second while moving data */
    double overhead;                           /* seconds a command costs besides its bytes */
    double stall_p, stall_s;                   /* a write's chance of stalling, and for how long */
    int pending, write, fail;                  /* fail: the next transfers fail (a drive pulled) */
    uint32_t lba, n, rng;
    void *buf;
    uint32_t reads, writes, stalls;
    double busy_time;                          /* seconds spent on transfers */
} sim_drive_t;

static void sim_init(sim_drive_t *s, uint32_t sectors, double bps, double overhead)
{
    memset(s, 0, sizeof *s);
    s->mem = calloc(sectors, TP_SECTOR);
    s->sectors = sectors;
    s->bps = bps;
    s->overhead = overhead;
    s->rng = 12345u;
}

static void sim_free(sim_drive_t *s) { free(s->mem); }

static int sim_start(void *ctx, int write, uint32_t lba, uint32_t n, void *buf)
{
    sim_drive_t *s = ctx;
    double t;
    if (s->pending || lba + n > s->sectors)
        return -1;
    s->pending = 1;
    s->write = write;
    s->lba = lba;
    s->n = n;
    s->buf = buf;
    t = s->overhead + (double)n * TP_SECTOR / s->bps;
    if (write && s->stall_p > 0.0) {
        s->rng = s->rng * 1664525u + 1013904223u;
        if ((double)(s->rng >> 8) / 16777216.0 < s->stall_p) {
            t += s->stall_s;
            s->stalls++;
        }
    }
    s->busy_time += t;
    s->busy_until = s->now + t;
    return 0;
}

static int sim_poll(void *ctx)
{
    sim_drive_t *s = ctx;
    if (!s->pending)
        return -1;
    if (s->now < s->busy_until)
        return 0;
    s->pending = 0;
    if (s->fail)
        return -1;
    if (s->write) {
        memcpy(s->mem + (size_t)s->lba * TP_SECTOR, s->buf, (size_t)s->n * TP_SECTOR);
        s->writes++;
    } else {
        memcpy(s->buf, s->mem + (size_t)s->lba * TP_SECTOR, (size_t)s->n * TP_SECTOR);
        s->reads++;
    }
    return 1;
}

static int16_t *sim_samples(sim_drive_t *s, uint32_t lba) { return (int16_t *)(s->mem + (size_t)lba * TP_SECTOR); }

/* the main loop, every 0.25 ms of the clock, for dt seconds */
static void sim_advance(sim_drive_t *s, tp_engine_t *e, const tp_io_t *io, double dt)
{
    double end = s->now + dt;
    while (s->now < end) {
        tp_stream(e, io);
        s->now += 0.00025;
    }
}

/* the main loop until every head's pages are in and nothing is being moved */
static void sim_settle(sim_drive_t *s, tp_engine_t *e, const tp_io_t *io)
{
    int idle = 0, guard = 0;
    while (idle < 4 && guard++ < 1000000) {
        idle = tp_stream(e, io) ? 0 : idle + 1;
        s->now += 0.00025;
    }
}
