/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 flutter contributors */
/* The stick's library (docs/DESIGN.md §3, M2): /LOOPS's WAVs are master tapes, played where they are. sk_scan finds
 * them (the first RACK_MAX in the folder, by name), reads each one's header (wav.h) and maps where its clusters lie
 * (FatFs's fast seek), all through FatFs while nothing streams. Then the engine's drive reads a master's pages through
 * sk_start and sk_poll, never through FatFs: a page's frames are read off the stick in one piece or a few (the
 * sectors under them, into sk_stage, begun and polled: plat_drive_begin), and made into the engine's mono int16 as
 * they come (wav.h: two channels mixed, 24 bits cut to 16; past the tape's end, silence). Masters are never written.
 * The engine's drive has master r of scan g at sectors (RACK_MAX + 1 + (g % 200) * RACK_MAX + r) * FL_LBA_GAP on (past
 * the flash's loops), so a page cached from another stick, or an earlier scan, is never taken for one of these.
 * Main loop only. Part of the unity build: app.c includes it, after the rack. */
#include "fatfs/ff.h"
#include "wav.h"

#define SK_MAP 32u                              /* a master's fast-seek map, words: up to 15 pieces */
#define SK_STAGE (9u * 512u)                    /* a read's sectors: a page's 4 KiB of mono 16-bit, however they fall */

static struct {
    uint32_t n;                                 /* masters found */
    uint32_t gen;                               /* the scan's number */
    uint32_t base, csize;                       /* the volume's first data sector, sectors a cluster */
    mw_info_t w[RACK_MAX];
    uint32_t map[RACK_MAX][SK_MAP];
    char name[RACK_MAX][32];
    /* the page under way (sk_start .. sk_poll) */
    uint8_t on;                                 /* 1 a read under way */
    int8_t result;                              /* its end: 1 done, -1 failed */
    uint32_t r, at, end, k, n_s, nsec;          /* the master; its next byte, the page's end; samples made, wanted;
                                                 * the read's sectors */
    int16_t *out;
    mw_carry_t c;
    uint32_t pages, reads, errors, us_max;      /* counts; the longest page, start to end */
    uint32_t t0, f0;                            /* (the page's first frame) */
#ifdef PLAT_HOST
    uint32_t ramp_ok, ramp_bad;                 /* (the simulator's test sticks hold ramps: frame i's sample
                                                 * (i * 7) & 0x7FFF; app_expect's sk_ramp_*) */
#endif
} sk;
static uint8_t sk_stage[SK_STAGE] __attribute__((aligned(4))) PLAT_POOL;
static FIL sk_f;

static uint32_t sk_lba(uint32_t r) { return (RACK_MAX + 1u + (sk.gen % 200u) * RACK_MAX + r) * FL_LBA_GAP; }

static int sk_rd(void *ctx, uint32_t at, void *buf, uint32_t n)   /* mw_parse's reads: the file open in sk_f */
{
    UINT got = 0;
    (void)ctx;
    return f_lseek(&sk_f, (FSIZE_t)at) == FR_OK && f_read(&sk_f, buf, n, &got) == FR_OK && got == n ? 0 : -1;
}

static int sk_wav_name(const char *f)           /* a .wav (any case), not a computer's hidden companion ("._x.wav") */
{
    uint32_t n = 0;
    while (f[n])
        n++;
    return n > 4u && f[0] != '.' && f[n - 4u] == '.' && (f[n - 3u] | 32) == 'w' && (f[n - 2u] | 32) == 'a' &&
           (f[n - 1u] | 32) == 'v';
}

static void sk_label(char *d, const char *f)    /* the cassette's label: the name before " - " and ".wav", 31 at most */
{
    uint32_t i, n = 0, cut = 0;
    while (f[cut])
        cut++;
    cut -= 4u;                                  /* (".wav") */
    for (i = 0; i + 3u <= cut; i++)
        if (f[i] == ' ' && f[i + 1u] == '-' && f[i + 2u] == ' ' && i) {
            cut = i;
            break;
        }
    for (i = 0; i < cut && n < 31u; i++)
        d[n++] = f[i];
    while (n && d[n - 1u] == ' ')
        n--;
    d[n] = 0;
}

static int sk_before(const char *a, const char *b)   /* a sorts before b (case ignored) */
{
    for (;; a++, b++) {
        int x = *a >= 'a' && *a <= 'z' ? *a - 32 : *a, y = *b >= 'a' && *b <= 'z' ? *b - 32 : *b;
        if (x != y || !x)
            return x < y;
    }
}

static const char *sk_what(int e)
{
    return e == MW_E_NOTWAV ? "not a WAV" : e == MW_E_FORMAT ? "not 16/24-bit PCM, mono or stereo" :
           e == MW_E_NODATA ? "no samples" : "unreadable";
}

/* /LOOPS's masters (main loop, the stick mounted, nothing streaming from it): how many, each logged */
static uint32_t sk_scan(void)
{
    static DIR d;
    static FILINFO fi;
    static char path[8 + 255 + 1];
    uint32_t i, j, seen = 0, t0 = plat_ms();
    sk.n = 0;
    sk.gen++;
    if (f_opendir(&d, PLAT_DRIVE_PATH "/LOOPS") != FR_OK) {
        dbg_log("library: no /LOOPS folder on the stick");
        return 0;
    }
    while (sk.n < RACK_MAX && seen < 1000u && f_readdir(&d, &fi) == FR_OK && fi.fname[0]) {
        uint32_t r = sk.n, n = 0;
        int e;
        FRESULT fr;
        seen++;
        if (fi.fattrib & (AM_DIR | AM_HID | AM_SYS) || !sk_wav_name(fi.fname))
            continue;
        for (i = 0; PLAT_DRIVE_PATH "/LOOPS/"[i]; i++)
            path[n++] = PLAT_DRIVE_PATH "/LOOPS/"[i];
        for (i = 0; fi.fname[i] && n < sizeof path - 1u; i++)
            path[n++] = fi.fname[i];
        path[n] = 0;
#if FF_FS_EXFAT
        if (fi.fsize > 0xFFFFFFFFu) {           /* (over 4 GiB: exFAT's; not taken) */
            dbg_log("library: %s: over 4 GiB", fi.fname);
            continue;
        }
#endif
        if (f_open(&sk_f, path, FA_READ) != FR_OK) {
            dbg_log("library: %s: not opened", fi.fname);
            continue;
        }
        sk.map[r][0] = SK_MAP;
        sk_f.cltbl = sk.map[r];
        fr = f_lseek(&sk_f, CREATE_LINKMAP);    /* (where its clusters lie: the streamer's, and the reads below) */
        if (fr != FR_OK) {
            f_close(&sk_f);
            dbg_log("library: %s: %s", fi.fname, fr == FR_NOT_ENOUGH_CORE ? "in too many pieces (later: a dub)" :
                                                                            "its clusters not mapped");
            continue;
        }
        e = mw_parse(sk_rd, 0, (uint32_t)f_size(&sk_f), &sk.w[r]);
        sk.base = (uint32_t)sk_f.obj.fs->database;
        sk.csize = sk_f.obj.fs->csize;
        f_close(&sk_f);
        if (e) {
            dbg_log("library: %s: %s", fi.fname, sk_what(e));
            continue;
        }
        sk_label(sk.name[r], fi.fname);
        sk.n++;
    }
    f_closedir(&d);
    for (i = 1; i < sk.n; i++)                  /* by name */
        for (j = i; j > 0u && sk_before(sk.name[j], sk.name[j - 1u]); j--) {
            static mw_info_t w;
            static uint32_t m[SK_MAP];
            static char t[32];
            __builtin_memcpy(&w, &sk.w[j], sizeof w), __builtin_memcpy(&sk.w[j], &sk.w[j - 1u], sizeof w);
            __builtin_memcpy(&sk.w[j - 1u], &w, sizeof w);
            __builtin_memcpy(m, sk.map[j], sizeof m), __builtin_memcpy(sk.map[j], sk.map[j - 1u], sizeof m);
            __builtin_memcpy(sk.map[j - 1u], m, sizeof m);
            __builtin_memcpy(t, sk.name[j], sizeof t), __builtin_memcpy(sk.name[j], sk.name[j - 1u], sizeof t);
            __builtin_memcpy(sk.name[j - 1u], t, sizeof t);
        }
    for (i = 0; i < sk.n; i++) {
        const mw_info_t *w = &sk.w[i];
        char a[12];
        uint32_t pieces = 0;
        for (j = 1; j + 1u < SK_MAP && sk.map[i][j]; j += 2u)
            pieces++;
        dbg_log("library %u: \"%s\", %u-bit %s %u Hz, %s s, %u piece%s%s", i + 1u, sk.name[i], w->bits,
                w->ch == 1u ? "mono" : "stereo", w->rate, dbg_c2((int32_t)(w->len / (w->rate / 100u)), a), pieces,
                pieces == 1u ? "" : "s", w->loop[1] ? ", its own loop" : "");
    }
    if (seen >= 1000u || sk.n == RACK_MAX)
        dbg_log("library: the first %u masters taken", sk.n);
    dbg_log("library: /LOOPS read in %u ms (%u entries looked at)", plat_ms() - t0, seen);   /* (the main loop's, held) */
    return sk.n;
}

/* the read of the page's next sectors begun: 0, or -1 */
static int sk_next(void)
{
    uint32_t first = sk.at & ~511u, run = 0, s = mw_sector(sk.map[sk.r], sk.base, sk.csize, sk.at, &run);
    uint32_t nsec = (sk.end - first + 511u) / 512u;
    if (!s)
        return -1;
    if (nsec > SK_STAGE / 512u)
        nsec = SK_STAGE / 512u;
    if (nsec > run)
        nsec = run;
    sk.nsec = nsec;
    sk.reads++;
    return plat_drive_begin(0, s, nsec, sk_stage) ? -1 : 0;
}

/* master r's page pg begun: into out, or (out 0) its frames to sk_sink as they come (EDIT's waveform). 0, or -1 */
static void (*sk_sink)(uint32_t at, int32_t s); /* (app.c's: frame at of the master, its sample) */
static int sk_page(uint32_t r, uint32_t pg, int16_t *out)
{
    uint32_t f0 = pg * TP_PAGE, f1, i;
    const mw_info_t *w = &sk.w[r];
    if (sk.on || r >= sk.n || f0 >= w->len || (!out && !sk_sink))
        return -1;
    f1 = w->len - f0 < TP_PAGE ? w->len : f0 + TP_PAGE;
    sk.r = r;
    sk.f0 = f0;
    sk.at = w->data_off + f0 * w->fb;
    sk.end = w->data_off + f1 * w->fb;
    sk.out = out;
    sk.k = 0;
    sk.n_s = f1 - f0;
    sk.c.n = 0;
    for (i = sk.n_s; out && i < TP_PAGE; i++)   /* (past the tape's end: silence) */
        out[i] = 0;
    sk.t0 = plat_ticks24();
    if (sk_next()) {
        sk.errors++;
        return -1;
    }
    sk.on = 1;
    return 0;
}

/* tp_io_t's start, for a master's page (n sectors at lba of the engine's drive, into buf): 0 begun, -1 not */
static int sk_start(int write, uint32_t lba, uint32_t n, void *buf)
{
    uint32_t idx = lba / FL_LBA_GAP, off = lba % FL_LBA_GAP;
    if (write || !buf || n != TP_PAGE_SECTORS || off % TP_PAGE_SECTORS || idx < RACK_MAX + 1u ||
        (idx - RACK_MAX - 1u) / RACK_MAX != sk.gen % 200u)
        return -1;
    return sk_page((idx - RACK_MAX - 1u) % RACK_MAX, off / TP_PAGE_SECTORS, (int16_t *)buf);
}

/* n bytes of frames at p to sk_sink, from frame at0 (a frame cut off waits in c): the frames given */
static uint32_t sk_feed(const mw_info_t *w, mw_carry_t *c, const uint8_t *p, uint32_t n, uint32_t at0)
{
    uint32_t k = 0, fb = w->fb;
    while (n) {
        if (c->n || n < fb) {
            while (n && c->n < fb) {
                c->b[c->n++] = *p++;
                n--;
            }
            if (c->n < fb)
                break;
            sk_sink(at0 + k++, mw_frame(w, c->b));
            c->n = 0;
            continue;
        }
        sk_sink(at0 + k++, mw_frame(w, p));
        p += fb;
        n -= fb;
    }
    return k;
}

/* tp_io_t's poll: 0 still going, 1 the page made, -1 failed. A read done: its frames made, and the next begun */
static int sk_poll(void)
{
    uint32_t first, top, t;
    int r;
    if (!sk.on)
        return sk.result;
    r = plat_drive_poll();
    if (r == 0)
        return 0;
    if (r < 0)
        goto fail;
    first = sk.at & ~511u;
    top = first + sk.nsec * 512u < sk.end ? first + sk.nsec * 512u : sk.end;
    if (sk.out)
        sk.k += mw_frames(&sk.w[sk.r], &sk.c, sk_stage + (sk.at - first), top - sk.at, sk.out + sk.k, sk.n_s - sk.k);
    else
        sk.k += sk_feed(&sk.w[sk.r], &sk.c, sk_stage + (sk.at - first), top - sk.at, sk.f0 + sk.k);
    sk.at = top;
    if (sk.at < sk.end) {
        if (sk_next())
            goto fail;
        return 0;
    }
    if (sk.k != sk.n_s)
        goto fail;
    sk.on = 0;
    sk.result = 1;
    sk.pages += sk.out != 0;
#ifdef PLAT_HOST
    if (sk.out) {
        uint32_t i, ok = 1;
        for (i = 0; i < sk.n_s; i++)
            ok &= sk.out[i] == (int16_t)(((sk.f0 + i) * 7u) & 0x7FFFu);
        *(ok ? &sk.ramp_ok : &sk.ramp_bad) += 1u;
    }
#endif
    t = (plat_ticks24() - sk.t0) / PLAT_TICKS_PER_US;
    if (t > sk.us_max)
        sk.us_max = t;
    return 1;
fail:
    sk.on = 0;
    sk.result = -1;
    sk.errors++;
    return -1;
}

static void sk_settle(void)                     /* a page under way: let end (the stick gone, its end comes at once) */
{
    while (sk.on && !sk_poll())
        ;
}
