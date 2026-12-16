/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 flutter contributors */
/* The stick's library (docs/DESIGN.md §3, M2): its WAVs, in any folder, are master tapes, played where they are, and
 * /TAPES's are the tapes the FM-1 made (dub.c), played the same way. The library page (SAVE, app.c) lists a folder,
 * from the stick's top (sk_list_begin, sk_list_step: its entries read a few ms a pass of the main loop, then sorted,
 * folders first): its folders, its WAVs, and its other sound files (MP3, AIFF, FLAC..., which do not play: listed so
 * that choosing one says so). Nothing is read of a WAV till it is chosen: then it goes on the rack (sk_add: its header
 * read (wav.h) and where its clusters lie mapped (FatFs's fast seek, the maps one after another in sk.pool, in the
 * rack's order)), or comes off it (sk_remove); one refused says why and what to do (sk_probe: sk_hint). All through
 * FatFs, with nothing under way on the stick (sk_settle first). The engine's drive reads a
 * tape's pages through sk_start and sk_poll, never through FatFs: a page's frames are read off the stick in one piece
 * or a few (the sectors under them, into sk_stage, begun and polled: plat_drive_begin), and made into the engine's
 * mono int16 as they come (wav.h: two channels mixed, 24 bits cut to 16; past the tape's end, silence). A dub being
 * made reads its master the same way (SK_SRC, its map dub.c's) and writes its own pages (sk_write), as the session
 * does its file's (session.c); nothing else is written. Each tape's path is kept (sk_paths), for the session. The engine's drive has the tape with id i at sectors (RACK_MAX + 1 + i) * FL_LBA_GAP on (past the flash's
 * loops), each one taken the next id not on the rack, so a page cached of one taken off (or of another stick's) is not
 * taken for a later one's for SK_IDS takings.
 * Main loop only. Part of the unity build: app.c includes it, after the rack. */
#include "fatfs/ff.h"
#include "wav.h"

#define SK_MAP 32u                              /* a master's fast-seek map, words at most: up to 15 pieces */
#define SK_POOL 1024u                           /* the masters' maps, words (4 KiB): 7 pieces each on average */
#define SK_IDS (4095u - RACK_MAX)               /* the masters told apart: (RACK_MAX + 1 + SK_IDS - 1) * 2^20 < 2^32 */
#define SK_LEN_MAX (FL_LBA_GAP / TP_PAGE_SECTORS * TP_PAGE)   /* a master's samples, at most: its place's (~1.7 h) */
#define SK_PATHS 8192u                          /* the rack's files' paths, bytes: 128 each on average */
#define SK_NOPATH 0xFFFFu                       /* (sk.po: no room for it: the session leaves the tape out) */
#define SK_STAGE (9u * 512u)                    /* a read's sectors: a page's 4 KiB of mono 16-bit, however they fall */
#define SK_LIST 400u                            /* a folder's entries listed, at most */
#define SK_NAMES 8192u                          /* their names, bytes (each with its 0) */
#define SK_AT 160u                              /* the folder listed: its path under the stick's top, bytes at most */
#define SK_DIR 0x8000u                          /* (sl.off: the entry a folder) */
#define SK_OTHER 0x4000u                        /* (sl.off: the entry a sound file that is not a WAV) */
#define SK_OFF 0x1FFFu                          /* (sl.off: its name's place in sl.names, SK_NAMES at most) */
#define SK_SRC RACK_MAX                         /* (sk.w: the master a dub is being made of, dub.c's) */
#define SK_PRE (RACK_MAX + 1u)                  /* (sk.w: the WAV the library page plays, PLAY: preview.c's) */

static struct {
    uint32_t n;                                 /* tapes on the rack (app.c: the rack's, in its order) */
    uint32_t base, csize;                       /* the volume's first data sector, sectors a cluster */
    mw_info_t w[RACK_MAX + 2u];                 /* (and SK_SRC's, SK_PRE's) */
    uint16_t mo[RACK_MAX];                      /* each one's map: at sk.pool + mo (in the rack's order) */
    uint16_t id[RACK_MAX];                      /* its place on the engine's drive (sk_lba) */
    uint32_t key[RACK_MAX];                     /* its file (sk_key: its path from the top), the list's marks */
    char name[RACK_MAX][32];
    uint16_t po[RACK_MAX];                      /* its path: at sk_paths + po, its folder and its file, each with its 0
                                                 * (in the rack's order) */
    uint32_t paths_n;
    uint32_t pool[SK_POOL], pool_n;
    uint32_t next_id;
    const uint32_t *src_map, *pre_map;          /* SK_SRC's map (dub.c's), SK_PRE's (preview.c's) */
    /* the page under way (sk_start .. sk_poll), or a dub's page written (sk_write) */
    uint8_t on;                                 /* 1 a read under way, 2 a write */
    int8_t result;                              /* its end: 1 done, -1 failed */
    uint8_t tag;                                /* 1: it is the dub's (dub.c), 2 the preview's (preview.c), 3 the
                                                 * session's (session.c), whose end is kept apart in dub_r (pre_r,
                                                 * ses_r) too, for its poll after a settle */
    int8_t dub_r, pre_r, ses_r;
    uint32_t r, at, end, k, n_s, nsec;          /* the master; its next byte, the page's end; samples made, wanted;
                                                 * the read's sectors */
    int16_t *out;
    mw_carry_t c;
    uint32_t pages, reads, errors, us_max;      /* counts; the longest page, start to end */
    uint32_t t0p, f0;                           /* (the page's start; its first frame) */
#ifdef PLAT_HOST
    uint32_t ramp_ok, ramp_bad;                 /* (the simulator's test sticks' masters are ramps: frame i's sample
                                                 * (i * 7) & 0x7FFF; app_expect's sk_ramp_*. /TAPES's are not looked at) */
    uint8_t made[RACK_MAX + 2u];
#endif
} sk;

/* the folder listed (the library page): its folders and WAVs, folders first, each by name */
enum { SL_NONE, SL_READING, SL_DONE, SL_FAILED };
static struct {
    uint8_t state;                              /* SL_*: SL_FAILED, the folder would not open */
    char at[SK_AT];                             /* its path from the stick's top ("Loops", "Loops/Drums"; "": the top) */
    uint32_t n, more;                           /* entries listed; left out, the list full */
    uint16_t off[SK_LIST];                      /* each one's name: at names + (off & SK_OFF); SK_DIR: a folder;
                                                 * SK_OTHER: a sound file not a WAV */
    char names[SK_NAMES];
    uint32_t names_n, seen, t0, ms;             /* (entries looked at; when the listing began; the main loop's time) */
} sl;
static char sk_paths[SK_PATHS] PLAT_POOL;
static uint8_t sk_stage[SK_STAGE] __attribute__((aligned(4))) PLAT_POOL;
static FIL sk_f;
static DIR sk_d;
static char sk_path[sizeof PLAT_DRIVE_PATH + 2u * 256u];   /* a folder's path, then a file's */

static uint32_t sk_lba(uint32_t r) { return (RACK_MAX + 1u + sk.id[r]) * FL_LBA_GAP; }
static const uint32_t *sk_map(uint32_t r)
{
    return r == SK_SRC ? sk.src_map : r == SK_PRE ? sk.pre_map : sk.pool + sk.mo[r];
}
static const char *sl_name(uint32_t i) { return sl.names + (sl.off[i] & SK_OFF); }
static int sl_dir(uint32_t i) { return (sl.off[i] & SK_DIR) != 0u; }
static int sl_other(uint32_t i) { return (sl.off[i] & SK_OTHER) != 0u; }
static const char *sk_hint;                     /* what to do about the last refusal (sk_probe, sk_add, sk_why) */

static int sk_rd(void *ctx, uint32_t at, void *buf, uint32_t n)   /* mw_parse's reads: the file open in sk_f */
{
    UINT got = 0;
    (void)ctx;
    return f_lseek(&sk_f, (FSIZE_t)at) == FR_OK && f_read(&sk_f, buf, n, &got) == FR_OK && got == n ? 0 : -1;
}

static int sk_ext(const char *f, const char *e)  /* f ends ".e" (any case; e in lower case), and is more than that */
{
    uint32_t n = 0, m = 0, i;
    while (f[n])
        n++;
    while (e[m])
        m++;
    if (n < m + 2u || f[n - m - 1u] != '.')
        return 0;
    for (i = 0; i < m; i++)
        if ((f[n - m + i] | 32) != e[i])
            return 0;
    return 1;
}

static int sk_wav_name(const char *f)           /* a .wav (any case), not a computer's hidden companion ("._x.wav") */
{
    return f[0] != '.' && sk_ext(f, "wav");
}

static int sk_other_name(const char *f)         /* a sound file that is not a WAV: listed, so choosing it says so */
{
    static const char *const EXT[] = {"mp3", "aif", "aiff", "aifc", "flac", "ogg", "opus", "m4a", "aac", "wma"};
    uint32_t i;
    for (i = 0; f[0] != '.' && i < sizeof EXT / sizeof EXT[0]; i++)
        if (sk_ext(f, EXT[i]))
            return 1;
    return 0;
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
    while (n && i < cut && (f[n] & 0xC0) == 0x80)   /* (cut short: not in a character's bytes, UTF-8's) */
        n--;
    while (n && d[n - 1u] == ' ')
        n--;
    d[n] = 0;
}

/* <0, 0, >0: a sorts before b, with it, after it (case ignored; "." before the rest, so "Take.wav" comes before
 * "Take 2.wav") */
static int sk_cmp(const char *a, const char *b)
{
    for (;; a++, b++) {
        int x = *a >= 'a' && *a <= 'z' ? *a - 32 : *a == '.' ? 1 : *a;
        int y = *b >= 'a' && *b <= 'z' ? *b - 32 : *b == '.' ? 1 : *b;
        if (x != y || !x)
            return x - y;
    }
}

static uint32_t sk_key(const char *at, const char *name)   /* a file's key: its path from the top (FNV-1a, any case) */
{
    uint32_t h = 2166136261u, k;
    const char *s;
    for (k = 0; k < 2u; k++) {
        for (s = k ? name : at; *s; s++)
            h = (h ^ (uint32_t)(*s >= 'a' && *s <= 'z' ? *s - 32 : *s)) * 16777619u;
        h = (h ^ '/') * 16777619u;
    }
    return h;
}

static int sk_find(uint32_t key)                /* the rack's master that is this file: its index, or -1 */
{
    uint32_t r;
    for (r = 0; r < sk.n; r++)
        if (sk.key[r] == key)
            return (int)r;
    return -1;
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

static uint32_t sk_folder(const char *at)       /* sk_path: the folder at, from the top: its length (0: too long) */
{
    uint32_t n = sk_put(0, PLAT_DRIVE_PATH "/");
    return n ? sk_put(n, at) : 0u;
}

static uint32_t sk_file(const char *at, const char *f)   /* sk_path: file f in the folder at: its length (0: too long) */
{
    uint32_t n = sk_folder(at);
    if (n && *at)
        n = sk_put(n, "/");                     /* (the top's files: "1:/f", the folder's "1:/" already) */
    return n ? sk_put(n, f) : 0u;
}

static int sk_in_tapes(const char *at)          /* the folder at is /TAPES, or in it */
{
    return (at[0] | 32) == 't' && (at[1] | 32) == 'a' && (at[2] | 32) == 'p' && (at[3] | 32) == 'e' &&
           (at[4] | 32) == 's' && (!at[5] || at[5] == '/');
}

/* ------------------------------------------------------------------------------------------- the listing --- */
static void sk_list_stop(void)                  /* the listing called off (the stick gone) or dropped */
{
    if (sl.state == SL_READING)
        f_closedir(&sk_d);
    sl.state = SL_NONE;
    sl.n = sl.more = sl.names_n = 0;
}

/* the folder at (its path from the top; "": the top) listed from here (sk_list_step): 1 begun, or 0 (not opened:
 * logged) */
static int sk_list_begin(const char *at)
{
    uint32_t i;
    sk_list_stop();
    for (i = 0; at[i] && i < SK_AT - 1u; i++)
        sl.at[i] = at[i];
    sl.at[i] = 0;
    sl.seen = sl.ms = 0;
    sl.t0 = plat_ms();
    if (!sk_folder(sl.at) || f_opendir(&sk_d, sk_path) != FR_OK) {
        dbg_log("library: /%s not opened", sl.at);
        sl.state = SL_FAILED;
        return 0;
    }
    sl.state = SL_READING;
    return 1;
}

static int sl_before(uint16_t a, uint16_t b)    /* entry a sorts before entry b: folders first, then by name */
{
    if ((a ^ b) & SK_DIR)
        return (a & SK_DIR) != 0u;
    return sk_cmp(sl.names + (a & SK_OFF), sl.names + (b & SK_OFF)) < 0;
}

/* a step of the listing: its entries read for 4 ms at most. 0 still going; 1 done, sorted (folders first) and logged.
 * A folder over SK_LIST entries (or SK_NAMES of names) lists its first, the rest counted (sl.more) */
static int sk_list_step(void)
{
    static FILINFO fi;
    uint32_t t = plat_ms(), i, j, gap;
    if (sl.state != SL_READING)
        return 1;
    while (plat_ms() - t < 4u) {
        uint32_t len = 0;
        if (f_readdir(&sk_d, &fi) != FR_OK || !fi.fname[0]) {
            f_closedir(&sk_d);
            sl.state = SL_DONE;
            break;
        }
        sl.seen++;
        if (fi.fattrib & (AM_HID | AM_SYS) || fi.fname[0] == '.' ||
            (!(fi.fattrib & AM_DIR) && !sk_wav_name(fi.fname) && !sk_other_name(fi.fname)))
            continue;                           /* (hidden, the system's, or not a sound file) */
        while (fi.fname[len])
            len++;
        if (sl.n >= SK_LIST || sl.names_n + len + 1u > SK_NAMES) {
            sl.more++;
            continue;
        }
        sl.off[sl.n++] = (uint16_t)(sl.names_n | (fi.fattrib & AM_DIR ? SK_DIR : sk_wav_name(fi.fname) ? 0u : SK_OTHER));
        for (i = 0; i <= len; i++)
            sl.names[sl.names_n++] = fi.fname[i];
    }
    sl.ms += plat_ms() - t;
    if (sl.state == SL_READING)
        return 0;
    for (gap = sl.n / 2u; gap; gap /= 2u)       /* (Shell's sort, the gaps halved) */
        for (i = gap; i < sl.n; i++) {
            uint16_t v = sl.off[i];
            for (j = i; j >= gap && sl_before(v, sl.off[j - gap]); j -= gap)
                sl.off[j] = sl.off[j - gap];
            sl.off[j] = v;
        }
    for (i = j = gap = 0; i < sl.n; i++)
        j += sl_dir(i), gap += sl_other(i);
    dbg_log("library: /%s listed in %u ms of the main loop's, over %u ms: %u folder%s, %u WAV%s, %u other sound file%s "
            "(%u entries looked at%s)", sl.at, sl.ms, plat_ms() - sl.t0, j, j == 1u ? "" : "s", sl.n - j - gap,
            sl.n - j - gap == 1u ? "" : "s", gap, gap == 1u ? "" : "s", sl.seen,
            sl.more ? ", more left out: the list full" : "");
    return 1;
}

/* ------------------------------------------------------------------------------------ the rack's tapes --- */
static const char SK_PIECES[] = "IN TOO MANY PIECES";

static const char *sk_at(uint32_t r)            /* tape r's folder, from the top; its file's name after its 0 (0: not kept) */
{
    return sk.po[r] == SK_NOPATH ? 0 : sk_paths + sk.po[r];
}

static void sk_at_put(uint32_t r, const char *at, const char *f)   /* tape r's path kept, after the others' */
{
    uint32_t n = sk.paths_n, k;
    const char *s;
    sk.po[r] = SK_NOPATH;
    for (k = 0; k < 2u; k++)
        for (s = k ? f : at;; s++) {
            if (n >= SK_PATHS) {
                dbg_log("library: no room left for the path of %s: the session will leave it out", f);
                return;
            }
            sk_paths[n++] = *s;
            if (!*s)
                break;
        }
    sk.po[r] = (uint16_t)sk.paths_n;
    sk.paths_n = n;
}

static void sk_at_drop(uint32_t r)              /* tape r's path gone, the ones after it moved down */
{
    uint32_t a = sk.po[r], b, i;
    if (a == SK_NOPATH)
        return;
    for (b = a; sk_paths[b]; b++)
        ;
    for (b++; sk_paths[b]; b++)
        ;
    b++;
    for (i = b; i < sk.paths_n; i++)
        sk_paths[i - (b - a)] = sk_paths[i];
    sk.paths_n -= b - a;
    for (i = 0; i < sk.n; i++)
        if (sk.po[i] != SK_NOPATH && sk.po[i] > a)
            sk.po[i] = (uint16_t)(sk.po[i] - (b - a));
}

static const char *sk_no(const char *why, const char *hint)   /* a refusal: why (its few words), and what to do */
{
    sk_hint = hint;
    return why;
}

/* why mw_parse refused a WAV, for the screen, and what to do (sk_hint) */
static const char *sk_why(int e, const mw_info_t *w)
{
    static const char PCM[] = "CONVERT IT TO A PCM WAV", DEPTH[] = "SAVE IT AS 16 OR 24-BIT PCM";
    if (e == MW_E_NOTWAV)
        return sk_no("NOT A WAV INSIDE", "SAVE IT AGAIN AS A WAV");
    if (e == MW_E_NODATA)
        return sk_no("NO SAMPLES IN IT", "IT MAY HAVE BEEN CUT SHORT");
    if (e != MW_E_FORMAT)
        return sk_no("NOT READ", "TRY IT AGAIN, OR THE STICK");
    if (w->tag == 0x55u || w->tag == 0x50u)     /* (MPEG layer 3; layers 1 and 2) */
        return sk_no("MP3 INSIDE THE WAV", PCM);
    if (w->tag == 3u)
        return sk_no(w->bits == 64u ? "64-BIT FLOAT" : "32-BIT FLOAT", DEPTH);
    if (w->tag != 1u)
        return sk_no(w->tag == 2u || w->tag == 0x11u ? "COMPRESSED (ADPCM)" : w->tag ? "NOT PCM" : "ITS FORMAT NOT READ",
                     PCM);
    if (w->bits != 16u && w->bits != 24u)
        return sk_no(w->bits == 8u ? "8-BIT" : w->bits == 32u ? "32-BIT" : "ITS BIT DEPTH", DEPTH);
    if (w->ch != 1u && w->ch != 2u)
        return sk_no("OVER 2 CHANNELS", "SAVE IT AS MONO OR STEREO");
    if (w->rate < 8000u)
        return sk_no("UNDER 8 KHZ", "SAVE IT AT 8 KHZ OR MORE");
    if (w->rate > 192000u)
        return sk_no("OVER 192 KHZ", "SAVE IT AT 192 KHZ OR LESS");
    return sk_no("ITS FORMAT NOT READ", PCM);
}

/* WAV f in the folder at opened: its header into w, where its clusters lie into m (room words at most: FatFs's fast
 * seek), then closed. 0, or why not (for the screen: a few words, and what to do in sk_hint; the log has the rest;
 * FR_NOT_ENOUGH_CORE's words wanted in m[0]). A file in too many pieces for m is still read for its format, which
 * says more (an MP3 inside a WAV is not made playable by a dub) */
static const char *sk_probe(const char *at, const char *f, uint32_t *m, uint32_t room, mw_info_t *w)
{
    FRESULT fr;
    int e;
    sk_hint = "";
    if (room < 4u) {
        dbg_log("library: %s: no room left for where it lies (the maps take it all)", f);
        return sk_no("NO ROOM FOR ITS MAP", "TAKE A TAPE OFF THE RACK");
    }
    if (!sk_file(at, f)) {
        dbg_log("library: %s: its path too long", f);
        return sk_no("ITS PATH TOO LONG", "MOVE IT UP A FOLDER OR TWO");
    }
    if (f_open(&sk_f, sk_path, FA_READ) != FR_OK) {
        dbg_log("library: %s: not opened", f);
        return sk_no("NOT OPENED", "TRY IT AGAIN, OR THE STICK");
    }
#if FF_FS_EXFAT
    if (f_size(&sk_f) > 0xFFFFFFFFu) {          /* (over 4 GiB: exFAT's; not taken) */
        f_close(&sk_f);
        dbg_log("library: %s: over 4 GiB", f);
        return sk_no("OVER 4 GB", "CUT IT INTO SHORTER FILES");
    }
#endif
    m[0] = room;
    sk_f.cltbl = m;
    fr = f_lseek(&sk_f, CREATE_LINKMAP);        /* (where its clusters lie: the streamer's, and the reads below) */
    if (fr != FR_OK && fr != FR_NOT_ENOUGH_CORE) {
        f_close(&sk_f);
        dbg_log("library: %s: its clusters not mapped", f);
        return sk_no("NOT READ", "TRY IT AGAIN, OR THE STICK");
    }
    if (fr == FR_NOT_ENOUGH_CORE)
        sk_f.cltbl = 0;                         /* (its header read without the map: FatFs walks its chain) */
    e = mw_parse(sk_rd, 0, (uint32_t)f_size(&sk_f), w);
    sk.base = (uint32_t)sk_f.obj.fs->database;
    sk.csize = sk_f.obj.fs->csize;
    f_close(&sk_f);
    if (e) {
        dbg_log("library: %s: %s (its format %04x, %u-bit, %u channel%s, %u Hz)", f, sk_what(e), w->tag, w->bits, w->ch,
                w->ch == 1u ? "" : "s", w->rate);
        return sk_why(e, w);
    }
    if (fr == FR_NOT_ENOUGH_CORE) {
        dbg_log("library: %s: in %u pieces on the stick, its map %u words: %u here", f, (m[0] - 2u) / 2u, m[0], room);
        return sk_no(SK_PIECES, "HOLD REC FOR A DUB THAT PLAYS");
    }
    if (w->len > SK_LEN_MAX) {
        dbg_log("library: %s: only its first %u minutes taken", f, SK_LEN_MAX / w->rate / 60u);
        w->len = SK_LEN_MAX;
    }
    return 0;
}

/* WAV f in the folder at taken: its header, map and label, the next tape on the rack (sk.n). 0, or why not */
static const char *sk_add(const char *at, const char *f)
{
    uint32_t r = sk.n, room = SK_POOL - sk.pool_n, *m = sk.pool + sk.pool_n, k;
    const char *why;
    if (r >= RACK_MAX)
        return sk_no("THE RACK IS FULL", "REC ON A TAPE ON IT TAKES IT OFF");
    if ((why = sk_probe(at, f, m, room < SK_MAP ? room : SK_MAP, &sk.w[r])) != 0) {
        if (why != SK_PIECES)
            return why;
        if (m[0] <= SK_MAP)                     /* (for the room left in the pool, not for the rack) */
            return sk_no("NO ROOM FOR ITS MAP", "TAKE A TAPE OFF THE RACK");
        dbg_log("library: %s: a tape on the rack is in %u pieces at most (a dub of it, REC held, is in one)", f,
                (SK_MAP - 2u) / 2u);
        return why;
    }
    for (k = 0; k < sk.n; k++)                  /* the next id not on the rack */
        if (sk.id[k] == sk.next_id) {
            sk.next_id = (sk.next_id + 1u) % SK_IDS;
            k = (uint32_t)-1;
        }
    sk.id[r] = (uint16_t)sk.next_id;
    sk.next_id = (sk.next_id + 1u) % SK_IDS;
    sk.mo[r] = (uint16_t)sk.pool_n;
    sk.pool_n += m[0];                          /* (FatFs: the words it used) */
    sk.key[r] = sk_key(at, f);
    sk_label(sk.name[r], f);
    sk_at_put(r, at, f);
#ifdef PLAT_HOST
    sk.made[r] = (uint8_t)sk_in_tapes(at);
#endif
    sk.n++;
    {
        const mw_info_t *w = &sk.w[r];
        char a[12];
        uint32_t pieces = 0;
        for (k = 1; m[k]; k += 2u)
            pieces++;
        dbg_log("library: \"%s/%s\" on the rack (%u of %u): %u-bit %s %u Hz, %s s, %u piece%s%s; the maps %u words of "
                "%u", at, f, r + 1u, sk.n, w->bits, w->ch == 1u ? "mono" : "stereo", w->rate,
                dbg_c2((int32_t)(w->len / (w->rate / 100u)), a), pieces, pieces == 1u ? "" : "s",
                w->loop[1] ? ", its own loop" : "", sk.pool_n, SK_POOL);
    }
    return 0;
}

/* tape r off the rack: the ones after it one place down, their maps with them (nothing under way on the stick) */
static void sk_remove(uint32_t r)
{
    uint32_t i, len;
    if (r >= sk.n)
        return;
    len = (r + 1u < sk.n ? sk.mo[r + 1u] : sk.pool_n) - sk.mo[r];
    for (i = sk.mo[r]; i + len < sk.pool_n; i++)
        sk.pool[i] = sk.pool[i + len];
    sk.pool_n -= len;
    sk_at_drop(r);
    for (i = r; i + 1u < sk.n; i++) {
        sk.po[i] = sk.po[i + 1u];
        __builtin_memcpy(&sk.w[i], &sk.w[i + 1u], sizeof sk.w[i]);
        __builtin_memcpy(sk.name[i], sk.name[i + 1u], sizeof sk.name[i]);
        sk.mo[i] = (uint16_t)(sk.mo[i + 1u] - len);
        sk.id[i] = sk.id[i + 1u];
        sk.key[i] = sk.key[i + 1u];
#ifdef PLAT_HOST
        sk.made[i] = sk.made[i + 1u];
#endif
    }
    sk.n--;
}

static void sk_clear(void) { sk.n = sk.pool_n = sk.paths_n = 0; }   /* the rack's tapes all off */

/* ---------------------------------------------------------------------------------------- their pages --- */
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

/* tape r's page pg begun (SK_SRC: the dub's master's; SK_PRE: the preview's WAV's): into out, or (out 0) its frames
 * to sk_sink as they come (EDIT's waveform). 0, or -1 */
static void (*sk_sink)(uint32_t at, int32_t s); /* (app.c's: frame at of the master, its sample) */
static int sk_page(uint32_t r, uint32_t pg, int16_t *out)
{
    uint32_t f0 = pg * TP_PAGE, f1, i;
    const mw_info_t *w = &sk.w[r];
    if (sk.on || (r >= sk.n && r < SK_SRC) || r > SK_PRE || f0 >= w->len || (!out && !sk_sink))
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
    sk.tag = 0;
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

/* tp_io_t's start, for a tape's page (n sectors at lba of the engine's drive, into buf): 0 begun, -1 not (a write: the
 * tapes are not written yet, M4; one under way) */
static int sk_start(int write, uint32_t lba, uint32_t n, void *buf)
{
    uint32_t idx = lba / FL_LBA_GAP, off = lba % FL_LBA_GAP, r;
    if (write || !buf || n != TP_PAGE_SECTORS || off % TP_PAGE_SECTORS || idx < RACK_MAX + 1u)
        return -1;
    for (r = 0; r < sk.n && RACK_MAX + 1u + sk.id[r] != idx; r++)   /* (the master with that id; none: refused) */
        ;
    return r < sk.n ? sk_page(r, off / TP_PAGE_SECTORS, (int16_t *)buf) : -1;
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

static void sk_end(int8_t r)                    /* the transfer under way ended: r (1 done, -1 failed), its owner's too */
{
    sk.on = 0;
    sk.result = r;
    if (sk.tag == 1u)
        sk.dub_r = r;
    else if (sk.tag == 2u)
        sk.pre_r = r;
    else if (sk.tag == 3u)
        sk.ses_r = r;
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
    if (sk.on == 2u) {                          /* (a dub's page written) */
        sk_end(1);
        return 1;
    }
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
    sk_end(1);
    sk.pages += sk.out != 0;
#ifdef PLAT_HOST
    if (sk.out && !sk.made[sk.r]) {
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
    sk_end(-1);
    sk.errors++;
    return -1;
}

/* n sectors from buf written at sector s of the stick, begun (a dub's page, dub.c, or the session's, session.c, which
 * marks it its own: within its file): 0, or -1. Polled by sk_poll, as a read is */
static int sk_write(uint32_t s, uint32_t n, const void *buf)
{
    if (sk.on || plat_drive_begin(1, s, n, (void *)buf)) {
        sk.errors += !sk.on;
        return -1;
    }
    sk.on = 2;
    sk.tag = 1;
    return 0;
}

static void sk_settle(void)                     /* a page under way: let end (the stick gone, its end comes at once) */
{
    while (sk.on && !sk_poll())
        ;
}
