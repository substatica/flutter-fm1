/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 flutter contributors */
/* The stick's library (docs/DESIGN.md §3, M2): /LOOPS's WAVs are master tapes, played where they are. The scan finds
 * them, in /LOOPS and the folders in it (three deep), a file a pass of the main loop (sk_scan_begin, sk_scan_step:
 * the main loop held for one file's opening at a time, not the whole folder's), reads each one's header (wav.h) and
 * maps where its clusters lie (FatFs's fast seek, the maps one after another in sk.pool), all through FatFs while
 * nothing streams from the stick; the first RACK_MAX found, then sorted by folder and name. Then the engine's drive
 * reads a master's pages through sk_start and sk_poll, never through FatFs: a page's frames are read off the stick
 * in one piece or a few (the sectors under them, into sk_stage, begun and polled: plat_drive_begin), and made into
 * the engine's mono int16 as they come (wav.h: two channels mixed, 24 bits cut to 16; past the tape's end,
 * silence). Masters are never written. The engine's drive has master r of scan g at sectors
 * (RACK_MAX + 1 + (g % SK_GENS) * RACK_MAX + r) * FL_LBA_GAP on (past the flash's loops), so a page cached from
 * another stick, or an earlier scan, is never taken for one of these.
 * Main loop only. Part of the unity build: app.c includes it, after the rack. */
#include "fatfs/ff.h"
#include "wav.h"

#define SK_MAP 32u                              /* a master's fast-seek map, words at most: up to 15 pieces */
#define SK_POOL 1024u                           /* the masters' maps, words (4 KiB): 7 pieces each on average */
#define SK_DEPTH 4u                             /* /LOOPS and three levels of folders in it */
#define SK_DIRS 16u                             /* folders with masters taken (/LOOPS itself the first) */
#define SK_SEEN 4000u                           /* entries looked at, at most (folders, files, the rest) */
#define SK_GENS 60u                             /* scans told apart: (RACK_MAX + 1 + 60 * RACK_MAX) * 2^20 < 2^32 */
#define SK_LEN_MAX (FL_LBA_GAP / TP_PAGE_SECTORS * TP_PAGE)   /* a master's samples, at most: its place's (~1.7 h) */
#define SK_STAGE (9u * 512u)                    /* a read's sectors: a page's 4 KiB of mono 16-bit, however they fall */
#define SK_ROOT PLAT_DRIVE_PATH "/LOOPS"

static struct {
    uint32_t n;                                 /* masters found */
    uint32_t gen;                               /* the scan's number */
    uint32_t base, csize;                       /* the volume's first data sector, sectors a cluster */
    mw_info_t w[RACK_MAX];
    uint16_t mo[RACK_MAX];                      /* each one's map: at sk.pool + mo */
    uint8_t dir[RACK_MAX];                      /* each one's folder (dirs) */
    char name[RACK_MAX][32];
    char dirs[SK_DIRS][32];                     /* the folders, their paths under /LOOPS ("": /LOOPS), 31 at most */
    uint32_t ndirs;
    uint32_t pool[SK_POOL], pool_n;
    /* the scan (sk_scan_step) */
    uint8_t scanning, depth;                    /* the folder being read: sk_d[depth] */
    uint16_t plen[SK_DEPTH];                    /* each level's path's length in sk_path */
    uint8_t dirat[SK_DEPTH];                    /* each level's folder (dirs; SK_DIRS: none, its masters not taken) */
    uint32_t seen, t0, ms;
    /* the page under way (sk_start .. sk_poll) */
    uint8_t on;                                 /* 1 a read under way */
    int8_t result;                              /* its end: 1 done, -1 failed */
    uint32_t r, at, end, k, n_s, nsec;          /* the master; its next byte, the page's end; samples made, wanted;
                                                 * the read's sectors */
    int16_t *out;
    mw_carry_t c;
    uint32_t pages, reads, errors, us_max;      /* counts; the longest page, start to end */
    uint32_t t0p, f0;                           /* (the page's start; its first frame) */
#ifdef PLAT_HOST
    uint32_t ramp_ok, ramp_bad;                 /* (the simulator's test sticks hold ramps: frame i's sample
                                                 * (i * 7) & 0x7FFF; app_expect's sk_ramp_*) */
#endif
} sk;
static uint8_t sk_stage[SK_STAGE] __attribute__((aligned(4))) PLAT_POOL;
static FIL sk_f;
static DIR sk_d[SK_DEPTH];
static char sk_path[sizeof SK_ROOT + 2u * 256u];   /* the folder being read, then a file's name in it */

static uint32_t sk_lba(uint32_t r) { return (RACK_MAX + 1u + (sk.gen % SK_GENS) * RACK_MAX + r) * FL_LBA_GAP; }
static const uint32_t *sk_map(uint32_t r) { return sk.pool + sk.mo[r]; }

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

static int sk_cmp(const char *a, const char *b) /* <0, 0, >0: a sorts before b, with it, after it (case ignored) */
{
    for (;; a++, b++) {
        int x = *a >= 'a' && *a <= 'z' ? *a - 32 : *a, y = *b >= 'a' && *b <= 'z' ? *b - 32 : *b;
        if (x != y || !x)
            return x - y;
    }
}

static int sk_before(uint32_t i, uint32_t j)    /* master i sorts before master j: by folder, then by name */
{
    int c = sk_cmp(sk.dirs[sk.dir[i]], sk.dirs[sk.dir[j]]);
    return c ? c < 0 : sk_cmp(sk.name[i], sk.name[j]) < 0;
}

static const char *sk_what(int e)
{
    return e == MW_E_NOTWAV ? "not a WAV" : e == MW_E_FORMAT ? "not 16/24-bit PCM, mono or stereo" :
           e == MW_E_NODATA ? "no samples" : "unreadable";
}

static uint32_t sk_put(uint32_t n, const char *s)   /* s onto sk_path at n, if it fits: its new length, or 0 */
{
    while (*s && n < sizeof sk_path - 1u)
        sk_path[n++] = *s++;
    sk_path[n] = 0;
    return *s ? 0u : n;
}

/* the file fi in the folder being read: a master taken (its map, header and label), or why not logged */
static void sk_take(const FILINFO *fi)
{
    uint32_t r = sk.n, n = sk.plen[sk.depth], room = SK_POOL - sk.pool_n, *m = sk.pool + sk.pool_n;
    FRESULT fr;
    int e;
    if (!(n = sk_put(n, "/")) || !(n = sk_put(n, fi->fname))) {
        dbg_log("library: %s: its path too long", fi->fname);
        return;
    }
#if FF_FS_EXFAT
    if (fi->fsize > 0xFFFFFFFFu) {              /* (over 4 GiB: exFAT's; not taken) */
        dbg_log("library: %s: over 4 GiB", fi->fname);
        return;
    }
#endif
    if (room < 4u) {
        dbg_log("library: %s: no room left for where it lies (the first %u masters' maps take it all)", fi->fname,
                sk.n);
        return;
    }
    if (f_open(&sk_f, sk_path, FA_READ) != FR_OK) {
        dbg_log("library: %s: not opened", fi->fname);
        return;
    }
    m[0] = room < SK_MAP ? room : SK_MAP;
    sk_f.cltbl = m;
    fr = f_lseek(&sk_f, CREATE_LINKMAP);        /* (where its clusters lie: the streamer's, and the reads below) */
    if (fr != FR_OK) {
        f_close(&sk_f);
        dbg_log("library: %s: %s", fi->fname, fr != FR_NOT_ENOUGH_CORE ? "its clusters not mapped" :
                m[0] > SK_MAP ? "in too many pieces (later: a dub)" : "no room left for where it lies");
        return;
    }
    e = mw_parse(sk_rd, 0, (uint32_t)f_size(&sk_f), &sk.w[r]);
    sk.base = (uint32_t)sk_f.obj.fs->database;
    sk.csize = sk_f.obj.fs->csize;
    f_close(&sk_f);
    if (e) {
        dbg_log("library: %s: %s", fi->fname, sk_what(e));
        return;
    }
    if (sk.w[r].len > SK_LEN_MAX) {
        dbg_log("library: %s: only its first %u minutes taken", fi->fname, SK_LEN_MAX / sk.w[r].rate / 60u);
        sk.w[r].len = SK_LEN_MAX;
    }
    sk.mo[r] = (uint16_t)sk.pool_n;
    sk.pool_n += m[0];                          /* (FatFs: the words it used) */
    sk.dir[r] = sk.dirat[sk.depth];
    sk_label(sk.name[r], fi->fname);
    sk.n++;
}

/* the folder fi in the folder being read: gone into, its masters taken if there is room for its name */
static void sk_enter(const FILINFO *fi)
{
    uint32_t d = sk.depth, n = sk.plen[d], i;
    if (d + 1u >= SK_DEPTH) {
        dbg_log("library: %s: a folder too deep in /LOOPS (three at most), left out", fi->fname);
        return;
    }
    if (!(n = sk_put(n, "/")) || !(n = sk_put(n, fi->fname)) || f_opendir(&sk_d[d + 1u], sk_path) != FR_OK) {
        sk_path[sk.plen[d]] = 0;
        dbg_log("library: %s: a folder not opened", fi->fname);
        return;
    }
    sk.depth = (uint8_t)(d + 1u);
    sk.plen[d + 1u] = (uint16_t)n;
    sk.dirat[d + 1u] = (uint8_t)sk.ndirs;
    if (sk.ndirs < SK_DIRS) {                   /* (its path under /LOOPS, as the log and the sort have it) */
        const char *p = sk_path + sizeof SK_ROOT;
        for (i = 0; p[i] && i < 31u; i++)
            sk.dirs[sk.ndirs][i] = p[i];
        sk.dirs[sk.ndirs][i] = 0;
        sk.ndirs++;
    } else
        dbg_log("library: %s: more than %u folders; its masters left out", fi->fname, SK_DIRS);
}

static void sk_scan_end(void)                   /* the folders closed: the scan over */
{
    while (sk.scanning) {
        f_closedir(&sk_d[sk.depth]);
        if (!sk.depth)
            sk.scanning = 0;
        else
            sk.depth--;
    }
}

/* the scan begun (the stick mounted, nothing streaming from it): 1, or 0 (no /LOOPS: logged) */
static int sk_scan_begin(void)
{
    uint32_t n;
    sk_scan_end();
    sk.n = sk.pool_n = sk.seen = 0;
    sk.gen++;
    sk.ms = 0;
    sk.t0 = plat_ms();
    n = sk_put(0, SK_ROOT);
    if (f_opendir(&sk_d[0], sk_path) != FR_OK) {
        dbg_log("library: no /LOOPS folder on the stick");
        return 0;
    }
    sk.dirs[0][0] = 0;
    sk.ndirs = 1;
    sk.depth = 0;
    sk.plen[0] = (uint16_t)n;
    sk.dirat[0] = 0;
    sk.scanning = 1;
    return 1;
}

/* a step of the scan: entries read till a file is taken (or looked at and refused), or 4 ms. 0 still going; 1 done,
 * the masters sorted and logged (sk.n) */
static int sk_scan_step(void)
{
    static FILINFO fi;
    uint32_t t = plat_ms(), i, j;
    while (sk.scanning && plat_ms() - t < 4u) {
        FRESULT fr;
        if (sk.n >= RACK_MAX || sk.seen >= SK_SEEN) {
            dbg_log("library: the first %u masters taken (%u entries looked at)", sk.n, sk.seen);
            sk_scan_end();
            break;
        }
        fr = f_readdir(&sk_d[sk.depth], &fi);
        if (fr != FR_OK || !fi.fname[0]) {      /* this folder read: back up a level */
            f_closedir(&sk_d[sk.depth]);
            if (!sk.depth) {
                sk.scanning = 0;
                break;
            }
            sk.depth--;
            sk_path[sk.plen[sk.depth]] = 0;
            continue;
        }
        sk.seen++;
        if (fi.fattrib & (AM_HID | AM_SYS) || fi.fname[0] == '.')
            continue;
        if (fi.fattrib & AM_DIR) {
            sk_enter(&fi);
            continue;
        }
        if (!sk_wav_name(fi.fname) || sk.dirat[sk.depth] >= SK_DIRS)
            continue;
        sk_take(&fi);
        sk_path[sk.plen[sk.depth]] = 0;
        sk.ms += plat_ms() - t;
        return 0;                               /* (a file a step) */
    }
    sk.ms += plat_ms() - t;
    if (sk.scanning)
        return 0;
    for (i = 1; i < sk.n; i++)                  /* by folder, then by name */
        for (j = i; j > 0u && sk_before(j, j - 1u); j--) {
            static mw_info_t w;
            static char t2[32];
            uint16_t mo = sk.mo[j];
            uint8_t dd = sk.dir[j];
            __builtin_memcpy(&w, &sk.w[j], sizeof w), __builtin_memcpy(&sk.w[j], &sk.w[j - 1u], sizeof w);
            __builtin_memcpy(&sk.w[j - 1u], &w, sizeof w);
            __builtin_memcpy(t2, sk.name[j], sizeof t2), __builtin_memcpy(sk.name[j], sk.name[j - 1u], sizeof t2);
            __builtin_memcpy(sk.name[j - 1u], t2, sizeof t2);
            sk.mo[j] = sk.mo[j - 1u], sk.mo[j - 1u] = mo;
            sk.dir[j] = sk.dir[j - 1u], sk.dir[j - 1u] = dd;
        }
    for (i = 0; i < sk.n; i++) {
        const mw_info_t *w = &sk.w[i];
        const uint32_t *m = sk_map(i);
        char a[12];
        uint32_t pieces = 0;
        for (j = 1; m[j]; j += 2u)
            pieces++;
        dbg_log("library %u: \"%s%s%s\", %u-bit %s %u Hz, %s s, %u piece%s%s", i + 1u, sk.dirs[sk.dir[i]],
                sk.dir[i] ? "/" : "", sk.name[i], w->bits, w->ch == 1u ? "mono" : "stereo", w->rate,
                dbg_c2((int32_t)(w->len / (w->rate / 100u)), a), pieces, pieces == 1u ? "" : "s",
                w->loop[1] ? ", its own loop" : "");
    }
    dbg_log("library: /LOOPS read in %u ms of the main loop's, over %u ms (%u entries looked at, %u folders, the "
            "maps %u words of %u)", sk.ms, plat_ms() - sk.t0, sk.seen, sk.ndirs, sk.pool_n, SK_POOL);
    return 1;
}

static void sk_scan_stop(void)                  /* the scan called off (the stick gone): nothing taken */
{
    sk_scan_end();
    sk.n = 0;
}

/* the read of the page's next sectors begun: 0, or -1 */
static int sk_next(void)
{
    uint32_t first = sk.at & ~511u, run = 0, s = mw_sector(sk_map(sk.r), sk.base, sk.csize, sk.at, &run);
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
    sk.t0p = plat_ticks24();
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
        (idx - RACK_MAX - 1u) / RACK_MAX != sk.gen % SK_GENS)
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
    t = (plat_ticks24() - sk.t0p) / PLAT_TICKS_PER_US;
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
