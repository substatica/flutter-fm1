# flutter

An Experimental Tape Machine for the M-VAVE FM-1 (JieLi AC79 / pi32v2, bare metal), an app on fm1-base and felucca-bsp. Four
decks stream loops from, and record onto, a USB stick in host mode, with tape character and send effects.
Design: docs/DESIGN.md. Sources and licences: docs/SOURCES.md. Prior art: docs/INSPIRATION.md.

## Layout

- `app/dsp/`: the engine, portable C with no hardware access, shared with the PC tests.
  - `tape.c` holds the decks, the page cache and streamer, the heads, recording and tape character.
  - `fx.c` holds the tape echo and includes `reverb.c` (MIT, from murmur).
  - `dsp.h` holds the shared helpers; `adpcm.h` decodes a developer's build's loop pages.
- `app/`: the fm1-base app (`fm1.toml`, `app.h`, `app.c`), `dbg.c`, the debug log (DESIGN §8.2), `stick.c`, the
  library (SAVE's page lists the stick from its top; chosen WAVs go on the rack, a file refused says why), `dub.c`,
  Make dub (a WAV copied onto a tape in `/TAPES`), `preview.c`, the library's preview (PLAY: a WAV heard from the
  stick, mixed in after the engine), `session.c`, the session (the rack, the decks and the settings kept in
  `/SESSIONS` by itself, put back as the stick goes in), `midi.c`, MIDI in (Start, Stop and Continue;
  control and program changes: the manual's part 10), `drive.c`, the USB PORT row and the stick's test, and `wav.h` (WAVs read; the
  tapes' format; the half-band). No tapes are built in: a developer's build has loops in the firmware only if
  `local/dev_loops.h` (`tools/make_loops.py`) is there.
- `local/` (git-ignored): the user's own audio made into loops, and the debug logs `tools/flutter_log.py` reads.
  Never commit or publish anything from it.
- `platform/` (git-ignored): fm1-base and felucca-bsp at pinned commits. `tools/fetch_platform.sh` makes it and
  applies `patches/`. Never edit `platform/` without regenerating the patch from it.
- `tests/`:
  - `tape_test.c` runs the engine over `sim_drive.h`, a simulated USB stick with latency and write stalls.
  - `render.c` takes a WAV in and writes a WAV out, to hear the engine.
  - `host/`: the firmware's suites in the host simulator (`run_host_tests.sh`: drive, library, rack, dub, sync,
    session, midi, each on a FAT32 and an exFAT stick; `screens` makes the manual's screenshots), over stick images `stick_img.c` makes,
    `stick_check.c` checking the dubs and the sessions after.
- `app/docs/MANUAL.md` (the player's manual, its screenshots in `app/docs/img`) and `app/site/landing.md`: where
  fm1-base's site tool looks for them. `tools/make_site.sh X.Y` makes the site (release build, installer, manual)
  in `app/build/site`, with the browser emulator.
- `app/web.c` and `app/web/`: our part of the browser emulator (DESIGN §8.3; `sh tools/build.sh --web`, Emscripten):
  its USB stick (`emu/stick/`, `stick/stick_fs.c`), the page's panel for it (`emu/app.js`) and the worklet's side
  (`emu/app_worklet.js`). `emu/stick/session.txt` is made by `node tests/emu_test.mjs --session`.

## Rules

- Power-on must always be USB device mode. Host mode (the stick) is a runtime switch and is never persisted, so the
  FM-1 can always be reflashed.
- License: GPL-3.0-only. Imported files keep their copyright and licence headers. Mark changes inside them with
  "(flutter)" and list them in the file's header. Never enable `ble`/`wifi` on JieLi's binary stacks (GPL conflict).
- Log every outside source (code read, imported, or used for ideas) in docs/SOURCES.md, with its licence and commit,
  **before** importing anything. Unlicensed sources (such as VISCERA:TAPE) are ideas only.
- Engine code (`app/dsp`):
  - Single-precision floats and 32-bit integers only. No doubles, no libm, no 64-bit multiplies (the pi32v2's CPU
    fault).
  - The render runs in the audio interrupt, so it never waits on the drive. Only `tp_stream` (main loop) touches the
    drive, through `tp_io_t`, and it never blocks.
  - The page slot states (EMPTY/LOADING owned by the streamer, CLEAN/DIRTY/FLUSHING by the render) are the only
    handshake between the two; keep the ordering in `tp_finish`.
- No PSRAM: account for every large buffer in docs/DESIGN.md §5.
- Tape files are written only through the page cache (or, while a dub is made, by `dub.c`'s raw page writes into its
  own `DUB.TMP`, checked against its sectors, before it is named or on the rack), and `tp_sync` comes before FatFs
  touches a tape's file. The session's two files in `/SESSIONS` are written by `session.c` alone, raw pages within
  their own sectors.
  Masters (the library's files: any WAV outside `/TAPES`) are never written: recording onto one makes a dub in `/TAPES`.
- Run `sh tests/run_tests.sh` (in WSL or Linux) after any engine change, and `sh tests/run_host_tests.sh` after a
  change to the app's stick, library, dub, session or MIDI code (and `screens` when the screen changes, for the manual). The JieLi toolchain is Linux x86-64 only:
  build firmware in WSL or CI (`sh tools/build.sh`), and run a change in the host simulator (`--host`) before it
  goes on the device. fm1-base allows no inline asm in app code.
- After a change to the emulator's part, or to the stick or session code it runs: `sh tools/build.sh --web` (WSL), then
  `node tests/emu_test.mjs` and `node tests/emu_browser.mjs` (Node 22 or later; on Windows too).
- On the device, read what happened with `python tools/flutter_log.py` (the FM-1's USB serial port; `--cmd stat`,
  `--seconds N`). Log new states and failures through `dbg_log` (main loop only); the render only counts.
- Ask before installing on the FM-1.
