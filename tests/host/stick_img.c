/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 flutter contributors */
/* Stick images for the host simulator (tests/run_host_tests.sh): a FAT32 or exFAT volume made by FatFs's f_mkfs,
 * with files (built with -DFF_USE_MKFS=1 -DFM1B_SD_EXFAT=1).
 *
 *   stick_img [--exfat] KIND OUT.img [MiB]       (FAT32 and 64 MiB by default)
 *   stick_img spoil IN.img PATH                  (a stick's newest session's sum made wrong, and PATH taken off it)
 *
 * KIND:
 *   drive    /LOOPS with three files that are not WAVs and a folder (the probe's listing: drive.txt)
 *   masters  in /LOOPS three masters (mono 16-bit with a loop, stereo 16-bit, stereo 24-bit 48 kHz), two files refused
 *            (not a WAV; in too many pieces), a Mac's "._" companion, a folder; at the top a master, a WAV of MP3, a
 *            WAV of 32-bit floats and an MP3 file, all refused but the master (library.txt)
 *   dub      masters', and in /LOOPS a 22.05 kHz master and a minute-long one (dub.txt)
 *   many     71 masters in folders in /LOOPS, three deep and four, and a hidden folder (rack_full.py)
 *   demo     a few loops that sound like something, at the top and in folders, and a WAV of MP3, for the manual's
 *            screenshots (screens.txt): app/web/stick/demo.h's
 *
 * The test kinds' masters are ramps: frame i's sample (i * 7) & 0x7FFF, which the app's simulator build checks every
 * page against (stick.c, sk_ramp_*) and stick_check.c checks the dubs against. The demo's loops are made from
 * sines and noise, so nobody's own audio is in the tests or the manual. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "fatfs/ff.h"
#include "fatfs/diskio.h"

static FILE *img;
static uint32_t nsec;
DSTATUS disk_status(BYTE p) { (void)p; return 0; }
DSTATUS disk_initialize(BYTE p) { (void)p; return 0; }
DRESULT disk_read(BYTE p, BYTE *b, LBA_t s, UINT n)
{
    (void)p;
    fseek(img, (long)s * 512, SEEK_SET);
    return fread(b, 512, n, img) == n ? RES_OK : RES_ERROR;
}
DRESULT disk_write(BYTE p, const BYTE *b, LBA_t s, UINT n)
{
    (void)p;
    fseek(img, (long)s * 512, SEEK_SET);
    return fwrite(b, 512, n, img) == n ? RES_OK : RES_ERROR;
}
DRESULT disk_ioctl(BYTE p, BYTE cmd, void *buf)
{
    (void)p;
    switch (cmd) {
    case CTRL_SYNC: return RES_OK;
    case GET_SECTOR_COUNT: *(LBA_t *)buf = nsec; return RES_OK;
    case GET_SECTOR_SIZE: *(WORD *)buf = 512; return RES_OK;
    case GET_BLOCK_SIZE: *(DWORD *)buf = 1; return RES_OK;
    }
    return RES_PARERR;
}
#include "fatfs/ff.c"
#include "fatfs/ffunicode.c"

static void fail(const char *what, const char *path)
{
    printf("stick_img: %s %s\n", what, path);
    exit(1);
}

static void write_file(const char *path, const uint8_t *data, uint32_t n)
{
    FIL f;
    UINT w;
    if (f_open(&f, path, FA_CREATE_ALWAYS | FA_WRITE) != FR_OK) fail("not opened:", path);
    if (f_write(&f, data, n, &w) != FR_OK || w != n) fail("not written:", path);
    f_close(&f);
}

static void put(const char *path, uint32_t kb)   /* a file that is not a WAV: kb KiB, each KiB its number's byte */
{
    FIL f;
    static uint8_t b[1024];
    UINT w;
    uint32_t i;
    if (f_open(&f, path, FA_CREATE_ALWAYS | FA_WRITE) != FR_OK) fail("not opened:", path);
    for (i = 0; i < kb; i++) {
        memset(b, (int)(i & 255u), sizeof b);
        if (f_write(&f, b, sizeof b, &w) != FR_OK || w != sizeof b) fail("not written:", path);
    }
    f_close(&f);
}

#include "../../app/web/stick/demo.h"           /* wav_head, wav_tail, demo_loops */

/* a test master: frame i's (mixed) sample (i * 7) & 0x7FFF; a 24-bit one's low byte is its channel's number */
static uint32_t ramp(uint32_t ch, uint32_t bits, uint32_t rate, uint32_t n, uint32_t ls, uint32_t le)
{
    uint32_t i, c;
    wav_head(ch, bits, rate, n);
    for (i = 0; i < n; i++)
        for (c = 0; c < ch; c++) {
            uint32_t v = (i * 7u) & 0x7FFFu;
            if (bits == 24u)
                wb[at++] = (uint8_t)(c + 1u);
            P16(v);
        }
    return wav_tail(ls, le);
}

static void ramp_file(const char *path, uint32_t ch, uint32_t bits, uint32_t rate, uint32_t n)
{
    write_file(path, wb, ramp(ch, bits, rate, n, 0, 0));
}

/* a WAV in a format the library refuses: its fmt chunk's tag (0x55 MP3, 3 float), bits and channels, then a second of
 * bytes that are not samples it could play */
static void odd_wav(const char *path, uint32_t tag, uint32_t ch, uint32_t bits, uint32_t rate)
{
    uint32_t fb = bits ? ch * bits / 8u : 1u, n = rate * fb, i;
    memcpy(wb, "RIFF", 4), at = 8, memcpy(wb + at, "WAVE", 4), at += 4;
    memcpy(wb + at, "fmt ", 4), at += 4, P32(16u), P16(tag), P16(ch), P32(rate), P32(rate * fb), P16(fb), P16(bits);
    memcpy(wb + at, "data", 4), at += 4, P32(n);
    for (i = 0; i < n; i++)
        wb[at++] = (uint8_t)(i * 13u);
    write_file(path, wb, wav_tail(0, 0));
}

/* files written in turns, `piece` bytes at a time: each in as many pieces on the volume */
static void turns(const char **path, const uint8_t **data, const uint32_t *len, uint32_t nf, uint32_t piece)
{
    FIL f[4];
    uint32_t k, done[4] = {0}, left = 1;
    UINT w;
    for (k = 0; k < nf; k++)
        if (f_open(&f[k], path[k], FA_CREATE_ALWAYS | FA_WRITE) != FR_OK) fail("not opened:", path[k]);
    while (left) {
        left = 0;
        for (k = 0; k < nf; k++) {
            uint32_t n = len[k] - done[k] < piece ? len[k] - done[k] : piece;
            if (n && (f_write(&f[k], data[k] + done[k], n, &w) != FR_OK || w != n)) fail("not written:", path[k]);
            done[k] += n;
            left |= done[k] < len[k];
        }
    }
    for (k = 0; k < nf; k++)
        f_close(&f[k]);
}

/* ---- the test sticks ---- */

static void drive_stick(void)
{
    f_mkdir("/LOOPS");
    f_mkdir("/LOOPS/Old takes");
    put("/LOOPS/Loop One.wav", 100);
    put("/LOOPS/Rain on Glass.wav", 300);
    put("/LOOPS/Drone C.wav", 50);
    put("/README.TXT", 1);
}

static uint8_t ta[16 << 20], tb[16 << 20];

static void masters_stick(int dub)
{
    f_mkdir("/LOOPS");
    f_mkdir("/LOOPS/Old takes");
    put("/LOOPS/Loop One.wav", 100);                    /* not a WAV */
    put("/LOOPS/._Drone C.wav", 4);                     /* a Mac's companion: skipped */
    {                                                   /* two masters in turns of 64 KiB: a few pieces each */
        const char *p[2] = {"/LOOPS/Rain on Glass - field.wav", "/LOOPS/Bass.wav"};
        const uint8_t *d[2] = {ta, tb};
        uint32_t l[2];
        l[0] = ramp(1, 16, 44100, 44100 * 6, 44100, 3 * 44100), memcpy(ta, wb, l[0]);
        l[1] = ramp(2, 16, 44100, 44100 * 3, 0, 0), memcpy(tb, wb, l[1]);
        turns(p, d, l, 2, 65536);
    }
    ramp_file("/LOOPS/Drone C.wav", 2, 24, 48000, 48000 * 4);   /* one piece */
    {                                                   /* in 4 KiB turns: too many pieces to map */
        const char *p[2] = {"/LOOPS/Many pieces.wav", "/FILLER.BIN"};
        const uint8_t *d[2] = {ta, tb};
        uint32_t l[2], n = ramp(1, 16, 44100, 44100, 0, 0);
        memcpy(ta, wb, n), memcpy(tb, wb, n);
        l[0] = n, l[1] = n;
        turns(p, d, l, 2, 4096);
    }
    if (dub) {
        ramp_file("/LOOPS/Low rate.wav", 1, 16, 22050, 22050 * 2);   /* halved once at most (8 kHz the least) */
        ramp_file("/LOOPS/Long take.wav", 1, 16, 44100, 44100 * 60); /* long enough to stop, or pull out, half way */
    }
    ramp_file("/Root take.wav", 1, 16, 44100, 44100);  /* the top's: the library opens on it */
    odd_wav("/MP3 inside.wav", 0x55u, 2, 0, 44100);     /* refused: "MP3 INSIDE THE WAV" */
    odd_wav("/Float.wav", 3u, 1, 32, 44100);            /* refused: "32-BIT FLOAT" */
    put("/Song.mp3", 20);                               /* listed (dim), refused: "MP3, NOT A WAV" */
    put("/README.TXT", 1);
}

static uint32_t many_stick(void)
{
    uint32_t i, total = 0;
    char p[128];
    f_mkdir("/LOOPS");
    for (i = 12; i >= 1; i--, total++)                  /* the top folder's, made last to first */
        sprintf(p, "/LOOPS/Root %02u.wav", i), ramp_file(p, 1, 16, 44100, 44100);
    f_mkdir("/LOOPS/Breaks");
    for (i = 0; i < 30; i++, total++)                   /* made out of order */
        sprintf(p, "/LOOPS/Breaks/Break %02u.wav", (i * 7u) % 30u + 1u), ramp_file(p, 1, 16, 44100, 26460);
    f_mkdir("/LOOPS/Breaks/Funk");
    for (i = 1; i <= 10; i++, total++)
        sprintf(p, "/LOOPS/Breaks/Funk/Funk %02u.wav", i), ramp_file(p, 2, 16, 44100, 22050);
    f_mkdir("/LOOPS/Alpha");                            /* sorts first, found after Breaks */
    for (i = 1; i <= 8; i++, total++)
        sprintf(p, "/LOOPS/Alpha/Alpha %02u.wav", i), ramp_file(p, 2, 24, 44100, 22050);
    f_mkdir("/LOOPS/.hidden");                          /* left out */
    for (i = 1; i <= 3; i++)
        sprintf(p, "/LOOPS/.hidden/Hid %02u.wav", i), ramp_file(p, 1, 16, 44100, 22050);
    f_mkdir("/LOOPS/A"), f_mkdir("/LOOPS/A/B"), f_mkdir("/LOOPS/A/B/C"), f_mkdir("/LOOPS/A/B/C/D");
    ramp_file("/LOOPS/A/B/C/Deep.wav", 1, 16, 44100, 22050), total++;    /* three deep: taken */
    ramp_file("/LOOPS/A/B/C/D/Too deep.wav", 1, 16, 44100, 22050);       /* four: left out */
    f_mkdir("/LOOPS/Zeta");
    for (i = 1; i <= 10; i++, total++)                  /* the last: only the first few fit */
        sprintf(p, "/LOOPS/Zeta/Zeta %02u.wav", i), ramp_file(p, 1, 16, 44100, 22050);
    return total;
}

static void demo_stick(void)
{
    demo_loops();
    odd_wav("/Vinyl.wav", 0x55u, 2, 0, 44100);          /* a WAV of MP3: the manual's refusal */
}

/* a session file's number (session.c: FLUTTER SESSION 1, NUMBER n), 0: none; a byte of it changed if `spoil` */
static uint32_t session(const char *path, int spoil)
{
    FIL f;
    UINT n;
    char b[64] = "";
    uint32_t num = 0;
    if (f_open(&f, path, FA_READ | FA_WRITE) != FR_OK) return 0;
    f_read(&f, b, sizeof b - 1u, &n);
    sscanf(b, "FLUTTER SESSION 1 NUMBER %u", &num);
    if (spoil) {
        f_lseek(&f, 200);
        f_read(&f, b, 1, &n), b[0] ^= 1;
        f_lseek(&f, 200);
        f_write(&f, b, 1, &n);
    }
    f_close(&f);
    return num;
}

static int spoil_stick(const char *image, const char *gone)
{
    static const char *const S[2] = {"/SESSIONS/LAST A.TXT", "/SESSIONS/LAST B.TXT"};
    static FATFS fs;
    uint32_t a, b;
    img = fopen(image, "r+b");
    if (!img) fail("not opened:", image);
    fseek(img, 0, SEEK_END);
    nsec = (uint32_t)(ftell(img) / 512);
    if (f_mount(&fs, "", 1) != FR_OK) fail("not mounted:", image);
    a = session(S[0], 0), b = session(S[1], 0);
    if (!a || !b) fail("not two sessions on", image);
    session(S[b > a], 1);
    if (f_unlink(gone) != FR_OK) fail("not there:", gone);
    f_mount(0, "", 0);
    fclose(img);
    printf("%s: session %u spoiled, %u left; %s gone\n", image, a > b ? a : b, a > b ? b : a, gone);
    return 0;
}

int main(int argc, char **argv)
{
    static BYTE work[4096];
    FATFS fs;
    MKFS_PARM opt = {FM_FAT32, 0, 0, 0, 0};
    uint32_t mib;
    const char *kind;
    if (argc > 3 && !strcmp(argv[1], "spoil"))
        return spoil_stick(argv[2], argv[3]);
    if (argc > 1 && !strcmp(argv[1], "--exfat"))
        opt.fmt = FM_EXFAT, argc--, argv++;
    mib = argc > 3 ? (uint32_t)atoi(argv[3]) : 64u;
    kind = argc > 2 ? argv[1] : "";
    if (strcmp(kind, "drive") && strcmp(kind, "masters") && strcmp(kind, "dub") && strcmp(kind, "many") &&
        strcmp(kind, "demo")) {
        puts("stick_img [--exfat] drive|masters|dub|many|demo OUT.img [MiB]");
        return 2;
    }
    nsec = mib * 2048u;
    img = fopen(argv[2], "w+b");
    if (!img) fail("not made:", argv[2]);
    fseek(img, (long)nsec * 512 - 1, SEEK_SET);
    fputc(0, img);
    if (f_mkfs("", &opt, work, sizeof work) != FR_OK) fail("no file system made on", argv[2]);
    if (f_mount(&fs, "", 1) != FR_OK) fail("not mounted:", argv[2]);
    if (!strcmp(kind, "drive"))
        drive_stick();
    else if (!strcmp(kind, "masters"))
        masters_stick(0);
    else if (!strcmp(kind, "dub"))
        masters_stick(1);
    else if (!strcmp(kind, "many"))
        printf("%u masters to take, 4 left out: ", many_stick());
    else
        demo_stick();
    f_mount(0, "", 0);
    fclose(img);
    printf("%s: %u MiB %s, the %s stick\n", argv[2], mib, opt.fmt == FM_EXFAT ? "exFAT" : "FAT32", kind);
    return 0;
}
