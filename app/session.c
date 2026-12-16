/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 flutter contributors */
/* The session (docs/DESIGN.md §3): what is on the rack, which tape is on which deck, every loop point, every deck's
 * settings and mute, the effects' own and the lock, kept on the stick and put back when it comes in again (RESUME
 * SESSION on GLO's page; on by default). Nothing asks for it to be saved: the state is looked at four times a second
 * (ses_hash), and once it has changed and then rested SES_REST_MS (or kept changing for SES_MOST_MS) it is written; a
 * change not written yet is, at once, as the port goes back to COMPUTER or the stick's test begins (ses_gone).
 *   - Two files, /SESSIONS/LAST A.TXT and LAST B.TXT, written in turn: text, SES_SIZE each (blank lines after its END),
 *     with a number that goes up and a sum (FNV-1a) of all before END. The newest whose sum is right is the session, so
 *     a stick pulled out as one is written still has the one before.
 *   - Written as a dub's pages are, so the decks play on: a file is made through FatFs once, in one piece (f_expand),
 *     as the first WAV goes on the rack (no deck plays then), and from then on its SES_PAGES pages go raw into its own
 *     sectors, begun and polled (sk_write; side_pump), each checked to be within them. Nothing is written on a stick
 *     till a WAV is put on the rack.
 *   - Put back (ses_tick, a WAV a pass of the main loop, as each is opened): the settings, the rack in its order, the
 *     decks' tapes, paused. A WAV not there any more (or refused) is left out, and said. A loop whose WAV's length is
 *     not the one it was set on is left out too.
 * The lines (words and whole numbers; a word not known is passed over): FLUTTER SESSION 1 / NUMBER n / DECK k TAPE r
 * SPEED .. / FX TIME .. / LOCK .. / TAPE r start end length path / END sum. Main loop only. Part of the unity build:
 * app.c includes it, after preview.c */

#define SES_DIR PLAT_DRIVE_PATH "/SESSIONS"
#define SES_PAGES 4u
#define SES_PAGE 4096u
#define SES_SIZE (SES_PAGES * SES_PAGE)         /* the most it can be: the paths' pool (SK_PATHS), 64 tapes' numbers
                                                 * (36 bytes each) and ~1.2 KiB of settings */
#define SES_LOOK_MS 250u
#define SES_REST_MS 2000u
#define SES_MOST_MS 15000u
#define SES_TRIES 3u                            /* writes failed one after another: no more, till the stick is in again */
#define SES_NONE 0xFFu
static const char *const SES_FILE[2] = {SES_DIR "/LAST A.TXT", SES_DIR "/LAST B.TXT"};
static const char *const SES_FX[NFXS] = {"FDBK", "TONE", "WOBBLE", "SIZE", "DAMP", "CRATE", "CDEPTH", "FRATE", "FDEPTH",
                                         "FFDBK"};   /* (st.fxs, in its order) */

static uint8_t ses_buf[SES_PAGE] __attribute__((aligned(4))) PLAT_POOL;   /* the page written, or read */
static FIL ses_f;
static struct {
    uint8_t live;                               /* a stick's library on: its session kept */
    uint8_t loading, writing, busy;             /* being put back; being written; a page's write under way */
    uint8_t newest, slot;                       /* the file with the session (SES_NONE: none yet); the one written */
    uint8_t failed;                             /* writes failed, one after another */
    uint32_t lba[2];                            /* where each file lies (0: not made, or not as it should be) */
    uint32_t num;                               /* the newest's number */
    uint32_t saved, seen, hash;                 /* the state's sums: as saved, as last looked at, as being written */
    uint32_t look_at, changed_at, dirty_at;     /* ms; (dirty_at: the first change not saved, | 1; 0 none) */
    uint32_t page;                              /* the next page written */
    uint32_t item, line_at, line_n, sum;        /* the text made: the next line, the one being copied, all so far's sum */
    uint32_t rd_at, rd_n;                       /* the page read: the next byte, its bytes */
    uint32_t deck_key[TP_DECKS];                /* (being put back) each deck's WAV (sk_key), 0 none; its place on the */
    uint8_t deck_tape[TP_DECKS];                /* session's rack, from 1 */
    uint32_t missing, back;                     /* WAVs left out; put back */
    uint32_t saves, t0;                         /* (counts, for the log and app_expect) */
    char gone[32];                              /* the first left out's label */
    char line[512];                             /* (a path is SK_AT + 256 at most) */
} ses;

static int ses_pump_on(void) { return ses.busy; }
static int ses_wants(void) { return ses.writing && !ses.busy; }

/* ------------------------------------------------------------------------------------------- the state --- */
static uint32_t ses_tape(uint32_t k)            /* deck k's tape, from 1 (0: none, or being emptied) */
{
    return eng.deck[k].loaded && !(st.going >> k & 1u) ? st.tape[k] + 1u : 0u;
}

static int32_t ses_micro(float x) { return (int32_t)(x * 1000000.0f + (x < 0.0f ? -0.5f : 0.5f)); }

static uint32_t ses_mix(uint32_t h, uint32_t v)
{
    h = (h ^ v) * 16777619u;
    return h ^ h >> 15;
}

static uint32_t ses_hash(void)
{
    uint32_t h = 2166136261u, k, i;
    for (k = 0; k < TP_DECKS; k++) {
        h = ses_mix(h, ses_tape(k));
        h = ses_mix(h, (uint32_t)st.speed[k]);
        h = ses_mix(h, st.mute[k]);
        h = ses_mix(h, (uint32_t)ses_micro(st.trim[k]));
        h = ses_mix(h, (uint32_t)ses_micro(st.lk_ratio[k]));
        for (i = 0; i < NS; i++)
            h = ses_mix(h, st.set[k][i]);
    }
    h = ses_mix(h, st.time_ms);
    for (i = 0; i < NFXS; i++)
        h = ses_mix(h, st.fxs[i]);
    h = ses_mix(h, st.lk);
    h = ses_mix(h, (uint32_t)st.lk_speed);
    h = ses_mix(h, rack_n);
    for (i = 0; i < rack_n; i++) {
        h = ses_mix(h, sk.key[i]);
        h = ses_mix(h, st.lstart[i]);
        h = ses_mix(h, st.lend[i]);
    }
    return h;
}

/* ------------------------------------------------------------------------------------- its text, written --- */
static uint32_t ses_num(uint32_t n, const char *w, int32_t v)   /* "w v " onto the line at n */
{
    n = cat(ses.line, n, sizeof ses.line, w);
    n = cat(ses.line, n, sizeof ses.line, v < 0 ? " -" : " ");
    n = cat_u(ses.line, n, sizeof ses.line, (uint32_t)(v < 0 ? -v : v));
    return cat(ses.line, n, sizeof ses.line, " ");
}

static void ses_line(void)                      /* the text's next line into ses.line (none left: empty) */
{
    uint32_t it = ses.item++, n = 0, i;
    ses.line[0] = 0;
    if (it == 0u) {
        n = cat(ses.line, n, sizeof ses.line, "FLUTTER SESSION 1\nNUMBER ");
        n = cat_u(ses.line, n, sizeof ses.line, ses.num + 1u);
    } else if (it <= TP_DECKS) {
        uint32_t k = it - 1u, r = ses_tape(k);
        n = ses_num(n, "DECK", (int32_t)it);
        n = ses_num(n, "TAPE", (int32_t)r);
        n = ses_num(n, "SPEED", st.speed[k]);
        n = ses_num(n, "TRIM", ses_micro(st.trim[k]));
        n = ses_num(n, "SHARE", ses_micro(st.lk_ratio[k]));
        n = ses_num(n, "MUTE", st.mute[k]);
        for (i = 0; i < NS; i++)
            n = ses_num(n, DIAL_NAME[i], st.set[k][i]);
    } else if (it == TP_DECKS + 1u) {
        n = cat(ses.line, n, sizeof ses.line, "FX ");
        n = ses_num(n, "TIME", st.time_ms);
        for (i = 0; i < NFXS; i++)
            n = ses_num(n, SES_FX[i], st.fxs[i]);
    } else if (it == TP_DECKS + 2u) {
        n = ses_num(n, "LOCK", st.lk);
        n = ses_num(n, "SPEED", st.lk_speed);
    } else if (it < TP_DECKS + 3u + rack_n) {
        uint32_t r = it - TP_DECKS - 3u;
        const char *at = sk_at(r), *f;
        if (!at)                                /* (its path not kept: sk_paths full, logged then) */
            n = cat(ses.line, n, sizeof ses.line, "LEFT OUT");
        else {
            n = ses_num(n, "TAPE", (int32_t)r + 1);
            for (i = 0; i < 3u; i++) {
                n = cat_u(ses.line, n, sizeof ses.line, i == 0u ? st.lstart[r] : i == 1u ? st.lend[r] : rack[r].len);
                n = cat(ses.line, n, sizeof ses.line, " ");
            }
            for (f = at; *f; f++)
                ;
            n = cat(ses.line, n, sizeof ses.line, at);
            n = cat(ses.line, n, sizeof ses.line, *at ? "/" : "");
            n = cat(ses.line, n, sizeof ses.line, f + 1);
        }
    } else if (it == TP_DECKS + 3u + rack_n) {
        n = cat(ses.line, n, sizeof ses.line, "END ");
        n = cat_u(ses.line, n, sizeof ses.line, ses.sum);
    } else {
        ses.line_n = 0;
        return;
    }
    ses.line_n = cat(ses.line, n, sizeof ses.line, "\n");
}

static uint32_t ses_fnv(uint32_t h, uint8_t b) { return (h ^ b) * 16777619u; }

static int ses_fill(void)                       /* the text's next page into ses_buf: 1, or 0 (more than fits: never) */
{
    uint32_t n = 0;
    while (n < SES_PAGE) {
        if (ses.line_at >= ses.line_n) {
            ses.line_at = 0;
            ses_line();
            if (!ses.line_n) {                  /* (after END: blank lines to the file's end) */
                while (n < SES_PAGE)
                    ses_buf[n++] = '\n';
                return 1;
            }
        }
        ses.sum = ses_fnv(ses.sum, (uint8_t)ses.line[ses.line_at]);   /* (END's own line reads it as it is begun) */
        ses_buf[n++] = (uint8_t)ses.line[ses.line_at++];
    }
    return ses.page + 1u < SES_PAGES;
}

/* file s made, or found as it should be (SES_SIZE, in one piece): where it lies in ses.lba: 0, or why not (FRESULT).
 * Through FatFs: nothing under way on the stick */
static FRESULT ses_where(uint32_t s, int make)
{
    uint32_t map[6], run = 0, base, csize;
    FRESULT fr, fc;
    ses.lba[s] = 0;
    if (make && (fr = f_mkdir(SES_DIR)) != FR_OK && fr != FR_EXIST)
        return fr;
    if ((fr = f_open(&sk_f, SES_FILE[s], make ? FA_CREATE_ALWAYS | FA_WRITE : FA_READ)) != FR_OK)
        return fr;
    if (make)
        fr = f_expand(&sk_f, (FSIZE_t)SES_SIZE, 1);
    else if (f_size(&sk_f) != (FSIZE_t)SES_SIZE)
        fr = FR_INVALID_OBJECT;
    map[0] = 6;
    sk_f.cltbl = map;
    if (fr == FR_OK)
        fr = f_lseek(&sk_f, CREATE_LINKMAP);
    base = (uint32_t)sk_f.obj.fs->database;
    csize = sk_f.obj.fs->csize;
    fc = f_close(&sk_f);
    if (fr == FR_OK)
        fr = fc;
    if (fr == FR_OK && map[0] == 4u) {
        uint32_t lba = mw_sector(map, base, csize, 0, &run);
        if (lba >= base && run >= SES_SIZE / 512u && lba + SES_SIZE / 512u <= plat_drive_sectors())
            ses.lba[s] = lba;
    }
    return fr != FR_OK ? fr : ses.lba[s] ? FR_OK : FR_INVALID_OBJECT;
}

static void ses_fail(const char *what, uint32_t why)   /* a write given up: tried again later, SES_TRIES times */
{
    ses.writing = 0;
    ses.failed++;
    dbg_log("session: %s (%u)%s", what, why, ses.failed >= SES_TRIES ? ": not kept, till the stick is in again" : "");
    if (ses.failed >= SES_TRIES)
        app_say("SESSION", "NOT SAVED");
    ses.dirty_at = ses.changed_at = plat_ms() | 1u;
}

static int ses_ready(uint32_t s)                /* file s there to write to (made, if it is not): 1, or 0 */
{
    FRESULT fr;
    if (ses.lba[s])
        return 1;
    sk_settle();
    if ((fr = ses_where(s, 1)) == FR_OK)
        return 1;
    ses_fail("its file not made", (uint32_t)fr);
    return 0;
}

/* (rack_put) a WAV about to go on the rack: both files made now, as the stick is being read anyway and, the first
 * time, no deck plays; not over the newest, if that one is not as it should be (it is, once the other is written) */
static void ses_make(void)
{
    uint32_t s;
    for (s = 0; s < 2u && ses.live && cfg.resume && ses.failed < SES_TRIES; s++)
        if (s != ses.newest && !ses_ready(s))
            return;
}

static void ses_begin(void)                     /* the state written from here (ses_pump) */
{
    uint32_t s = ses.newest == 0u ? 1u : 0u;
    if (!ses_ready(s))
        return;
    ses.slot = (uint8_t)s;
    ses.hash = ses_hash();
    ses.page = ses.item = ses.line_at = ses.line_n = 0;
    ses.sum = 2166136261u;
    ses.t0 = plat_ms();
    ses.writing = 1;
}

/* its turn on the stick (side_pump): its page under way ended, then the next begun (not in a pass in which the engine
 * asked for a page). The state changed meanwhile: given up and begun again once it rests (the other file is whole) */
static void ses_pump(void)
{
    uint32_t s;
    int r;
    if (ses.busy) {
        if ((r = sk.on && sk.tag == 3u ? sk_poll() : sk.ses_r) == 0)
            return;
        ses.busy = 0;
        if (!ses.writing)
            return;
        if (r < 0) {
            ses_fail("not written: page", ses.page);
            return;
        }
        if (++ses.page >= SES_PAGES) {
            ses.writing = 0;
            ses.newest = ses.slot;
            ses.num++;
            ses.saved = ses.hash;
            ses.dirty_at = ses.failed = 0;
            ses.saves++;
            dbg_log("session: saved (number %u, %u tape%s), in %u ms", ses.num, rack_n, rack_n == 1u ? "" : "s",
                    plat_ms() - ses.t0);
            return;
        }
    }
    if (!ses.writing || io_asked || pv_wants())
        return;
    if (ses_hash() != ses.hash) {
        ses.writing = 0;
        return;
    }
    s = ses.lba[ses.slot] + ses.page * (SES_PAGE / 512u);
    if (!ses.lba[ses.slot] || !ses_fill()) {
        ses_fail("more than its file holds: page", ses.page);
        return;
    }
    if (sk_write(s, SES_PAGE / 512u, ses_buf)) {
        ses_fail("not written: page", ses.page);
        return;
    }
    sk.tag = 3;
    ses.busy = 1;
}

/* ------------------------------------------------------------------------------------- its text, read --- */
static int ses_getc(void)                       /* ses_f's next byte, or -1 */
{
    UINT got = 0;
    if (ses.rd_at >= ses.rd_n) {
        if (f_read(&ses_f, ses_buf, SES_PAGE, &got) != FR_OK || !got)
            return -1;
        ses.rd_at = 0;
        ses.rd_n = got;
    }
    return ses_buf[ses.rd_at++];
}

static int ses_gets(void)                       /* its next line into ses.line, in ses.sum too: 1, or 0 (no more) */
{
    uint32_t n = 0;
    int c;
    while ((c = ses_getc()) >= 0) {
        ses.sum = ses_fnv(ses.sum, (uint8_t)c);
        if (c == '\n') {
            ses.line[n] = 0;
            return 1;
        }
        if (n >= sizeof ses.line - 1u)
            return 0;
        ses.line[n++] = (char)c;
    }
    return 0;
}

static int ses_word(const char **p, const char *w)   /* the word w at p: past it and its space, and 1 */
{
    const char *s = *p;
    while (*w && *s == *w)
        s++, w++;
    if (*w || (*s && *s != ' '))
        return 0;
    *p = *s ? s + 1 : s;
    return 1;
}

static int32_t ses_int(const char **p)          /* the number at p: past it and its space (no number: 0) */
{
    const char *s = *p;
    uint32_t v = 0;
    int neg = *s == '-';
    s += neg;
    while (*s >= '0' && *s <= '9')
        v = v * 10u + (uint32_t)(*s++ - '0');
    while (*s && *s != ' ')
        s++;
    *p = *s ? s + 1 : s;
    return neg ? -(int32_t)v : (int32_t)v;
}

static int ses_open(uint32_t s)
{
    ses.rd_at = ses.rd_n = 0;
    ses.sum = 2166136261u;
    return f_open(&ses_f, SES_FILE[s], FA_READ) == FR_OK;
}

static uint32_t ses_check(uint32_t s)           /* file s read through: its number, or 0 (none, or its sum wrong) */
{
    uint32_t num = 0, sum, i;
    const char *p;
    if (!ses_open(s))
        return 0;
    for (i = 0;; i++) {
        sum = ses.sum;
        if (!ses_gets())
            break;
        p = ses.line;
        if (!i && (!ses_word(&p, "FLUTTER") || !ses_word(&p, "SESSION") || ses_int(&p) != 1))
            break;
        if (i == 1u && ses_word(&p, "NUMBER"))
            num = (uint32_t)ses_int(&p);
        if (ses_word(&p, "END")) {
            f_close(&ses_f);
            return (uint32_t)ses_int(&p) == sum ? num : 0u;
        }
    }
    f_close(&ses_f);
    return 0;
}

static int32_t ses_in(const char **p, int32_t lo, int32_t hi) { return clamp(ses_int(p), lo, hi); }

static void ses_deck(const char *p)             /* DECK k's line */
{
    uint32_t k = (uint32_t)ses_int(&p) - 1u, i;
    if (k >= TP_DECKS)
        return;
    while (*p) {
        if (ses_word(&p, "TAPE"))
            ses.deck_tape[k] = (uint8_t)ses_in(&p, 0, RACK_MAX);
        else if (ses_word(&p, "SPEED"))
            st.speed[k] = (int16_t)ses_in(&p, -200, 200);
        else if (ses_word(&p, "TRIM"))
            st.trim[k] = (float)ses_in(&p, 0, 4000000) * 0.000001f;
        else if (ses_word(&p, "SHARE"))
            st.lk_ratio[k] = (float)ses_in(&p, -4000000, 4000000) * 0.000001f;
        else if (ses_word(&p, "MUTE"))
            st.mute[k] = (uint8_t)ses_in(&p, 0, 1);
        else {
            for (i = 0; i < NS && !ses_word(&p, DIAL_NAME[i]); i++)
                ;
            if (i < NS)
                st.set[k][i] = (uint8_t)ses_in(&p, 0, 100);
            else                                /* (a word not known, or its number) */
                ses_int(&p);
        }
    }
}

static void ses_fx(const char *p)               /* FX's line */
{
    uint32_t i;
    while (*p) {
        if (ses_word(&p, "TIME")) {
            st.time_ms = (uint16_t)ses_in(&p, 20, (int32_t)(fx_echo_max() * 1000.0f));
            continue;
        }
        for (i = 0; i < NFXS && !ses_word(&p, SES_FX[i]); i++)
            ;
        if (i < NFXS)
            st.fxs[i] = (uint8_t)ses_in(&p, 0, i ? 100 : 105);
        else
            ses_int(&p);
    }
}

static void ses_wav(const char *p)              /* TAPE r's line: its WAV onto the rack, its loop its own again */
{
    char at[SK_AT];
    uint32_t r = (uint32_t)ses_int(&p), a = (uint32_t)ses_int(&p), b = (uint32_t)ses_int(&p), len = (uint32_t)ses_int(&p);
    uint32_t i, cut = 0, k, key;
    const char *f, *why;
    for (i = 0; p[i]; i++)
        if (p[i] == '/')
            cut = i + 1u;
    f = p + cut;
    if (!*f || cut > SK_AT)
        return;
    for (i = 0; i + 1u < cut; i++)
        at[i] = p[i];
    at[i] = 0;
    key = sk_key(at, f);
    if (sk_find(key) < 0) {                     /* (on it already: put there by hand meanwhile) */
        if (!sk_wav_name(f) || (why = rack_take(at, f)) != 0) {
            if (!ses.missing++)
                sk_label(ses.gone, sk_wav_name(f) ? f : "?.wav");
            return;
        }
        i = rack_n - 1u;
        if (rack[i].len == len && b <= len && b > a && b - a >= TP_MIN_LOOP) {
            st.lstart[i] = a;
            st.lend[i] = b;
        }
    }
    ses.back++;
    for (k = 0; k < TP_DECKS; k++)
        if (ses.deck_tape[k] == r)
            ses.deck_key[k] = key;
}

static void ses_end(void)                       /* all read: the decks' tapes on them, paused; said */
{
    uint32_t k, n;
    char v[24];
    f_close(&ses_f);
    ses.loading = 0;
    st.lk_play = 0;
    for (k = 0; k < TP_DECKS; k++) {
        int r = ses.deck_key[k] ? sk_find(ses.deck_key[k]) : -1;
        if (r >= 0) {
            st.play[k] = 0;
            change_tape(k, (uint32_t)r);
        }
    }
    apply();
    ses.saved = ses.seen = ses_hash();
    ses.dirty_at = 0;
    dbg_log("session: number %u put back: %u tape%s, %u left out, in %u ms", ses.num, ses.back,
            ses.back == 1u ? "" : "s", ses.missing, plat_ms() - ses.t0);
    if (ses.missing) {
        n = cat_u(v, 0, sizeof v, ses.missing);
        cat(v, n, sizeof v, ses.missing == 1u ? " WAV NOT FOUND" : " WAVS NOT FOUND");
        app_say(v, ses.gone);
        ui.msg_until = plat_ms() + 4000u;
    } else {
        n = cat_u(v, 0, sizeof v, ses.back);
        cat(v, n, sizeof v, ses.back == 1u ? " TAPE" : " TAPES");
        app_say("SESSION BACK", v);
    }
    drv_library();
    ui.redraw = ui.redraw_head = ui.redraw_set = ui.redraw_lib = 1;
}

/* (lib_stick) a stick's library on, the rack empty: its session found and, RESUME SESSION on, put back from here */
static void ses_stick(void)
{
    uint32_t s, n[2], k;
    ses.writing = ses.busy = ses.loading = ses.failed = 0;
    ses.num = ses.missing = ses.back = 0;
    ses.newest = SES_NONE;
    for (s = 0; s < 2u; s++) {
        n[s] = ses_check(s);
        ses.lba[s] = 0;
        if (n[s])
            ses_where(s, 0);
    }
    if (n[0] || n[1]) {
        ses.newest = n[1] > n[0];
        ses.num = n[ses.newest];
    }
    ses.live = 1;
    ses.saved = ses.seen = ses_hash();
    ses.dirty_at = 0;
    ses.t0 = ses.look_at = plat_ms();
    if (ses.newest == SES_NONE || !cfg.resume || !ses_open(ses.newest))
        return;
    for (k = 0; k < TP_DECKS; k++)
        ses.deck_key[k] = ses.deck_tape[k] = 0;
    ses.loading = 1;
}

/* (lib_gone) the library going: a change not saved yet saved now, if the stick is still there */
static void ses_gone(void)
{
    if (!ses.live)
        return;
    if (ses.loading)
        f_close(&ses_f);
    else if (cfg.resume && plat_drive_state() == 1 && (rack_n || ses.newest != SES_NONE) && ses.failed < SES_TRIES &&
             (ses.writing || ses_hash() != ses.saved)) {
        sk_settle();
        io_asked = 0;
        if (!ses.writing || ses_hash() != ses.hash) {
            if (ses.busy)
                ses.writing = 0, ses_pump();    /* (the page under way, ended above, of no use) */
            ses_begin();
        }
        while (ses.writing) {
            ses_pump();
            sk_settle();
        }
    }
    sk_settle();
    ses.live = ses.loading = ses.writing = ses.busy = 0;
}

static void ses_tick(void)                      /* (main loop, each frame) being put back: on; else the state looked at */
{
    uint32_t now = plat_ms(), h, n;
    if (!ses.live)
        return;
    if (ses.loading) {
        if (plat_drive_state() != 1)            /* (pulled out: lib_gone's news on its way) */
            return;
        sk_settle();
        for (n = 0; n < 16u; n++) {
            const char *p = ses.line;
            if (!ses_gets() || ses_word(&p, "END")) {
                ses_end();
                return;
            }
            if (ses_word(&p, "DECK"))
                ses_deck(p);
            else if (ses_word(&p, "FX"))
                ses_fx(p);
            else if (ses_word(&p, "LOCK")) {
                st.lk = (uint8_t)ses_in(&p, 0, 1);
                if (ses_word(&p, "SPEED"))
                    st.lk_speed = (int16_t)ses_in(&p, -400, 400);   /* (lock_most) */
            } else if (ses_word(&p, "TAPE")) {
                ses_wav(p);
                break;                          /* (a WAV a frame: the screen and the keys go on) */
            }
        }
        return;
    }
    if (!cfg.resume || ses.writing || ses.failed >= SES_TRIES || now - ses.look_at < SES_LOOK_MS)
        return;
    ses.look_at = now;
    h = ses_hash();
    if (h == ses.saved || (!rack_n && ses.newest == SES_NONE)) {   /* (nothing on the rack yet: nothing to keep) */
        ses.seen = h;
        ses.dirty_at = 0;
        return;
    }
    if (h != ses.seen || !ses.dirty_at) {
        ses.seen = h;
        ses.changed_at = now;
        if (!ses.dirty_at)
            ses.dirty_at = now | 1u;
    }
    if (now - ses.changed_at >= SES_REST_MS || (int32_t)(now - ses.dirty_at) >= (int32_t)SES_MOST_MS)
        ses_begin();
}
