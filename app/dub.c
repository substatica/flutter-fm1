/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 flutter contributors */
/* Make dub (docs/DESIGN.md §3 and D3; M2): a WAV of the library copied onto a tape in /TAPES, in the FM-1's own format
 * (wav.h: mono 16-bit, its samples from 4 KiB in, the file in one piece and a whole number of 4 KiB pages), at its
 * master's rate (15 ips) or that halved once or twice (7.5, 3.75 ips: wav.h's half-band, a smaller file that sounds
 * duller). The library page asks (REC held on a WAV: dub_ask, its header read, where it lies mapped, the speeds it
 * can have), and REC makes it (dub_begin):
 *   - its file made through FatFs, all at once: /TAPES/DUB.TMP (made over: a leftover's room freed), its room found in
 *     one piece (f_expand), closed, and where it lies taken from its fast-seek map, as a master's is (one piece, or
 *     not made);
 *   - then, as the stick has time (side_pump: the engine wanting no page; the waveforms' reads in turn), its master's
 *     pages read as a tape's are (stick.c's SK_SRC, its map here), halved, and the dub's pages written raw, a page a
 *     command (sk_write), each one checked to be within the file's sectors;
 *   - its header page written last, then (FatFs again, dub_tick) the file renamed "<label>.wav" ("<label> 7.5 ips.wav",
 *     "<label> 3.75 ips.wav"; " 2" and on after it if that is taken), and put on the rack after the tapes there.
 * So a dub cut short (the stick pulled, the power gone) is only DUB.TMP, never a WAV; one stopped, or failed, is
 * deleted. One at a time. Its loop (smpl) is its master's on the rack, if one is set there; else its WAV's own; scaled
 * with it. Its buffers are drv_buf's (drive.c: the stick test's, which never runs while the library is). Main loop
 * only. Part of the unity build: app.c includes it, after drive.c */

#define DUB_MAP 1024u                           /* the master's map, words: up to 511 pieces */
#define DUB_TMP PLAT_DRIVE_PATH "/TAPES/DUB.TMP"
#define DUB_SPEEDS 3u
#define DUB_NONE 0xFFu
#define DUB_IN ((int16_t *)drv_buf)             /* drv_buf: a page of the master; two of the dub; the master's map */
#define DUB_OUT(b) ((int16_t *)(drv_buf + 4096u * (1u + (b))))
#define DUB_MAPW ((uint32_t *)(drv_buf + 12288u))
static const char *const DUB_IPS[DUB_SPEEDS] = {"15 IPS", "7.5 IPS", "3.75 IPS"};
static const char *const DUB_SUFFIX[DUB_SPEEDS] = {"", " 7.5 ips", " 3.75 ips"};
static const char DUB_STOPPED[] = "STOPPED";

enum { DB_NONE, DB_ASK, DB_RUN, DB_NAME, DB_FAILED };
static struct {
    uint8_t state;                              /* DB_*: the page asking (its speed); its pages being made; its file to be
                                                 * named (dub_tick); failed or stopped, its file to go (dub_tick) */
    uint8_t sh, sh_max;                         /* the speed: the master's rate halved sh times; the most it can be */
    uint8_t busy, writing;                      /* a read (or a write) under way on the stick */
    uint8_t pend, cur;                          /* the page full, to be written (DUB_NONE: none); the one being filled */
    uint8_t file, flushed;                      /* DUB.TMP made (to go if it fails); the filters' last made */
    char at[SK_AT], f[256], label[32];          /* the master: its folder, its file, its label */
    uint32_t key;                               /* (sk_key: the master's, its row's mark) */
    uint32_t rate, len, loop[2];                /* the dub's */
    uint32_t pages;                             /* its pages past the header: the samples, the tail */
    uint32_t lba, nsec;                         /* where its file is on the stick, its sectors */
    uint32_t ipg, in_pages;                     /* the master's next page to read; its pages */
    uint32_t made, queued, written;             /* samples made; pages given to the writer; written */
    uint32_t t0, made_n, failed_n;              /* (when it began; dubs made, failed) */
    uint32_t shown;                             /* the page's figure (how far it is), to redraw it as it moves */
    const char *why;                            /* DB_FAILED: why (for the screen) */
    mw_half_t h[2];
} dub;

static int dub_busy(void) { return dub.busy; }
static int dub_wants(void) { return dub.state == DB_RUN && !dub.busy; }
static int dub_making(void) { return dub.state == DB_RUN || dub.state == DB_NAME; }

static uint32_t dub_pct(void)                   /* how far it is: the master read, the dub written */
{
    uint32_t all = dub.in_pages + dub.pages + 1u;
    return dub.state == DB_NAME ? 100u : (dub.ipg + dub.written) * 100u / all;
}

static uint32_t dub_size(uint32_t sh)           /* the dub's file at speed sh, bytes */
{
    return mw_tape_size((sk.w[SK_SRC].len + (1u << sh) - 1u) >> sh);
}

static void dub_fail(const char *why)           /* given up: its file to go, said and logged (dub_tick) */
{
    dub.why = why;
    dub.state = DB_FAILED;
}

/* REC held on WAV f in the folder at: its header read and where it lies mapped, the page asking its speed (DB_ASK):
 * 1, or 0 (not a WAV a dub can be made of: said) */
static int dub_ask(const char *at, const char *f)
{
    const mw_info_t *w = &sk.w[SK_SRC];
    const char *why;
    uint32_t i;
    if (dub.state != DB_NONE && dub.state != DB_ASK)
        return 0;
    sk_settle();
    if ((why = sk_probe(at, f, DUB_MAPW, DUB_MAP, &sk.w[SK_SRC])) != 0) {
        lib_pop("NO DUB", f, why, why == SK_PIECES ? "COPY IT OFF THE STICK AND BACK" : sk_hint);
        return 0;
    }
    for (i = 0; at[i] && i < sizeof dub.at - 1u; i++)
        dub.at[i] = at[i];
    dub.at[i] = 0;
    for (i = 0; f[i] && i < sizeof dub.f - 1u; i++)
        dub.f[i] = f[i];
    dub.f[i] = 0;
    sk_label(dub.label, f);
    if (!dub.label[0])
        cat(dub.label, 0, sizeof dub.label, "DUB");
    dub.key = sk_key(at, f);
    for (dub.sh_max = 0; dub.sh_max + 1u < DUB_SPEEDS && w->rate >> (dub.sh_max + 1u) >= 8000u; dub.sh_max++)
        ;                                       /* (8 kHz the least a WAV of the library may have) */
    if (dub.sh > dub.sh_max)
        dub.sh = dub.sh_max;
    dub.state = DB_ASK;
    return 1;
}

static void dub_speed(int32_t e)                /* SELECT while it asks: the speed */
{
    int32_t v = (int32_t)dub.sh + e;
    dub.sh = (uint8_t)(v < 0 ? 0 : v > (int32_t)dub.sh_max ? dub.sh_max : v);
}

/* REC while it asks: its file made (FatFs: nothing under way on the stick), its pages from here (dub_pump) */
static void dub_begin(void)
{
    const mw_info_t *w = &sk.w[SK_SRC];
    uint32_t map[6], run = 0, fsz, base, csize, half = (1u << dub.sh) >> 1, t;
    FRESULT fr;
    int r;
    if (dub.state != DB_ASK)
        return;
    sk_settle();
    dub.rate = w->rate >> dub.sh;
    dub.len = (w->len + (1u << dub.sh) - 1u) >> dub.sh;
    fsz = mw_tape_size(dub.len);
    dub.pages = (fsz - MW_TAPE_DATA) / 4096u;
    dub.nsec = fsz / 512u;
    dub.lba = 0;
    dub.loop[0] = dub.loop[1] = 0;
    r = sk_find(dub.key);                       /* its loop: the rack's, if one is set there; else its WAV's own */
    if (r >= 0 && (st.lstart[r] > 0u || st.lend[r] < rack[r].len) && st.lend[r] > st.lstart[r]) {
        dub.loop[0] = st.lstart[r];
        dub.loop[1] = st.lend[r];
    } else if (w->loop[1]) {
        dub.loop[0] = w->loop[0];
        dub.loop[1] = w->loop[1];
    }
    dub.loop[0] = (dub.loop[0] + half) >> dub.sh;
    dub.loop[1] = (dub.loop[1] + half) >> dub.sh;
    if (dub.loop[1] > dub.len)
        dub.loop[1] = dub.len;
    if (dub.loop[1] <= dub.loop[0])
        dub.loop[0] = dub.loop[1] = 0;
    fr = f_mkdir(PLAT_DRIVE_PATH "/TAPES");
    if (fr != FR_OK && fr != FR_EXIST) {
        dbg_log("dub: /TAPES not made (%u)", (uint32_t)fr);
        dub_fail("NO /TAPES FOLDER");
        return;
    }
    if ((fr = f_open(&sk_f, DUB_TMP, FA_CREATE_ALWAYS | FA_WRITE)) != FR_OK) {
        dbg_log("dub: /TAPES/DUB.TMP not made (%u)", (uint32_t)fr);
        dub_fail("ITS FILE NOT MADE");
        return;
    }
    dub.file = 1;
    t = plat_ms();
    fr = f_expand(&sk_f, (FSIZE_t)fsz, 1);      /* (its room in one piece: FatFs walks the FAT for it) */
    t = plat_ms() - t;
    map[0] = 6;
    sk_f.cltbl = map;
    if (fr == FR_OK)
        fr = f_lseek(&sk_f, CREATE_LINKMAP);
    base = (uint32_t)sk_f.obj.fs->database;
    csize = sk_f.obj.fs->csize;
    if (fr == FR_OK && map[0] == 4u)
        dub.lba = mw_sector(map, base, csize, 0, &run);
    if (f_close(&sk_f) != FR_OK || fr != FR_OK || map[0] != 4u || !dub.lba || run < dub.nsec ||
        dub.lba + dub.nsec > plat_drive_sectors() || dub.lba < base) {
        dbg_log("dub: no room for %u KiB in one piece on the stick (%u, %u ms)", fsz >> 10, (uint32_t)fr, t);
        dub_fail(fr == FR_DENIED ? "NO ROOM IN ONE PIECE" : "ITS FILE NOT MADE");
        return;
    }
    dub.ipg = dub.made = dub.queued = dub.written = 0;
    dub.in_pages = (w->len + TP_PAGE - 1u) / TP_PAGE;
    dub.pend = DUB_NONE;
    dub.cur = 0;
    dub.busy = dub.writing = dub.flushed = 0;
    dub.shown = 0;
    mw_half_init(&dub.h[0]);
    mw_half_init(&dub.h[1]);
    sk.src_map = DUB_MAPW;
#ifdef PLAT_HOST
    sk.made[SK_SRC] = (uint8_t)sk_in_tapes(dub.at);
#endif
    dub.state = DB_RUN;
    dub.t0 = plat_ms();
    {
        char a[12];
        dbg_log("dub: of \"%s/%s\" at %s, %u Hz: %s s, %u KiB from sector %u (its room found in %u ms)%s", dub.at,
                dub.f, DUB_IPS[dub.sh], dub.rate, dbg_c2((int32_t)(dub.len / (dub.rate / 100u)), a), fsz >> 10,
                dub.lba, t, dub.loop[1] ? ", its loop with it" : "");
    }
}

/* the dub's pages: a sample made, a page full (to be written), the master's page taken */
static void dub_full(void)
{
    dub.pend = dub.cur;
    dub.cur ^= 1u;
    dub.queued++;
}

static void dub_put(int16_t s)
{
    if (dub.made >= dub.len)                    /* (the filters' last, past its end) */
        return;
    DUB_OUT(dub.cur)[dub.made % TP_PAGE] = s;
    if (++dub.made % TP_PAGE == 0u)
        dub_full();
}

static void dub_take(const int16_t *x, uint32_t n)   /* (a page of the master makes a page of the dub at most) */
{
    uint32_t i;
    float y, z;
    for (i = 0; i < n; i++) {
        if (!dub.sh)
            dub_put(x[i]);
        else if (mw_half(&dub.h[0], (float)x[i], &y)) {
            if (dub.sh == 1u)
                dub_put(mw_s16(y));
            else if (mw_half(&dub.h[1], y, &z))
                dub_put(mw_s16(z));
        }
    }
}

/* the master read (no page waiting): the filters' last samples, then the last pages (samples, the tail), then the
 * header, each given to the writer in turn */
static void dub_end(void)
{
    uint32_t k, have;
    int16_t *p = DUB_OUT(dub.cur);
    float y;
    if (!dub.flushed) {                         /* (the silence after the master: MW_HALF_C samples each filter) */
        dub.flushed = 1;
        for (k = 0; dub.sh && k < MW_HALF_C; k++)
            if (mw_half(&dub.h[0], 0.0f, &y)) {
                if (dub.sh == 1u)
                    dub_put(mw_s16(y));
                else if (mw_half(&dub.h[1], y, &y))
                    dub_put(mw_s16(y));
            }
        for (k = 0; dub.sh == 2u && k < MW_HALF_C; k++)
            if (mw_half(&dub.h[1], 0.0f, &y))
                dub_put(mw_s16(y));
        if (dub.made != dub.len) {
            dbg_log("dub: %u samples made of %u", dub.made, dub.len);
            dub_fail("NOT MADE");
        }
        return;
    }
    if (dub.queued < dub.pages) {               /* a last page: its samples, silence, the tail's head where it falls */
        have = dub.made > dub.queued * TP_PAGE ? dub.made - dub.queued * TP_PAGE : 0u;
        for (k = have; k < TP_PAGE; k++)
            p[k] = 0;
        mw_tape_tail((uint8_t *)p, dub.queued * 4096u, dub.len);
        dub_full();
    } else if (dub.queued == dub.pages) {       /* the header, last */
        mw_tape_head((uint8_t *)p, dub.len, dub.rate, dub.loop);
        dub_full();
    }
}

static int dub_poll(void) { return sk.on && sk.tag == 1u ? sk_poll() : sk.dub_r; }   /* (its own end, even after a settle) */

/* its turn on the stick (side_pump): the read or write under way ended, then the next begun (not in a pass in which
 * the engine asked for a page) */
static void dub_pump(void)
{
    uint32_t n, s;
    int r;
    if (dub.busy) {
        if ((r = dub_poll()) == 0)
            return;
        dub.busy = 0;
        if (dub.state != DB_RUN)
            return;
        if (r < 0) {
            dub_fail(dub.writing ? "NOT WRITTEN" : "ITS MASTER NOT READ");
            return;
        }
        if (dub.writing) {
            dub.writing = 0;
            dub.pend = DUB_NONE;
            if (++dub.written > dub.pages) {    /* (the header written) */
                dub.state = DB_NAME;
                return;
            }
        } else {
            n = sk.w[SK_SRC].len - dub.ipg * TP_PAGE;
            dub_take(DUB_IN, n < TP_PAGE ? n : TP_PAGE);
            dub.ipg++;
        }
    }
    if (dub.state != DB_RUN || io_asked || pv_wants() || ses_wants())   /* (the engine's turn first, then the
                                                 * preview's and the session's) */
        return;
    if (dub.pend == DUB_NONE && dub.ipg >= dub.in_pages) {
        dub_end();
        if (dub.state != DB_RUN || dub.pend == DUB_NONE)
            return;
    }
    if (dub.pend != DUB_NONE) {                 /* page `written` (the header: at the file's start) */
        s = dub.written < dub.pages ? dub.lba + 8u * (1u + dub.written) : dub.lba;
        if (s < dub.lba || s + 8u > dub.lba + dub.nsec) {   /* (never: but never outside its file either) */
            dub_fail("NOT WRITTEN");
            return;
        }
        if (sk_write(s, 8, DUB_OUT(dub.pend)) == 0)
            dub.busy = dub.writing = 1;
        return;
    }
    if (sk_page(SK_SRC, dub.ipg, DUB_IN) == 0) {
        sk.tag = 1;
        dub.busy = 1;
    }
}

static const char *rack_put(const char *at, const char *f);

/* (main loop) made: named, logged, on the rack; failed: its file gone, said */
static void dub_tick(void)
{
    static FILINFO fi;
    char name[52];
    const char *why;
    uint32_t k, n, ms;
    FRESULT fr = FR_OK;
    if (dub_making() && dub_pct() != dub.shown) {
        dub.shown = dub_pct();
        ui.redraw_lib = 1;
    }
    if (dub.state == DB_FAILED) {
        sk_settle();
        dub.busy = 0;
        if (dub.file && plat_drive_state() == 1)
            f_unlink(DUB_TMP);
        dub.file = 0;
        dub.state = DB_NONE;
        dub.failed_n++;
        dbg_log("dub: of \"%s/%s\" %s (%s)", dub.at, dub.f, dub.why == DUB_STOPPED ? "stopped" : "failed", dub.why);
        app_say(dub.why == DUB_STOPPED ? "DUB" : "DUB FAILED", dub.why);
        ui.redraw_lib = 1;
        return;
    }
    if (dub.state != DB_NAME)
        return;
    sk_settle();
    for (k = 1; k < 100u; k++) {                /* its name: the label, the speed, a number if that is taken */
        n = cat(name, 0, sizeof name - 8u, dub.label);
        n = cat(name, n, sizeof name - 8u, DUB_SUFFIX[dub.sh]);
        if (k > 1u) {
            n = cat(name, n, sizeof name, " ");
            n = cat_u(name, n, sizeof name, k);
        }
        cat(name, n, sizeof name, ".wav");
        if (!sk_file("TAPES", name) || (fr = f_stat(sk_path, &fi)) != FR_OK)
            break;
    }
    if (fr != FR_NO_FILE || f_rename(DUB_TMP, sk_path) != FR_OK) {
        dbg_log("dub: its file not named (%u)", (uint32_t)fr);
        dub_fail("ITS FILE NOT NAMED");
        return;
    }
    dub.file = 0;
    dub.state = DB_NONE;
    dub.made_n++;
    ms = plat_ms() - dub.t0;
    dbg_log("dub: \"TAPES/%s\" made in %u ms (%u KiB of the master read, %u KiB written)", name, ms,
            (sk.w[SK_SRC].len * sk.w[SK_SRC].fb) >> 10, dub.nsec >> 1);
    why = rack_put("TAPES", name);
    if (!why) {
        char v[32];
        n = cat(v, 0, sizeof v, "DUB MADE: RACK ");
        n = cat_u(v, n, sizeof v, rack_n);
        if (rack_onto) {                        /* (and onto an empty deck) */
            n = cat(v, n, sizeof v, ", TAPE ");
            cat_u(v, n, sizeof v, rack_onto);
        }
        app_say(v, sk.name[rack_n - 1u]);
    } else {
        dbg_log("dub: not on the rack (%s)", why);
        app_say("DUB MADE, IN /TAPES", why);
    }
    if (lib_ready && sl.state != SL_READING && !sk_cmp(sl.at, "TAPES")) {   /* (listed: again, the cursor on it) */
        lib_back = sk_key("", name);
        lib_back_on = 1;
        lib_list("TAPES");
    } else if (lib_ready && sl.state != SL_READING && !sl.at[0]) {   /* (the top: again, for a new /TAPES; the cursor
                                                                     * where it was) */
        uint32_t up = lib_up_row();
        lib_back_on = ui.lib_cur >= up && ui.lib_cur - up < sl.n;
        if (lib_back_on)
            lib_back = sk_key("", sl_name(ui.lib_cur - up));
        lib_list("");
    }
    ui.redraw_lib = 1;
}

static void dub_gone(void)                      /* the stick gone, or its library (its test, the port a device) */
{
    if (dub.state == DB_NONE)
        return;
    sk_settle();
    dub.busy = 0;
    if (dub.state != DB_ASK) {                  /* (being made, or failed as the stick went) */
        dbg_log("dub: of \"%s/%s\" given up (%s)", dub.at, dub.f, plat_drive_state() == 1 ?
                "the stick's library gone: its file deleted" : "the stick gone");
        dub.failed_n++;
    }
    if (dub.file && plat_drive_state() == 1)
        f_unlink(DUB_TMP);
    dub.file = 0;
    dub.state = DB_NONE;
}
