/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 flutter contributors */
/* A stick image after the simulator made dubs on it (tests/run_host_tests.sh, after dub.txt):
 *
 *   stick_check IMAGE      (exit 1 if anything is wrong)
 *
 * Every file's and folder's clusters walked (none shared, none lost), each file outside /TAPES summed (a line
 * "file PATH SIZE SUM PIECES", to compare with a fresh image's: the masters untouched), and each WAV in /TAPES checked
 * against what its master should make (DESIGN D3's format; its samples against the ramp, halved in doubles). The
 * session's two files (session.c) are checked too: 16 KiB, in one piece, the sum on the END line right.
 * FAT32 or exFAT (built with -DFM1B_SD_EXFAT=1): on exFAT the clusters in use are the allocation bitmap's, as a file
 * in one piece has no chain in the FAT. */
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
DRESULT disk_write(BYTE p, const BYTE *b, LBA_t s, UINT n) { (void)p, (void)b, (void)s, (void)n; return RES_ERROR; }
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
#include "wav.h"

static FATFS fs;
static uint8_t *used;
static uint32_t n_used, shared, bad;
static uint8_t fb[32 << 20];

static uint32_t chain_m(FFOBJID *obj, DWORD cl, int mark)   /* a chain's pieces (its clusters marked) */
{
    uint32_t pieces = 0;
    DWORD prev = 0;
    while (cl >= 2 && cl < fs.n_fatent) {
        if (mark) {
            if (used[cl]) shared++;
            used[cl] = 1, n_used++;
        }
        if (cl != prev + 1) pieces++;
        prev = cl;
        cl = get_fat(obj, cl);
    }
    return pieces;
}
#define chain(o, c) chain_m(o, c, 1)

static int rd(void *ctx, uint32_t at, void *buf, uint32_t n)
{
    uint32_t size = *(uint32_t *)ctx;
    if (at > size || n > size - at) return -1;
    memcpy(buf, fb + at, n);
    return 0;
}

static int mark_load = 1;
static uint32_t load(const char *path, uint32_t *pieces)   /* the file into fb: its size */
{
    FIL f;
    UINT got;
    uint32_t size;
    if (f_open(&f, path, FA_READ) != FR_OK) { printf("BAD: %s not opened\n", path); bad++; return 0; }
    size = (uint32_t)f_size(&f);
    if (size > sizeof fb || f_read(&f, fb, size, &got) != FR_OK || got != size) { printf("BAD: %s not read\n", path); bad++; }
    if (pieces) *pieces = chain_m(&f.obj, f.obj.sclust, mark_load);
    f_close(&f);
    return size;
}

static void label(char *d, const char *f)        /* stick.c's sk_label */
{
    uint32_t i, n = 0, cut = (uint32_t)strlen(f) - 4u;
    for (i = 0; i + 3u <= cut; i++)
        if (f[i] == ' ' && f[i + 1] == '-' && f[i + 2] == ' ' && i) { cut = i; break; }
    for (i = 0; i < cut && n < 31u; i++) d[n++] = f[i];
    while (n && d[n - 1] == ' ') n--;
    d[n] = 0;
}

static double H[47];
static void halve(const double *x, uint32_t n, double *y)   /* y[j] = sum h[k] x[2j + k - 23], x silent outside */
{
    uint32_t j;
    for (j = 0; j < (n + 1) / 2; j++) {
        double a = 0;
        int k;
        for (k = 0; k < 47; k++) {
            long i = (long)(2 * j) + k - 23;
            if (i >= 0 && i < (long)n) a += H[k] * x[i];
        }
        y[j] = a;
    }
}

static char masters[16][2][256];                 /* /LOOPS's WAVs: label, name */
static uint32_t n_masters;

static void check_tape(const char *name)
{
    char path[300], base[256], lab[64], mp[300];
    uint32_t size, pieces = 0, len, rate, sh = 0, at, i, k, mlen, mrate;
    mw_info_t w, mw;
    static double x[1 << 22], y1[1 << 21], y2[1 << 20];
    double *ref;
    int maxd = 0;
    snprintf(path, sizeof path, "/TAPES/%s", name);
    mark_load = 0;
    size = load(path, &pieces);
    if (!size) return;
    if (mw_parse(rd, &size, size, &w) != MW_OK) { printf("BAD %s: not a WAV\n", name); bad++; return; }
    len = w.len, rate = w.rate;
    if (size % 4096u || pieces != 1 || w.ch != 1 || w.bits != 16 || w.data_off != 4096u || w.data_len != len * 2u ||
        size != mw_tape_size(len) || memcmp(fb + 12, "fmt ", 4) || mw_u32(fb + 16) != 16 || mw_u32(fb + 4) != size - 8) {
        printf("BAD %s: size %u pieces %u ch %u bits %u data at %u len %u\n", name, size, pieces, w.ch, w.bits, w.data_off,
               w.data_len);
        bad++;
        return;
    }
    at = 36;
    if (!memcmp(fb + at, "smpl", 4)) at += 68;
    if (memcmp(fb + at, "JUNK", 4) || mw_u32(fb + at + 4) != 4088u - at - 8u || memcmp(fb + 4088, "data", 4)) {
        printf("BAD %s: its chunks\n", name); bad++; return;
    }
    if (size > 4096u + len * 2u && (memcmp(fb + 4096 + len * 2, "JUNK", 4) || mw_u32(fb + 4096 + len * 2 + 4) != size - 4096 - len * 2 - 8)) {
        printf("BAD %s: its tail\n", name); bad++; return;
    }
    strcpy(base, name);
    base[strlen(base) - 4] = 0;                  /* (".wav") */
    k = (uint32_t)strlen(base);                  /* " 2" .. */
    while (k && base[k - 1] >= '0' && base[k - 1] <= '9') k--;
    if (k && k < strlen(base) && base[k - 1] == ' ') base[k - 1] = 0;
    k = (uint32_t)strlen(base);
    if (k > 8 && !strcmp(base + k - 8, " 7.5 ips")) sh = 1, base[k - 8] = 0;
    else if (k > 9 && !strcmp(base + k - 9, " 3.75 ips")) sh = 2, base[k - 9] = 0;
    strcpy(lab, base);
    for (i = 0; i < n_masters && strcmp(masters[i][0], lab); i++) ;
    if (i == n_masters) { printf("BAD %s: no master labelled \"%s\"\n", name, lab); bad++; return; }
    snprintf(mp, sizeof mp, "/LOOPS/%s", masters[i][1]);
    {
        uint32_t ms = load(mp, 0);
        if (mw_parse(rd, &ms, ms, &mw) != MW_OK) { printf("BAD %s: its master\n", name); bad++; return; }
    }
    mlen = mw.len, mrate = mw.rate;
    for (i = 0; i < mlen; i++) x[i] = (double)((i * 7u) & 0x7FFFu);
    ref = x;
    if (sh >= 1) halve(x, mlen, y1), ref = y1;
    if (sh >= 2) halve(y1, (mlen + 1) / 2, y2), ref = y2;
    if (rate != mrate >> sh || len != (mlen + (1u << sh) - 1) >> sh) {
        printf("BAD %s: rate %u len %u, not %u %u\n", name, rate, len, mrate >> sh, (mlen + (1u << sh) - 1) >> sh);
        bad++;
        return;
    }
    load(path, 0);                               /* (fb: the dub again) */
    for (i = 0; i < len; i++) {
        double v = ref[i];
        long want = v >= 0 ? (long)(v + 0.5) : -(long)(-v + 0.5);
        int got = (int16_t)mw_u16(fb + 4096 + 2 * i), d;
        if (want > 32767) want = 32767;
        if (want < -32768) want = -32768;
        d = abs(got - (int)want);
        if (d > maxd) maxd = d;
    }
    {
        uint32_t half = (1u << sh) >> 1, ls = (mw.loop[0] + half) >> sh, le = (mw.loop[1] + half) >> sh;
        int loop_ok = mw.loop[1] ? w.loop[0] == ls && w.loop[1] == le : !w.loop[1];
        printf("%s %s: %u Hz, %u samples, %u KiB, loop %u..%u%s, samples off by %d at most\n",
               maxd <= (sh ? 1 : 0) && loop_ok ? "ok" : "BAD", name, rate, len, size >> 10, w.loop[0], w.loop[1],
               loop_ok ? "" : " (NOT ITS MASTER'S)", maxd);
        bad += !(maxd <= (sh ? 1 : 0) && loop_ok);
    }
}

static void check_session(const char *path)
{
    uint32_t pieces = 0, size = load(path, &pieces), i, h = 2166136261u, num = 0, sum = 0, end = 0;
    sscanf((char *)fb, "FLUTTER SESSION 1 NUMBER %u", &num);
    for (i = 0; i < size && !end; i++) {
        if ((!i || fb[i - 1] == '\n') && !memcmp(fb + i, "END ", 4))
            end = sscanf((char *)fb + i, "END %u", &sum) == 1;
        else
            h = (h ^ fb[i]) * 16777619u;
    }
    while (i < size && fb[i] != '\n') i++;
    for (; i < size && fb[i] == '\n'; i++) ;
    {
        int ok = size == 16384u && pieces == 1u && end && i == size && (sum == h || !num);
        printf("%s session %s: number %u, %u bytes, %u piece(s), sum %s\n", ok ? "good" : "BAD", path, num, size, pieces,
               sum == h ? "right" : "WRONG");
        bad += !ok;
    }
}

static void walk(const char *path, int tapes)
{
    DIR d;
    static FILINFO fi;
    char sub[512];
    if (f_opendir(&d, path) != FR_OK) { printf("BAD: %s not opened\n", path); bad++; return; }
    chain(&d.obj, d.obj.sclust ? d.obj.sclust : fs.dirbase);
    for (;;) {
        if (f_readdir(&d, &fi) != FR_OK || !fi.fname[0]) break;
        snprintf(sub, sizeof sub, "%s/%s", strcmp(path, "/") ? path : "", fi.fname);
        if (fi.fattrib & AM_DIR) { walk(sub, tapes || !strcmp(sub, "/TAPES")); continue; }
        if (!strcmp(path, "/LOOPS") && strlen(fi.fname) > 4 && n_masters < 16 && fi.fname[0] != '.') {
            label(masters[n_masters][0], fi.fname);
            strcpy(masters[n_masters++][1], fi.fname);
        }
        if (!strcmp(path, "/SESSIONS")) { check_session(sub); continue; }
        if (tapes) {
            uint32_t p = 0;
            FIL f;
            if (f_open(&f, sub, FA_READ) == FR_OK) p = chain(&f.obj, f.obj.sclust), f_close(&f);
            printf("tape %s %u bytes, %u piece(s)\n", sub, (uint32_t)fi.fsize, p);
            continue;
        }
        {
            uint32_t pieces = 0, size = load(sub, &pieces), h = 2166136261u, i;
            for (i = 0; i < size; i++) h = (h ^ fb[i]) * 16777619u;
            printf("file %s %u %08x %u\n", sub, size, h, pieces);
        }
    }
    f_closedir(&d);
}

int main(int argc, char **argv)
{
    DIR d;
    static FILINFO fi;
    uint32_t cl, fat_used = 0, k;
    if (argc < 2) return 2;
    img = fopen(argv[1], "rb");
    if (!img) return 1;
    fseek(img, 0, SEEK_END);
    nsec = (uint32_t)(ftell(img) / 512);
    if (f_mount(&fs, "", 1) != FR_OK) { puts("BAD: not mounted"); return 1; }
    H[23] = MW_HALF_MID;
    for (k = 0; k < 12; k++) H[23 + 1 + 2 * k] = H[23 - 1 - 2 * k] = MW_HALF_TAP[k];
    used = calloc(fs.n_fatent, 1);
    walk("/", 0);
    if (f_opendir(&d, "/TAPES") == FR_OK) {
        while (f_readdir(&d, &fi) == FR_OK && fi.fname[0])
            if (!(fi.fattrib & AM_DIR) && strlen(fi.fname) > 4 && !strcmp(fi.fname + strlen(fi.fname) - 4, ".wav"))
                check_tape(fi.fname);
        f_closedir(&d);
    }
#if FF_FS_EXFAT
    if (fs.fs_type == FS_EXFAT) {
        static BYTE sec[512];
        uint32_t i, csz = fs.csize * 512u;
        disk_read(0, sec, clst2sect(&fs, fs.dirbase), 1);   /* the bitmap's and the up-case table's (the top's first) */
        for (i = 0; i < 512u; i += 32u)
            if (sec[i] == 0x81 || sec[i] == 0x82) {
                uint32_t c0 = ld_32(sec + i + 20), n = (ld_32(sec + i + 24) + csz - 1u) / csz;
                for (cl = c0; cl < c0 + n && cl < fs.n_fatent; cl++) {
                    if (used[cl]) shared++;
                    used[cl] = 1, n_used++;
                }
            }
        for (cl = 2; cl < fs.n_fatent; cl++) {
            if (!((cl - 2u) & 4095u)) disk_read(0, sec, fs.bitbase + (cl - 2u) / 4096u, 1);
            fat_used += sec[((cl - 2u) >> 3) & 511u] >> ((cl - 2u) & 7u) & 1u;
        }
    } else
#endif
    {
        FFOBJID o;
        memset(&o, 0, sizeof o);
        o.fs = &fs;
        for (cl = 2; cl < fs.n_fatent; cl++)
            fat_used += get_fat(&o, cl) != 0;
    }
    printf("clusters: %u used by the files and folders, %u in the %s, %u shared%s\n", n_used, fat_used,
           fs.fs_type == FS_EXFAT ? "bitmap" : "FAT", shared, n_used == fat_used && !shared ? "" : " BAD");
    bad += n_used != fat_used || shared;
    printf("check: %s (%u bad)\n", bad ? "BAD" : "ok", bad);
    return bad != 0;
}
