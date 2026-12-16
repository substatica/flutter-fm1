/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 flutter contributors */
/* flutter's own part of the browser emulator (docs/DESIGN.md §8.3): included last in app.wasm (fm1-base's
 * web/emu/emu_web.c, app.h's APP_WEB), never in the firmware. The USB stick: its sectors are the worklet's
 * (app/web/emu/app_worklet.js, stick_move), at the speed of the stick we measured; plugged in and pulled out by the
 * page as a real one is by hand. And what the tests look at: the app's state by name, the debug log. */
#define WEB_EXPORT __attribute__((used, visibility("default")))

/* n sectors from lba to (write) or from the worklet's stick: 0, or not 0: failed */
__attribute__((import_module("env"), import_name("stick_move"))) extern int stick_move(uint32_t lba, void *buf,
                                                                                       uint32_t n, int write);

/* a 4 KiB page in 4.3 ms, about 940 KiB/s: the first stick's, read on the FM-1 (docs/DESIGN.md §3) */
#define WEB_CMD_US 500
#define WEB_SECTOR_US 470

static uint32_t web_n;                          /* its sectors; 0: none in */
uint32_t web_stick_sectors(void) { return web_n; }
int web_stick_move(uint32_t lba, void *buf, uint32_t n, int write) { return stick_move(lba, buf, n, write); }

WEB_EXPORT void web_stick(uint32_t sectors)     /* a stick of that many sectors plugged in; 0: pulled out */
{
    uhs_cmd_us = WEB_CMD_US;
    uhs_sec_us = WEB_SECTOR_US;
    if (web_n)
        usbh_cmd("unplug", "", "", "");
    web_n = sectors;
    if (sectors)
        usbh_cmd("stick", "web", "", "");
}

/* the USB PORT row: 0 COMPUTER, 1 STICK, 2 STICK + TEST; and turned to STICK, as K1 turns it */
WEB_EXPORT uint32_t web_port(void) { return drv.on; }
WEB_EXPORT void web_port_stick(void)
{
    if (!drv.on)
        drv_switch(1);
}
WEB_EXPORT uint32_t web_stick_up(void) { return rack_stick; }   /* 1: the stick's library is the rack's */

/* a value by its name (app_expect's names), written to web_name_buf: -2147483648, no such name */
static char web_name[64];
WEB_EXPORT char *web_name_buf(void) { return web_name; }
WEB_EXPORT int32_t web_value(void)
{
    int got = 0;
    web_name[sizeof web_name - 1u] = 0;
    return app_expect(web_name, &got) ? got : INT32_MIN;
}

/* the debug log: the ring, and the bytes written to it since the log began */
WEB_EXPORT char *web_log(void) { return dbg.t; }
WEB_EXPORT uint32_t web_log_w(void) { return dbg.w; }
WEB_EXPORT uint32_t web_log_size(void) { return FLOG_RING; }
