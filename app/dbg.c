/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 flutter contributors */
/* flutter's debug log (docs/DESIGN.md §8.2). Lines of text in a RAM ring, each stamped with the seconds since the
 * start, kept where a restart does not clear them (a crash, the watchdog, an update; a power-off does). Read:
 *   - over the USB serial console (fm1.toml usb_console; tools/flutter_log.py): the whole ring when a computer opens
 *     the port, then each line as it comes; the computer may type commands (dbg_command: help, stat, log, saved,
 *     save, clear);
 *   - from the flash (OBJ_LOG, which a power-off keeps): the ring's newest lines, saved when asked (the console's
 *     save) and at the first start after a crash; the console's saved prints them.
 * Main loop only: the audio interrupt counts, and the main loop logs what the counts did (app.c dbg_tick).
 * Part of the unity build: app.c includes it. */
#include <stdarg.h>

#define FLOG_MAGIC 0x31474C46u                   /* "FLG1" */
#define FLOG_RING 8192u                          /* bytes: about 150 lines */
typedef struct {
    uint32_t magic;
    uint32_t w;                                 /* bytes written since the log began; the ring holds the last FLOG_RING */
    uint32_t starts;                            /* starts since the log began (a power-on begins it again) */
    uint32_t crash_seen;                        /* the crash record's count when we last logged it */
    uint32_t check;                             /* the four above mixed: a ring a power-on left reads as none */
    char t[FLOG_RING];
} dbg_ring_t;
#ifdef PLAT_HOST
static dbg_ring_t dbg;
#else
/* .noinit: a restart keeps it. Its own input section, after the platform's records (fm1_crash first, at 0x01C7C000:
 * the update loader keeps clear of it): the build's map shows the order */
static dbg_ring_t dbg __attribute__((section(".noinit.flutter"), used));
#endif
static uint32_t dbg_kept;                       /* bytes the last run left (0: a fresh log) */
static char dbg_io[PLAT_STORE_MAX] PLAT_POOL;   /* a saved log, on its way to or from the flash */
static struct {                                 /* the serial console's side */
    uint8_t open;
    uint32_t r;                                 /* the ring's next byte to send */
    const char *side;                           /* a saved log being sent after the ring, and its bytes left */
    uint32_t side_n;
    char line[40];                              /* what the computer is typing */
    uint32_t len;
} con;

static uint32_t dbg_sum(void) { return dbg.magic ^ dbg.w ^ (dbg.starts * 0x9E3779B9u) ^ dbg.crash_seen ^ 0x5A17F00Du; }

static void dbg_put(char c)
{
    dbg.t[dbg.w % FLOG_RING] = c;
    dbg.w++;
}

static void dbg_puts(const char *s)
{
    while (*s)
        dbg_put(*s++);
}

static void dbg_num(uint32_t v, uint32_t base, int width, int neg)
{
    char b[12];
    int n = 0;
    do {
        uint32_t d = v % base;
        b[n++] = (char)(d < 10u ? '0' + d : 'a' + d - 10u);
        v /= base;
    } while (v && n < 11);
    if (neg)
        dbg_put('-');
    while (width-- > n)
        dbg_put('0');
    while (n)
        dbg_put(b[--n]);
}

/* printf's %d %u %x %s %c %%, with a zero-padded width (%03u); ints only (no floats: they would go as doubles) */
static void dbg_vput(const char *f, va_list ap)
{
    for (; *f; f++) {
        int width = 0;
        if (*f != '%') {
            dbg_put(*f);
            continue;
        }
        f++;
        while (*f >= '0' && *f <= '9')
            width = width * 10 + (*f++ - '0');
        switch (*f) {
        case 'd': {
            int32_t v = va_arg(ap, int32_t);
            dbg_num(v < 0 ? 0u - (uint32_t)v : (uint32_t)v, 10u, width, v < 0);
            break;
        }
        case 'u':
            dbg_num(va_arg(ap, uint32_t), 10u, width, 0);
            break;
        case 'x':
            dbg_num(va_arg(ap, uint32_t), 16u, width, 0);
            break;
        case 's': {
            const char *s = va_arg(ap, const char *);
            dbg_puts(s ? s : "(null)");
            break;
        }
        case 'c':
            dbg_put((char)va_arg(ap, int));
            break;
        case '%':
            dbg_put('%');
            break;
        default:
            return;
        }
    }
}

/* one line: "   12.345 text" */
static void dbg_log(const char *f, ...)
{
    va_list ap;
    uint32_t ms = plat_ms();
#if defined(PLAT_HOST) && !defined(PLAT_WEB)
    uint32_t from = dbg.w;
#endif
    dbg_num(ms / 1000u, 10u, 0, 0);
    dbg_put('.');
    dbg_num(ms % 1000u, 10u, 3, 0);
    dbg_put(' ');
    va_start(ap, f);
    dbg_vput(f, ap);
    va_end(ap);
    dbg_put('\n');
    dbg.check = dbg_sum();
#if defined(PLAT_HOST) && !defined(PLAT_WEB)
    for (; from != dbg.w; from++)               /* (the host simulator has no console: the line to stderr; the browser
                                                 * emulator has no stderr: web.c's web_log reads the ring) */
        fputc(dbg.t[from % FLOG_RING], stderr);
#endif
}

/* a value in hundredths as text: 125 -> "1.25", -50 -> "-0.50" (for dbg_log's %s) */
static const char *dbg_c2(int32_t v, char *b)
{
    uint32_t u = (uint32_t)(v < 0 ? -v : v), w = u / 100u, i = 0;
    char t[12];
    int n = 0;
    if (v < 0)
        b[i++] = '-';
    do
        t[n++] = (char)('0' + w % 10u);
    while ((w /= 10u) && n < 10);
    while (n)
        b[i++] = t[--n];
    b[i++] = '.';
    b[i++] = (char)('0' + (u / 10u) % 10u);
    b[i++] = (char)('0' + u % 10u);
    b[i] = 0;
    return b;
}

/* the start: the ring a restart kept, or a new one */
static void dbg_begin(void)
{
    if (dbg.magic == FLOG_MAGIC && dbg.check == dbg_sum()) {
        dbg_kept = dbg.w < FLOG_RING ? dbg.w : FLOG_RING;
        dbg.starts++;
        dbg_put('\n');
        dbg_log("--- restart %u (the log before it kept: %u bytes)", dbg.starts, dbg_kept);
    } else {
        dbg.magic = FLOG_MAGIC;
        dbg.w = dbg.starts = dbg.crash_seen = 0;
        dbg_kept = 0;
        dbg_log("--- power-on");
    }
}

/* the newest whole lines that fit, behind a heading, to OBJ_LOG: 0 = saved */
static int dbg_save(const char *why)
{
    uint32_t n = dbg.w < FLOG_RING ? dbg.w : FLOG_RING, head, i, r = 0;
    int err;
    char *q = dbg_io;
    const char *h1 = "flutter log, saved (", *h2 = ")\n";
    for (i = 0; h1[i]; i++)
        q[r++] = h1[i];
    for (i = 0; why[i] && r < 60u; i++)
        q[r++] = why[i];
    for (i = 0; h2[i]; i++)
        q[r++] = h2[i];
    if (n > PLAT_STORE_MAX - r)
        n = PLAT_STORE_MAX - r;
    if (con.side_n)                             /* (dbg_io is on its way to the console) */
        return -1;
    head = dbg.w - n;
    i = 0;
    if (head) {                                 /* from the first whole line */
        while (i < n && dbg.t[(head + i) % FLOG_RING] != '\n')
            i++;
        if (i < n)
            i++;
    }
    for (; i < n; i++)
        q[r++] = dbg.t[(head + i) % FLOG_RING];
    err = plat_store_save(OBJ_LOG, dbg_io, r);
    if (err)
        dbg_log("log: save failed (%d)", err);
    else
        dbg_log("log: saved to flash, %u bytes (%s)", r, why);
    return err;
}

/* ------------------------------------------------------------------------------------- the serial console --- */
static void dbg_command(const char *c);

static void con_from_oldest(void)
{
    uint32_t r = dbg.w > FLOG_RING ? dbg.w - FLOG_RING : 0u;
    if (r)                                      /* (the oldest line cut by the ring: from the next one) */
        while (r < dbg.w && dbg.t[r % FLOG_RING] != '\n')
            r++;
    con.r = r;
}

/* main loop: the bytes the console takes now, and what the computer typed */
static void dbg_console(void)
{
    int open = plat_console_open(), ch;
    if (open && !con.open) {
        con_from_oldest();
        con.side = 0;
        con.side_n = 0;
        dbg_log("console: open (type help)");
    }
    con.open = (uint8_t)open;
    if (!open)
        return;
    while ((ch = plat_console_read()) >= 0) {
        if (ch == '\r' || ch == '\n') {
            con.line[con.len] = 0;
            if (con.len)
                dbg_command(con.line);
            con.len = 0;
        } else if (con.len < sizeof con.line - 1u && ch >= ' ' && ch < 127) {
            con.line[con.len++] = (char)ch;
        }
    }
    if (dbg.w - con.r > FLOG_RING)               /* (fell behind the ring: from its oldest line) */
        con_from_oldest();
    while (con.r != dbg.w) {                    /* the ring first, then a saved log asked for */
        uint32_t at = con.r % FLOG_RING, n = dbg.w - con.r, k;
        if (n > FLOG_RING - at)
            n = FLOG_RING - at;
        k = plat_console_write(&dbg.t[at], n);
        if (!k)
            return;
        con.r += k;
    }
    while (con.side_n) {
        uint32_t k = plat_console_write(con.side, con.side_n);
        if (!k)
            return;
        con.side += k;
        con.side_n -= k;
        if (!con.side_n)
            dbg_log("log: end of the saved log ----------");
    }
}

/* the saved log, sent next */
static void dbg_send_saved(void)
{
    int n;
    if (con.side_n)
        return;
    n = plat_store_load(OBJ_LOG, dbg_io, sizeof dbg_io);
    if (n <= 0) {
        dbg_log("log: nothing saved in flash");
        return;
    }
    if (n < 12 || dbg_io[0] != 'f' || dbg_io[1] != 'l' || dbg_io[2] != 'u' || dbg_io[3] != 't') {
        dbg_log("log: the flash holds another firmware's object there, not a log (%d bytes)", n);
        return;
    }
    dbg_log("log: the saved log follows (%d bytes) ----------", n);
    con.side = dbg_io;
    con.side_n = (uint32_t)n;
}
