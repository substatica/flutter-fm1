/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 flutter contributors */
/* The browser emulator's stick as a computer sees it (docs/DESIGN.md §8.3): the firmware's own FatFs (fm1-base
 * lib/fatfs) over the page's copy of the stick's sectors, to format it, put WAVs on it and take dubs off it. Built to
 * stick.wasm by tools/build.sh --web; app/web/emu/stick/volume.js calls it. A path and a name are UTF-8 in fs_text, a
 * file's bytes go through fs_data. Each call gives 0 (or a count) when it went well, else minus FatFs's FRESULT.
 * The stick's free space is worked out here in 32-bit numbers of sectors: the stick is far below 2 TB. */
#include <math.h>
#include <stdint.h>
#include <string.h>
#include "fatfs/ff.h"
#include "fatfs/diskio.h"

#define EXPORT __attribute__((used, visibility("default")))
__attribute__((import_module("env"), import_name("disk_move"))) extern int disk_move(uint32_t lba, void *buf,
                                                                                     uint32_t n, int write);

static uint32_t nsec;
DSTATUS disk_status(BYTE p) { (void)p; return nsec ? 0 : STA_NOINIT; }
DSTATUS disk_initialize(BYTE p) { (void)p; return nsec ? 0 : STA_NOINIT; }
DRESULT disk_read(BYTE p, BYTE *b, LBA_t s, UINT n) { (void)p; return disk_move(s, b, n, 0) ? RES_ERROR : RES_OK; }
DRESULT disk_write(BYTE p, const BYTE *b, LBA_t s, UINT n)
{
    (void)p;
    return disk_move(s, (void *)b, n, 1) ? RES_ERROR : RES_OK;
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

static FATFS fs;
static FIL file;
static DIR dir;
static FILINFO info;
static char text[1024];
static uint8_t data[256u << 10];
static int wrote = FR_OK;                       /* the demo loops': the first that would not be written */

static void write_file(const char *path, const uint8_t *d, uint32_t n)
{
    FIL f;
    UINT w = 0;
    int r = f_open(&f, path, FA_CREATE_ALWAYS | FA_WRITE);
    if (r == FR_OK) {
        r = f_write(&f, d, n, &w);
        if (r == FR_OK && w != n)
            r = FR_DENIED;                      /* (full) */
        f_close(&f);
    }
    if (wrote == FR_OK)
        wrote = r;
}
#include "demo.h"

EXPORT char *fs_text(void) { return text; }
EXPORT uint32_t fs_text_size(void) { return sizeof text; }
EXPORT uint8_t *fs_data(void) { return data; }
EXPORT uint32_t fs_data_size(void) { return sizeof data; }

EXPORT int fs_format(uint32_t sectors)          /* FAT32, as a new stick comes */
{
    static BYTE work[65536];
    MKFS_PARM opt = {FM_FAT32, 0, 0, 0, 0};
    nsec = sectors;
    f_mount(0, "", 0);
    return -(int)f_mkfs("", &opt, work, sizeof work);
}
EXPORT int fs_mount(uint32_t sectors)           /* looked at afresh: the firmware may have written since */
{
    nsec = sectors;
    f_mount(0, "", 0);
    return -(int)f_mount(&fs, "", 1);
}
EXPORT uint32_t fs_free(void)                   /* sectors */
{
    DWORD n = 0;
    FATFS *f;
    return f_getfree("", &n, &f) == FR_OK ? n * f->csize : 0u;
}
EXPORT int fs_demo(void)
{
    wrote = FR_OK;
    demo_loops();
    return -wrote;
}

EXPORT int fs_dir(void) { return -(int)f_opendir(&dir, text); }      /* fs_text: the folder */
EXPORT int fs_next(void)                        /* the next one's name in fs_text: 1 a file, 2 a folder, 0 no more */
{
    int r = f_readdir(&dir, &info);
    if (r != FR_OK || !info.fname[0]) {
        f_closedir(&dir);
        return -r;
    }
    strncpy(text, info.fname, sizeof text - 1u);
    return info.fattrib & AM_DIR ? 2 : 1;
}
EXPORT uint32_t fs_size(void) { return (uint32_t)info.fsize; }       /* the one fs_next or fs_stat found */
EXPORT int fs_stat(void)                        /* 1 a file, 2 a folder, 0 not there */
{
    int r = f_stat(text, &info);
    return r == FR_NO_FILE || r == FR_NO_PATH ? 0 : r != FR_OK ? -r : info.fattrib & AM_DIR ? 2 : 1;
}
EXPORT int fs_mkdir(void)
{
    int r = f_mkdir(text);
    return r == FR_EXIST ? 0 : -r;
}

/* a new file of n bytes, in one piece if there is room for it in one (the firmware plays a file in a few pieces) */
EXPORT int fs_create(uint32_t n)
{
    int r = f_open(&file, text, FA_CREATE_NEW | FA_WRITE);
    if (r == FR_OK && n)
        f_expand(&file, n, 1);
    return -r;
}
EXPORT int fs_open(void) { return -(int)f_open(&file, text, FA_READ); }
EXPORT int fs_write(uint32_t n)
{
    UINT w = 0;
    int r = f_write(&file, data, n, &w);
    return r != FR_OK ? -r : w == n ? 0 : -(int)FR_DENIED;           /* (full) */
}
EXPORT int fs_read(void)                        /* the bytes read: 0 at its end */
{
    UINT n = 0;
    int r = f_read(&file, data, sizeof data, &n);
    return r != FR_OK ? -r : (int)n;
}
EXPORT int fs_close(void) { return -(int)f_close(&file); }

/* a file or an empty folder gone; a file's bytes are zeroed first, so that the page need not keep them */
EXPORT int fs_remove(void)
{
    if (f_open(&file, text, FA_READ | FA_WRITE) == FR_OK) {
        uint32_t left = (uint32_t)f_size(&file);
        UINT w = 1;
        memset(data, 0, sizeof data);
        while (left && w) {
            uint32_t k = left < sizeof data ? left : (uint32_t)sizeof data;
            if (f_write(&file, data, k, &w) != FR_OK)
                break;
            left -= k;
        }
        f_close(&file);
    }
    return -(int)f_unlink(text);
}
