# flutter

An Experimental Tape Machine for the M-VAVE FM-1 (JieLi AC79 / pi32v2, bare metal), an app on fm1-base and felucca-bsp. Four
decks stream loops from, and record onto, a USB stick in host mode, with tape character and send effects.
Design: docs/DESIGN.md. Sources and licences: docs/SOURCES.md. Prior art: docs/INSPIRATION.md.

## Layout

- `app/dsp/`: the engine, portable C with no hardware access, shared with the PC tests.
  - `tape.c` holds the decks, the page cache and streamer, the heads, recording and tape character.
  - `fx.c` holds the tape echo and includes `reverb.c` (MIT, from murmur).
  - `dsp.h` holds the shared helpers; `adpcm.h` decodes the flash build's loop pages.
- `app/`: the fm1-base app (`fm1.toml`, `app.h`, `app.c`) and `dbg.c`, the debug log (DESIGN §8.2). For now it is
  the flash build: four loops kept in the firmware, made by `tools/make_loops.py` into `local/loops.h`.
- `local/` (git-ignored): the user's own audio made into loops, and the debug logs `tools/flutter_log.py` reads.
  Never commit or publish anything from it.
- `platform/` (git-ignored): fm1-base and felucca-bsp at pinned commits. `tools/fetch_platform.sh` makes it and
  applies `patches/`. Never edit `platform/` without regenerating the patch from it.
- `tests/`:
  - `tape_test.c` runs the engine over `sim_drive.h`, a simulated USB stick with latency and write stalls.
  - `render.c` takes a WAV in and writes a WAV out, to hear the engine.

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
- Tape files are written only through the page cache, and `tp_sync` comes before FatFs touches a tape's file.
  Masters (the library's files, `/LOOPS`) are never written: recording onto one makes a dub in `/TAPES`.
- Run `sh tests/run_tests.sh` (in WSL or Linux) after any engine change. The JieLi toolchain is Linux x86-64 only:
  build firmware in WSL or CI (`sh tools/build.sh`), and run a change in the host simulator (`--host`) before it
  goes on the device. fm1-base allows no inline asm in app code.
- On the device, read what happened with `python tools/flutter_log.py` (the FM-1's USB serial port; `--cmd stat`,
  `--seconds N`). Log new states and failures through `dbg_log` (main loop only); the render only counts.
- Ask before installing on the FM-1.
