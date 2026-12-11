/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 flutter contributors */
/* flutter: the app's half of the contract with fm1-base (device/unity.c, host/plat_host.c). */
#pragma once
#include <stdint.h>
#include "plat.h"

#define APP_NAME "FLUTTER"
#ifndef APP_VERSION                     /* a dev build's; a release's comes from tools/build.sh: X.Y-BETA (D7) */
#define APP_VERSION "DEV-BETA"
#endif
#define APP_SPLASH_RGB RGB(212, 97, 46)
#define APP_BLOCK 256u                   /* frames per audio block: 5.8 ms at 44.1 kHz */
#define APP_CANVAS_PX (120u * 84u)       /* one deck's cassette, the largest thing drawn (docs/DESIGN.md §5) */
#define APP_LOOP                         /* app_loop: the streamer, every pass of the main loop */
#define APP_BLIT_GAP                     /* app_blit_gap: the streamer between the screen's strips too */
#define APP_SPLASH                       /* app_splash: the boot screen, FLUTTER over a cassette (it plays on a moment
                                          * once the main loop runs, then the UI) */
void app_splash(void);
#define FM1B_ERASE_SLICED 1              /* a store save's erase in ~1 ms windows, the sound on between them */
void app_loop(void);
void app_blit_gap(void);

/* the store: the settings (later), the panel calibration (the platform's), the debug log saved (app/dbg.c) */
enum { OBJ_SETTINGS, OBJ_PANEL, OBJ_LOG, OBJ_NOBJ };
#define APP_STORE_MAP {0xFC000u, 0xDC000u, 0xDE000u}

/* the debug stats' app bytes (fm1.toml debug_stats; tools/fm1_remote.py stats): the decks' dropouts and the
 * streamer's longest gap */
#define APP_STATS
#define APP_STATS_LAYOUT "drops 2 io 1 gap_ms 2 cpu_max 1 playing 1"
#define APP_STATS_QUIET

/* the contract: the platform calls these */
void app_init(void);
void app_render(int32_t *lr, uint32_t n, uint32_t master_q12);
void app_panic(void);
void app_ui_init(void);
void app_frame(void);
void app_input_only(void);
void app_say(const char *a, const char *b);
