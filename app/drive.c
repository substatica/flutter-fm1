/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 flutter contributors */
/* The stick's probe (docs/DESIGN.md §3, M1's first stage). The settings page's USB PORT row makes the port a host
 * (STICK, or STICK + TEST) or a device again (COMPUTER). It is never saved: every start is a device, so the FM-1 can
 * always be updated. A stick found is named, sized and mounted; then on STICK the rack is its library's at once (empty,
 * till SAVE's page puts WAVs on it: lib_stick, M2), and on STICK + TEST its top is listed and its speed measured
 * first:
 *   - raw reads of 512 B, 4 KiB (a page) and 16 KiB a command, from five places 4 MiB apart. The 4 KiB reads go
 *     three times: first with their packets moved by the main loop (as felucca-bsp's first stage did), then, as in
 *     every other phase, by USB0's interrupt (its second stage), to compare; and then begun and left going
 *     (plat_drive_begin), polled from the streamer's pump (stream_pump: each pass of the main loop and between the
 *     screen's strips) as a tape's streamer will, the next begun as soon as one ends. That phase logs too how long the
 *     main loop spent in its calls, and checks its last three pages against plain reads of them;
 *   - 4 KiB and then 16 KiB writes into a scratch file, /FLUTTER.TMP (1 MiB, made contiguous first);
 *   - that file read back in 16 KiB and checked byte for byte, then deleted.
 * A stick's start is logged step by step (plat_drive_trace), and one that will not start is tried again, slowly
 * (felucca-bsp's second way: a NODRIVE, "another way next"), so a stick that fails says where.
 * Turned between STICK and STICK + TEST with a stick in, the test begins (its tapes off the rack until it ends) or
 * stops (the rack its library's again, empty). Nothing else on the stick is written (but dubs, dub.c, in /TAPES): its
 * WAVs are only read. Each command is timed, and each phase
 * logs its rate, its mean and longest command, and how long the commands took (a histogram). A command blocks until
 * the stick answers (but the begun ones), so a pass of the main loop runs commands for DRV_SLICE_MS and leaves the
 * rest to the screen and the streamer. While the port is a host there is no serial log: its lines wait in the ring,
 * which tools/flutter_log.py prints once the port is a device again and the computer opens it.
 * Main loop only. Part of the unity build: app.c includes it, after the UI's state. */
#include "fatfs/ff.h"

#define DRV_BUF (16u * 1024u)                   /* the largest command's bytes (pool, docs/DESIGN.md §5) */
#define DRV_SLICE_MS 8u                         /* a pass of the main loop's commands (at least one) */
#define DRV_FILE "/FLUTTER.TMP"
#define DRV_APART 8192u                         /* sectors between the raw reads' places: 4 MiB */
#define DRV_NB 8u                               /* the histogram's buckets: under 1, 2, 5, 10, 20, 50, 100 ms, more */
static uint8_t drv_buf[DRV_BUF] __attribute__((aligned(4))) PLAT_POOL;

enum { DP_IDLE, DP_LIST, DP_R512, DP_R4KM, DP_R4K, DP_S4K, DP_R16K, DP_W4K, DP_W16K, DP_BACK, DP_DONE };
static const char *const DP_NAME[DP_DONE] = {"", "list", "read 512 B", "read 4 KiB (main loop)", "read 4 KiB",
                                             "read 4 KiB (begun, polled)", "read 16 KiB", "write 4 KiB", "write 16 KiB",
                                             "read back 16 KiB"};
static const uint32_t DP_SIZE[DP_DONE] = {0, 0, 512u, 4096u, 4096u, 4096u, 16384u, 4096u, 16384u, 16384u};
static const uint32_t DP_COUNT[DP_DONE] = {0, 0, 256u, 128u, 128u, 256u, 64u, 128u, 32u, 64u};   /* (the file: 512 +
                                                                                               * 512 KiB) */
static const uint8_t DRV_MS[DRV_NB - 1u] = {1, 2, 5, 10, 20, 50, 100};

static struct {
    uint8_t on;                                 /* the row: 0 COMPUTER, 1 STICK, 2 STICK + TEST */
    uint8_t phase;                              /* DP_* */
    uint8_t mounted, f_open;
    char status[26];                            /* the row's line */
    uint32_t sectors, lba;                      /* the stick's; a raw read's next sector */
    uint32_t i, ticks, max, hist[DRV_NB];       /* the phase's commands done, their ticks, the longest, by length */
    uint32_t kbs[DP_DONE];                      /* each phase's KiB/s */
    uint32_t bad;                               /* read back: the first byte wrong, + 1 (0: none) */
    uint32_t ft;                                /* a started stick's failure: its trace's events logged so far */
    uint8_t begun, sbad;                        /* DP_S4K: a read begun, not yet ended; a page read wrong */
    uint32_t t_begun, in_calls, polls, t_phase; /* ticks: when it was begun, the phase's in its calls; its polls; ms */
} drv;
static FIL drv_f;

static void drv_say(const char *s)              /* the row's line (a moment's message is app_say's) */
{
    uint32_t i;
    for (i = 0; s[i] && i < sizeof drv.status - 1u; i++)
        drv.status[i] = s[i];
    drv.status[i] = 0;
    ui.redraw_cfg = ui.redraw_lib = 1;
}

static uint8_t drv_byte(uint32_t o) { return (uint8_t)(o * 7u + (o >> 9) * 31u + 0x5Au); }   /* the file's pattern */

static void drv_close(int remove)               /* the scratch file closed, and gone if it can be */
{
    if (drv.f_open) {
        f_close(&drv_f);
        drv.f_open = 0;
        if (remove && plat_drive_state() == 1)
            f_unlink(PLAT_DRIVE_PATH DRV_FILE);
    }
}

static void drv_settle(void)                    /* a read begun: waited for (drv_buf is its until it ends) */
{
    if (drv.begun)
        while (plat_drive_poll() == 0)
            ;
    drv.begun = 0;
}

static void drv_stop(void)                      /* the test stopped, the stick unmounted, its tapes off the rack */
{
    drv_settle();
    lib_gone();
    plat_drive_irq(1);
    drv_close(1);
    if (drv.mounted)
        plat_drive_stop();
    drv.mounted = 0;
    drv.phase = DP_IDLE;
}

static void drv_phase(uint32_t p);
static void drv_ready(void);

static void drv_switch(int on)                  /* the row: the port a host for a stick (tested or not), or a device */
{
    if (on == drv.on)
        return;
    if (!on == !drv.on) {                       /* STICK <-> STICK + TEST: the port stays a host */
        drv.on = (uint8_t)on;
        if (!drv.mounted)
            return;
        if (on == 2) {                          /* the stick in: its test now, its tapes off the rack */
            lib_gone();
            drv.bad = drv.sbad = 0;
            drv_say("Testing its speed");
            drv_phase(DP_LIST);
        } else {
            if (drv.phase != DP_IDLE && drv.phase != DP_DONE) {
                drv_settle();
                plat_drive_irq(1);
                drv_close(1);
                dbg_log("stick test: stopped");
            }
            drv.phase = DP_IDLE;
            drv_ready();
        }
        return;
    }
    drv_stop();
    drv.on = (uint8_t)on;
    dbg_log("USB port: %s", on ? "a host, for a stick (this log waits here until the port is a device again)"
                               : "a device again");
    plat_usb_host(on);
    drv_say(on ? "Looking for a stick" : "A computer's");
}

static void drv_phase(uint32_t p)               /* the next phase, its counts from zero */
{
    uint32_t k, c[16];
    plat_drive_irq(p != DP_R4KM);               /* (the packets moved by the main loop in that phase alone, to compare) */
    plat_drive_timing(c);                       /* (its packets' times from here: the files' own calls left out) */
    drv.phase = (uint8_t)p;
    drv.i = drv.ticks = drv.max = drv.in_calls = drv.polls = 0;
    drv.t_phase = plat_ms();
    for (k = 0; k < DRV_NB; k++)
        drv.hist[k] = 0;
    if (p >= DP_R512 && p <= DP_R16K) {         /* raw reads: their own place on the stick (the start, if it is small) */
        drv.lba = (p - DP_R512) * DRV_APART;
        if (drv.lba + DP_COUNT[p] * (DP_SIZE[p] / 512u) > drv.sectors)
            drv.lba = 0;
    }
}

static void drv_ft_log(void);

static void drv_fail(const char *what)
{
    drv_settle();
    dbg_log("stick test, %s: failed after %u commands (%s); stopped", DP_NAME[drv.phase], drv.i, what);
    plat_drive_irq(1);
    drv_ft_log();
    app_say("STICK TEST", "FAILED");
    drv_say("Test failed: see the log");
    drv_close(1);
    drv.phase = DP_IDLE;
}

/* the stick's top listed: the first dozen by name and size, then how many and how big (its WAVs are never written),
 * and its file system */
static void drv_list(void)
{
    static DIR d;
    static FILINFO fi;
    uint32_t n = 0, kb = 0, t, cb;
    if (f_opendir(&d, PLAT_DRIVE_PATH "/") != FR_OK) {
        dbg_log("stick: its top not opened");
        return;
    }
    t = d.obj.fs->fs_type;                      /* (f_closedir lets go of d.obj.fs) */
    cb = (uint32_t)d.obj.fs->csize << 9;
    while (n < 1000u && f_readdir(&d, &fi) == FR_OK && fi.fname[0]) {
        if (n < 12u)
            dbg_log("stick /: %s%s, %u KiB", fi.fname, fi.fattrib & AM_DIR ? "/" : "", (uint32_t)(fi.fsize >> 10));
        kb += (uint32_t)(fi.fsize >> 10);
        n++;
    }
    f_closedir(&d);
    dbg_log("stick /: %u entries, %u KiB; %s, clusters of %u B", n, kb,
            t == FS_EXFAT ? "exFAT" : t == FS_FAT32 ? "FAT32" : t == FS_FAT16 ? "FAT16" : "FAT12", cb);
}

/* The stick's start, step by step (plat_drive_trace: felucca-bsp's events, as usb_host.c describes them), into the log:
 * a step repeated at once (a stick not ready yet) said once, with how many more. Their results: a command's packet's
 * (-2 stalled, -3 no answer, -4 timed out), a control request's (-1 no answer, -2 refused, -3 timed out) */
static const char *drv_pkt(int r) { return r == -2 ? "stalled" : r == -3 ? "no answer" : r == -4 ? "timed out" : "?"; }
static const char *drv_ctl(int r)
{
    return r == -1 ? "no answer" : r == -2 ? "refused" : r == -3 ? "timed out" : r == 0 ? "answered nothing" : "?";
}
static const char *drv_op(uint32_t op)
{
    return op == 0x12u ? "INQUIRY" : op == 0x00u ? "TEST UNIT READY" : op == 0x03u ? "REQUEST SENSE" :
           op == 0x25u ? "READ CAPACITY" : op == 0x28u ? "READ" : op == 0x2Au ? "WRITE" : "a command";
}
static void drv_event(uint32_t w0, uint32_t w1)
{
    static const char *const WAY[2] = {"as PHREAK's reader, at once", "as PHREAK's reader, slowly"};
    static const char *const WHY[5] = {"started", "INQUIRY never answered", "never ready", "READ CAPACITY failed",
                                       "not 512-byte sectors"};
    uint32_t op = w0 >> 24, st = w0 >> 16 & 0xFFu, c = w0 & 0xFFu, ms = w1 >> 16, n = w1 & 0xFFFFu;
    int r = (int8_t)(w0 >> 8 & 0xFFu);
    switch (op) {
    case 0xE0:
        if (r < 0)
            dbg_log("USB host: device descriptor%s %s", st ? " (on the hub)" : "", drv_ctl(r));
        else
            dbg_log("USB host: device descriptor%s, %u bytes: class %u, EP0 %u B", st ? " (on the hub)" : "", (uint32_t)r,
                    c, ms);
        break;
    case 0xE1:
        dbg_log("USB host: SET_ADDRESS %u %s", st, r < 0 ? drv_ctl(r) : "done");
        break;
    case 0xE2:
        if (r < 0)
            dbg_log("USB host: configuration descriptor (%s) %s", st ? "all" : "its head", drv_ctl(r));
        else
            dbg_log("USB host: configuration descriptor (%s), %u bytes", st ? "all" : "its head", n);
        break;
    case 0xE3:
        if (n)
            dbg_log("USB host: %u interface(s), the first %02x/%02x/%02x; a stick's: bulk IN %u, OUT %u", (uint32_t)r, c,
                    ms >> 8, ms & 0xFFu, n >> 8, n & 0xFFu);
        else
            dbg_log("USB host: %u interface(s), the first %02x/%02x/%02x; none a stick's (08/06/50, bulk IN and OUT)",
                    (uint32_t)r, c, ms >> 8, ms & 0xFFu);
        break;
    case 0xE4:
        dbg_log("USB host: SET_CONFIGURATION %s", r < 0 ? drv_ctl(r) : "done");
        break;
    case 0xF0:
        dbg_log("stick start, way %u (%s): address %u, hub port %u, interface %u, bulk IN %u (%u B), OUT %u (%u B)",
                st, st < 2u ? WAY[st] : "?", n >> 8, n & 0xFFu, (uint32_t)r & 0xFFu, c >> 4, ms >> 8, c & 15u, ms & 0xFFu);
        break;
    case 0xF1:
        dbg_log("stick: EP0 %u B, configuration %u", st, (uint32_t)r & 0xFFu);
        break;
    case 0xFE:
        if (r > 0)
            dbg_log("stick: GET MAX LUN, %u LUN(s)", c + 1u);
        else
            dbg_log("stick: GET MAX LUN %s", drv_ctl(r));
        break;
    case 0xFD:
        if (!st)
            dbg_log("stick: reset recovery done");
        else
            dbg_log("stick: reset recovery, %s %s", st == 1u ? "the reset" : st == 2u ? "IN's halt cleared" :
                    "OUT's halt cleared", drv_ctl(r));
        break;
    case 0xFC:
        dbg_log("stick: EP%u timed out: CSR %02x %02x, TYPE %02x, INTERVAL %u, FADDR %u, DEVCTL %02x", st,
                (uint32_t)r & 0xFFu, c, ms >> 8, ms & 0xFFu, n >> 8, n & 0xFFu);
        break;
    case 0xFB:
        dbg_log("stick: and MAXP %02x, RXCOUNT %u, POWER %02x, CON0 %04x%04x", st, (uint32_t)r & 0xFFu, c, ms, n);
        break;
    case 0xF8: {                                /* the bus's events (INTRUSB) since the last, and its frames */
        static const char *const EV[8] = {"suspend", "resume", "babble", "SOF", "connect", "disconnect",
                                          "session request", "VBUS error"};
        static const char *const AT[4] = {"after the first reset", "at a failure", "at the start's end", "when gone"};
        char t[80];
        uint32_t k, at = 0;
        t[0] = 0;
        for (k = 0; k < 8u; k++)
            if ((uint32_t)r & 1u << k) {
                const char *q = EV[k];
                if (at && at < sizeof t - 2u)
                    t[at++] = ' ';
                while (*q && at < sizeof t - 1u)
                    t[at++] = *q++;
                t[at] = 0;
            }
        dbg_log("USB host: the bus %s: %s; %u frames in 3 ms, line %u, frame %u", st < 4u ? AT[st] : "?",
                at ? t : "no events", c, ms, n);
        break;
    }
    case 0xF7:
        if (st == 1u)
            dbg_log("stick: USB0's interrupt came (%u in %u ms): it moves the commands' packets", n, ms);
        else
            dbg_log("stick: USB0's interrupt did not come in %u ms: the main loop moves the commands' packets", ms);
        break;
    case 0xF9:
        dbg_log("stick: a failure, %u s after its start, in command %u", ms, n);
        break;
    case 0xFA:
        dbg_log("stick: gone (%s), %u s after its start: DEVCTL %02x, FADDR %u, line %u", st == 1u ? "the line quiet" :
                st == 2u ? "its hub port changed" : "reset recovery refused", ms, (uint32_t)r & 0xFFu, c, n);
        break;
    case 0xFF:
        if ((st & 0x7Fu) == 4u)
            dbg_log("stick start: %s (%u) after %u ms", WHY[4], n, ms);
        else
            dbg_log("stick start: %s after %u ms%s, sense %x/%02x/%02x%s", (st & 0x7Fu) < 5u ? WHY[st & 0x7Fu] : "?",
                    ms, r < 0 ? " (the transport failed)" : "", c, n >> 8, n & 0xFFu,
                    st & 0x80u ? "; another way next" : "");
        break;
    default:
        if (!st)
            dbg_log("stick: %s %s, %u ms, %u bytes", drv_op(op), r ? "failed" : "passed", ms, n);
        else if (st == 4u)
            dbg_log("stick: %s, %s after %u ms", drv_op(op), r == -5 ? "a status not a CSW" : r == -6 ?
                    "another command's CSW" : "a phase error", ms);
        else
            dbg_log("stick: %s, %s %s after %u ms (CSR %02x, %u bytes of data)", drv_op(op),
                    st == 1u ? "its CBW" : st == 2u ? "its data" : "its CSW", r >= 0 ? "short" : drv_pkt(r), ms, c, n);
        break;
    }
}

static int drv_trace_from(uint32_t from)        /* the trace's steps from `from` logged: 1 if another way is next */
{
    const uint32_t *ev;
    uint32_t n = plat_drive_trace(&ev), i, k;
    for (i = from; i < n; i = k) {
        drv_event(ev[2u * i], ev[2u * i + 1u]);
        for (k = i + 1u; k < n && ev[2u * k] == ev[2u * i]; k++)
            ;
        if (k - i == 2u)
            dbg_log("%s (the same once more)", ev[2u * i] >> 28 == 0xEu ? "USB host:" : "stick:");
        else if (k - i > 2u)
            dbg_log("%s (the same %u times more)", ev[2u * i] >> 28 == 0xEu ? "USB host:" : "stick:", k - i - 1u);
    }
    return n && ev[2u * n - 2u] >> 24 == 0xFFu && (ev[2u * n - 2u] >> 16 & 0x80u);
}
static int drv_trace(void) { return drv_trace_from(0); }

static void drv_ft_log(void)                    /* a started stick's failure (its trace begins 0xF9): what is new */
{
    const uint32_t *ev;
    uint32_t n = plat_drive_trace(&ev);
    if (n > drv.ft && ev[0] >> 24 == 0xF9u) {
        drv_trace_from(drv.ft);
        drv.ft = n;
    }
}

static void drv_found(void)                     /* USBH_MSG_DRIVE: named, sized, mounted, then the test */
{
    char a[12];
    int rc;
    drv_trace();
    drv.ft = 0;
    drv.bad = drv.sbad = 0;
    drv_stop();
    drv.sectors = plat_drive_sectors();
    dbg_log("stick: \"%s\", %u MiB (%u sectors), %s GB", plat_drive_name(), drv.sectors >> 11, drv.sectors,
            dbg_c2((int32_t)((drv.sectors + 9766u) / 19531u), a));   /* (GB to hundredths: 10^9 / 512 / 100) */
    rc = plat_drive_start();
    if (rc) {
        dbg_log("stick: %s", plat_drive_what(rc));
        app_say("STICK", plat_drive_what(rc));
        drv_say(plat_drive_what(rc));
        return;
    }
    drv.mounted = 1;
    app_say("STICK", plat_drive_name());
    if (drv.on == 2) {
        drv_say("Testing its speed");
        drv_phase(DP_LIST);
    } else
        drv_ready();
}

static void drv_ready(void)                     /* a stick in, untested (STICK): the rack its library's, empty at first */
{
    if (!rack_stick)
        lib_stick();
    drv_library();
}

static void drv_library(void)                   /* the row says what the library has (STICK) */
{
    char t[26];
    uint32_t n;
    if (drv.on != 1u || !rack_stick)            /* (STICK + TEST: the row keeps the test's result) */
        return;
    if (!rack_n) {
        drv_say("SAVE opens the library");
        return;
    }
    n = cat_u(t, 0, sizeof t, rack_n);          /* "3 tapes on the rack" */
    cat(t, n, sizeof t, rack_n == 1u ? " tape on the rack" : " tapes on the rack");
    drv_say(t);
}

static void drv_done(void)                      /* the test's end: the file gone, its sum on the row and in the log */
{
    char t[26];
    uint32_t n = 0, r = drv.kbs[DP_R16K], w = drv.kbs[DP_W16K];
    drv_close(1);
    drv.phase = DP_DONE;
    dbg_log("stick test done: read %u KiB/s, write %u KiB/s (16 KiB a command), 4 KiB pages begun and polled %u KiB/s "
            "(%s), the file read back %s", r, w, drv.kbs[DP_S4K], drv.sbad ? "WRONG" : "right", drv.bad ? "WRONG" : "right");
    drv_ft_log();                               /* (a failure recovered from on the way) */
    {
        const char *p = drv.sbad ? "PAGES WRONG" : drv.bad ? "READ BACK WRONG" : "R ";
        while (*p && n < 16u)
            t[n++] = *p++;
        if (!drv.bad && !drv.sbad) {            /* "R 612 W 405 KB/S" */
            char b[12];
            uint32_t k, v;
            for (k = 0; k < 2u; k++) {
                uint32_t m = 0;
                v = k ? w : r;
                do
                    b[m++] = (char)('0' + v % 10u);
                while ((v /= 10u) && m < 10u);
                if (k) {
                    t[n++] = ' ';
                    t[n++] = 'W';
                    t[n++] = ' ';
                }
                while (m)
                    t[n++] = b[--m];
            }
            p = " KB/S";
            while (*p)
                t[n++] = *p++;
        }
        t[n] = 0;
    }
    app_say("STICK SPEED", t);
    drv_say(t);
    lib_stick();                                /* (M2: the rack its library's, empty) */
}

static void drv_end_phase(void)                 /* a phase's line in the log, and the next phase begun */
{
    uint32_t bytes = DP_SIZE[drv.phase] * drv.i, us = drv.ticks / PLAT_TICKS_PER_US, h[DRV_NB], k;
    uint32_t mean = us / (drv.i ? drv.i : 1u);
    for (k = 0; k < DRV_NB; k++)
        h[k] = drv.hist[k];
    drv.kbs[drv.phase] = (bytes >> 10) * 1000000u / (us ? us : 1u);   /* (1 MiB at most: no overflow) */
    dbg_log("stick test, %s: %u commands, %u KiB/s, mean %u.%03u ms, longest %u ms | under 1 ms %u, 2 %u, 5 %u, "
            "10 %u, 20 %u, 50 %u, 100 %u, more %u", DP_NAME[drv.phase], drv.i, drv.kbs[drv.phase], mean / 1000u,
            mean % 1000u, drv.max / (1000u * PLAT_TICKS_PER_US), h[0], h[1], h[2], h[3], h[4], h[5], h[6], h[7]);
    if (drv.phase == DP_S4K) {                  /* the main loop's share: its calls, of the phase's time */
        uint32_t ms = plat_ms() - drv.t_phase, c = drv.in_calls / PLAT_TICKS_PER_US;
        dbg_log("stick test, %s: the main loop spent %u.%03u ms in %u calls (%u polls) of %u ms, %u%%",
                DP_NAME[drv.phase], c / 1000u, c % 1000u, drv.polls + drv.i, drv.polls, ms,
                c / 10u / (ms ? ms : 1u));
    }
    {                                           /* where a packet's time went (tenths of a microsecond), for stage 2 */
        static const char *const WHO[3] = {"the main loop", "the interrupt", "the main loop (no interrupt)"};
        uint32_t c[16], d;
        plat_drive_timing(c);
        d = (c[4] ? c[4] : 1u) * (c[0] ? c[0] : 1u);
        dbg_log("stick test, %s: %u packets moved by %s (%u interrupts), each %u.%u us setting up, %u.%u us on the bus, "
                "%u.%u us taking it; an SIE register read %u.%u us", DP_NAME[drv.phase], c[0], c[6] < 3u ? WHO[c[6]] :
                "?", c[7], c[1] * 10u / d / 10u, c[1] * 10u / d % 10u, c[2] * 10u / d / 10u, c[2] * 10u / d % 10u,
                c[3] * 10u / d / 10u, c[3] * 10u / d % 10u, c[5] * 10u / (16u * (c[4] ? c[4] : 1u)) / 10u,
                c[5] * 10u / (16u * (c[4] ? c[4] : 1u)) % 10u);
        dbg_log("stick test, %s: packets by their time on the bus: under 60 us %u, 80 %u, 100 %u, 150 %u, 300 %u, "
                "1 ms %u, 3 ms %u, more %u", DP_NAME[drv.phase], c[8], c[9], c[10], c[11], c[12], c[13], c[14], c[15]);
    }
    if (drv.phase == DP_R16K) {                 /* the writes next: the scratch file, made contiguous */
        FRESULT fr = f_open(&drv_f, PLAT_DRIVE_PATH DRV_FILE, FA_CREATE_ALWAYS | FA_WRITE | FA_READ);
        if (fr != FR_OK) {
            drv_phase(DP_W4K);
            drv_fail("the scratch file not made");
            return;
        }
        drv.f_open = 1;
        fr = f_expand(&drv_f, (FSIZE_t)(DP_SIZE[DP_W4K] * DP_COUNT[DP_W4K] + DP_SIZE[DP_W16K] * DP_COUNT[DP_W16K]), 1);
        if (fr != FR_OK)
            dbg_log("stick test: no contiguous 1 MiB for the scratch file (%u): written as it goes", (uint32_t)fr);
    } else if (drv.phase == DP_W16K) {          /* read back from its start */
        if (f_sync(&drv_f) != FR_OK || f_lseek(&drv_f, 0) != FR_OK) {
            drv_fail("the scratch file not kept");
            return;
        }
    } else if (drv.phase == DP_BACK) {
        drv_done();
        return;
    }
    drv_phase(drv.phase + 1u);
}

/* DP_S4K: a look at the read begun (from stream_pump, as a tape's streamer will): ended, it is timed and the next is
 * begun. The pages go round three slots of drv_buf; the last three are checked against plain reads into the fourth */
static void drv_pump(void)
{
    uint32_t t, k, b, ms, slot;
    int r;
    if (drv.phase != DP_S4K)
        return;
    t = plat_ticks24();
    if (drv.begun) {
        r = plat_drive_poll();
        drv.polls++;
        drv.in_calls += plat_ticks24() - t;
        if (!r)
            return;
        drv.begun = 0;
        if (r < 0) {
            drv_fail(plat_drive_what(r));
            return;
        }
        k = plat_ticks24() - drv.t_begun;
        drv.ticks += k;
        if (k > drv.max)
            drv.max = k;
        ms = k / (1000u * PLAT_TICKS_PER_US);
        for (b = 0; b < DRV_NB - 1u && ms >= DRV_MS[b]; b++)
            ;
        drv.hist[b]++;
        drv.lba += 8u;
        if (++drv.i >= DP_COUNT[DP_S4K]) {
            for (k = 0; k < 3u; k++) {          /* the last three pages, read again plainly: the same? */
                uint32_t i = drv.i - 3u + k, at = drv.lba - 8u * (3u - k), j;
                const uint8_t *a = drv_buf + (i % 3u) * 4096u, *p = drv_buf + 3u * 4096u;
                if ((r = plat_drive_read(at, drv_buf + 3u * 4096u, 8)) != 0) {
                    drv_fail(plat_drive_what(r));
                    return;
                }
                for (j = 0; j < 4096u && a[j] == p[j]; j++)
                    ;
                if (j < 4096u) {
                    dbg_log("stick test, %s: page %u WRONG at byte %u: %x, a plain read %x", DP_NAME[DP_S4K], i, j,
                            a[j], p[j]);
                    drv.sbad = 1;
                }
            }
            dbg_log("stick test, %s: the last three pages %s", DP_NAME[DP_S4K], drv.sbad ? "WRONG" :
                    "as plain reads have them");
            drv_end_phase();
            return;
        }
        t = plat_ticks24();
    }
    slot = drv.i % 3u;
    drv.t_begun = t;
    r = plat_drive_begin(0, drv.lba, 8, drv_buf + slot * 4096u);
    drv.in_calls += plat_ticks24() - t;
    if (r) {
        drv_fail(plat_drive_what(r));
        return;
    }
    drv.begun = 1;
}

/* one command of the phase, timed: 1 more to come in this phase, 0 the phase (or the test) ended */
static int drv_cmd(void)
{
    uint32_t p = drv.phase, sz = DP_SIZE[p], o = drv.i * sz, t, ms, b, k;
    int bad;
    UINT done = 0;
    if (p == DP_W4K || p == DP_W16K) {
        o = (uint32_t)f_tell(&drv_f);
        for (k = 0; k < sz; k++)
            drv_buf[k] = drv_byte(o + k);
    }
    t = plat_ticks24();
    if (p <= DP_R16K)
        bad = plat_drive_read(drv.lba, drv_buf, sz / 512u);
    else if (p == DP_BACK)
        bad = f_read(&drv_f, drv_buf, sz, &done) != FR_OK || done != sz;
    else
        bad = f_write(&drv_f, drv_buf, sz, &done) != FR_OK || done != sz;
    t = plat_ticks24() - t;
    if (bad) {
        drv_fail(p <= DP_R16K ? plat_drive_what(bad) : plat_drive_sectors() ? "a file call refused" : "stick gone");
        return 0;
    }
    drv.ticks += t;
    if (t > drv.max)
        drv.max = t;
    ms = t / (1000u * PLAT_TICKS_PER_US);
    for (b = 0; b < DRV_NB - 1u && ms >= DRV_MS[b]; b++)
        ;
    drv.hist[b]++;
    if (p == DP_BACK && !drv.bad)
        for (k = 0; k < sz; k++)
            if (drv_buf[k] != drv_byte(o + k)) {
                drv.bad = o + k + 1u;
                dbg_log("stick test: read back WRONG at byte %u: %x, not %x", o + k, drv_buf[k], drv_byte(o + k));
                break;
            }
    drv.lba += sz / 512u;
    if (++drv.i < DP_COUNT[p])
        return 1;
    drv_end_phase();
    return 0;
}

static void drv_msg(int m)                      /* what the port's host said: logged, and shown */
{
    switch (m) {
    case USBH_MSG_ON:
        dbg_log("USB host: on, looking for a device");
        break;
    case USBH_MSG_OFF:
        dbg_log("USB host: off");
        break;
    case USBH_MSG_DRIVE:
        drv_found();
        break;
    case USBH_MSG_NODRIVE:
        dbg_log("USB host: a stick that would not start (not 512-byte sectors, never ready, or not answering)");
        if (drv_trace()) {
            drv_say("Trying another way");
        } else {
            app_say("STICK", "WON'T START");
            drv_say("Stick would not start");
        }
        break;
    case USBH_MSG_LOST:
        drv_stop();
        dbg_log("USB host: the device is gone");
        drv_ft_log();                           /* (a started stick's: why) */
        app_say("STICK", "GONE");
        drv_say("Gone: looking again");
        break;
    case USBH_MSG_MIDI:
    case USBH_MSG_NOMIDI:
    case USBH_MSG_LOW:
        dbg_log("USB host: %s", m == USBH_MSG_MIDI ? "a MIDI device, not a stick" : m == USBH_MSG_LOW ?
                "a low-speed device, not a stick" : "a device that is not a stick");
        drv_trace();                            /* (how it was found, and what it has) */
        app_say("USB", "NOT A STICK");
        drv_say("Not a stick");
        break;
    }
}

/* each frame: the host's news, then the test's commands for a slice of the pass */
static void drv_tick(void)
{
    uint32_t t0 = plat_ms();
    int m = plat_usb_host_msg();
    if (m != USBH_MSG_NONE)
        drv_msg(m);
    lib_tick();                                 /* (a folder of the library being listed: a few ms a pass) */
    dub_tick();                                 /* (a dub made: named; failed: its file deleted) */
    pv_tick();                                  /* (the library's preview: the cursor's WAV played) */
    if (drv.phase == DP_LIST) {
        drv_list();
        drv_phase(DP_R512);
        return;
    }
    if (drv.phase < DP_R512 || drv.phase >= DP_DONE || drv.phase == DP_S4K)
        return;                                 /* (DP_S4K's reads: drv_pump's) */
    while (drv_cmd() && plat_ms() - t0 < DRV_SLICE_MS)
        ;
}
