# Sources and licences

This file lists every outside source *flutter* reads, imports or takes ideas from, with its licence and how we may
use it. Add an entry **before** importing code. When files land, update the entry's "Used here" column. A
release's credits and its `LICENSES/` folder are built from this file.

*flutter* is **GPL-3.0-only**. The rules:

- **GPL-3.0(-only) code** may be imported. Keep the original copyright and SPDX headers. Mark our changes with
  "(flutter)" and list them in the file's header.
- **MIT, Apache-2.0 or MPL-2.0 code** may be imported into the GPL-3.0 whole. Keep the file's own licence notice
  in the file, and ship the licence text in `LICENSES/`.
- **No licence, or "all rights reserved":** ideas only. Copy no code, assets, text or UI art. Credit it as
  inspiration if wanted.
- **Assets** (fonts, icons, samples) are checked separately from code.
- **Trademarks** (Teenage Engineering, OP-1, Mutable Instruments, Clouds, Make Noise, Chase Bliss, Roland, M-VAVE
  and others) are named only to say where an idea or code comes from. No affiliation or endorsement is implied.

## Log

Everything was retrieved 2026-12-10 unless noted. The commits listed are the ones read.

### Code: the platform, imports and build

| # | Source | Author | Licence | Commit | What we take | Status | Used here |
| --- | --- | --- | --- | --- | --- | --- | --- |
| 1 | [fm1-base](https://github.com/charlesvestal/fm1-base) | Charles Vestal, with Leo Kuroshita and others (its CREDITS.md) | MPL-2.0 (per file); a few opt-in parts are GPL-3.0-only | `4ac1a169be2d95da77b4b82c9fddfcf78f64ac68` | **The platform**: screen, panel, audio, MIDI, FatFs R0.16 (`lib/fatfs`), the SD card's streams, build and install tools | ✅ to use, not vendored | Fetched into `platform/` by `tools/fetch_platform.sh`. `app/app.c` follows its `template/app.c` (the contract, `app_say`, the input loop). Patched by `patches/fm1-base/0001-usb-drive.patch` (the USB stick's `plat_drive_*`) `0002-exfat.patch` (fm1.toml `exfat`; in FatFs's `ff.c`, under FatFs's own licence, exFAT's percent in use worked out in 32 bits), `0003-site-without-emu.patch` (`tools/make_site.py` and `tools/manual_html.py`: `--no-emu`, a site with no browser emulator, and the pages' header for a title in any case, 2026-12-15) and `0004-site-install-words.patch` (`tools/make_site.py`: `app/site/install.html` on the installer's page, 2026-12-16), and `0005-emu-stick.patch` (`host/plat_host.c`: the stick's sectors from the app in the browser, a loop waiting for a read, 2026-12-16), DESIGN §3 and §8.3, changes marked "(flutter)" in each file. Its browser emulator (`web/emu`, with parts `reboot`, `midi` and `resample` by Henri David) is built as it is, with our stick beside it (`app/web/`, `app/web.c`: our own, written to its hooks), and `tests/emu_test.mjs` runs its `tests/emu_harness.mjs` (used, not copied), 2026-12-16. `app/stick.c` finds a master's sectors from FatFs's fast-seek map (`cltbl`'s layout, made by `f_lseek(CREATE_LINKMAP)`), walked as `ff.c`'s `clmt_clust` walks it: re-written in `app/wav.h` (`mw_sector`), read 2026-12-11. `app/dub.c` makes a dub's file in one piece with `f_expand` and finds where it lies from the same map (`ff.c`'s `f_expand`, and what `CREATE_LINKMAP` leaves in a map too small, read 2026-12-12: used, nothing copied). `tests/host/stick_img.c` and `stick_check.c` compile its FatFs on the PC to make and check stick images, as its `tests/sd_test.c` does (used, not copied). `app/docs/MANUAL.md` and `app/site/landing.md` follow `template/docs/MANUAL.md` and `template/site/landing.md` (MPL-2.0), where its `tools/make_site.py` looks for them: their outline and a few sentences adapted (installing, safe mode and update mode, the trademark line), 2026-12-12. Read 2026-12-16, nothing taken: its `main` at `72e48cbb30`, 73 commits on, which has a USB drive of its own (`usb_drive`, `device/usbdisk.c`, `device/drive.c`: 2026-12-11, after the pin), reads waiting on the main loop, no MIDI device beside the drive; and Song Position Pointer from the TRS jack. |
| 2 | [felucca-bsp](https://github.com/hugelton/felucca-bsp) | Leo Kuroshita (Hügelton Instruments); USB host by Kerem Kilic and Adrien Tibi (MPL permission in its NOTICE) | MPL-2.0 | `90fca9db7c30a8c012bed75b9ba5d6451d8c07fb` (the commit #1 pins) | Chip layer, USB device mode and the USB host (MIDI) | ✅ to use, not vendored | Fetched with #1. Patched by `patches/bsp/0001-usb-host-msc.patch`: mass storage in its USB host (`FELUCCA_USB_HOST_MSC`, DESIGN §3), changes marked "(flutter)" in each file. Read 2026-12-16, nothing taken: its `main` at `135fe4ba3a`, 18 commits on: its own mass-storage host (`FELUCCA_USB_HOST_MSC`, 2026-12-11, after the pin), two MIDI devices behind a hub by turns (`FELUCCA_USB_HOST_DEVS`), and a fix for reads whose DMA wrote past the buffer (ours already keeps 68 bytes' room or reads through `ud_bounce`). |
| 3 | [murmur](https://github.com/substatica/murmur-fm1) | murmur contributors | GPL-3.0-only (its own code); `reverb.c` MIT (#4) | `e13c0122502923acffe84f2896acdff1fe1ce827` | `app/dsp/reverb.c` and `tests/wav.h`, unchanged. The echo's design (`app/dsp/echo.c`: an int16 line, TIME gliding like tape, a low-pass in the loop). The repo's conventions (layout, tests, patches, fetch script, CI) | ✅ imported | `app/dsp/reverb.c`, `tests/wav.h` (headers kept, plus a "(flutter)" note). `app/dsp/fx.c`'s echo follows `echo.c`, credited there. `tools/fetch_platform.sh`, `tools/build.sh` and `.github/workflows/build.yml` follow murmur's |
| 4 | [Mutable Instruments eurorack](https://github.com/pichenettes/eurorack), `clouds/` | Emilie Gillet | MIT | `f4cfa7697095a28d292bff758beb51deb49b5a86` | The reverb (`clouds/dsp/fx/reverb.h`), through murmur's C port (#3) | ✅ imported via #3 | `app/dsp/reverb.c` (MIT notice kept in full) |
| 5 | JieLi AC79 SDK `AC79NN_SDK_V1.2.1` (gitee Jieli-Tech/fw-AC79_AIoT_SDK) | JieLi Technology | Apache-2.0 | `d179b4484759423312073f5fbb232501aa491047` | (a) Three files packed into the `.fwsc` (`uboot.boot`, `cfg_tool.bin`, `cfg/eq_cfg_hw.bin`), fetched at build time and not kept in the tree. (b) For M1: `cpu/wl82/usb/host/usb_bulk_transfer.c`, `usb_storage.c` and `.h`, and `include_lib/driver/cpu/wl82/asm/usb.h`, read 2026-12-11 for the USB0 host's bulk transfers (TXMAXP and RXMAXP 0xFF, a packet's DMA straight into the caller's buffer) and a stick's start-up order (GET MAX LUN with its failure ignored, INQUIRY, TEST UNIT READY with REQUEST SENSE, READ CAPACITY; 512-byte sectors only). For stage 2, also read 2026-12-11: `include_lib/driver/cpu/wl82/asm/WL82.h`, `irq.h` and `hwi.h`, for USB0's registers and its interrupt. USB0's controller interrupt is number 9 (`IRQ_USB_CTRL_IDX`), and its SIE interrupt is enabled by CON0 bit 11 (`SIEIE`, in `usb.h`). USB0 has no multi-packet transfer registers: the SDK's `CONFIG_USB_SUPPORT_MRX_TX` belongs to its other controllers | (a) ✅ build only; (b) 🔍 read, ideas only (no code copied) | (a) fm1-base's build. (b) `patches/bsp/0001-usb-host-msc.patch` (written new, MPL-2.0): its register values, the start-up's order, and the interrupt's number and enable bit |
| 6 | JieLi pi32v2 toolchain (clang 4.0.1) | JieLi | Toolchain, not distributed | — | Build only | — | — |
| 7 | [PHREAK](https://github.com/dagnazty/phreak-fm1) 1.9, `firmware/src/usbstick.c`, `firmware/hal/fm1_usb.h` (host-mode part), `tests/usbstick_test.c` | dag (dagnazty); based on SLOOP (isod89) and Felucca (Leo Kuroshita) | GPL-3.0-only (SPDX headers) | `a5b32b3c1ed9b4618fc6dfc0089ddec3646a615d` (2026-11-06) | **The only FM-1 code found that reads a USB stick** (read 2026-12-10, again 2026-12-11 for M1): host mode on USB0 (after the AC79 SDK's `usb_h_sie_init`), enumeration of a stick, bulk-only transport (CBW, data, CSW), INQUIRY, TEST UNIT READY with REQUEST SENSE retries, READ(10), recovery from a stalled bulk IN. Taken as ideas: host EP1 as the stick's OUT and EP2 as its IN, the pipes' setup values (TXCSR1 0x48, RXCSR1 0x90, bulk type 0x20 \| endpoint), and a stall cleared with CLEAR_FEATURE and then the toggle. These are the same values the AC79 SDK and felucca-bsp's own MIDI host use. After the first device test failed (2026-12-11), its transfers' details became the start's second way (DESIGN §3): no GET MAX LUN, the target endpoint written before each packet, an OUT packet done once TxPktRdy clears, only its pipes' registers written, and a control read's status stage zero bytes long (its EP0 count set to 0). In the third device test that way started the stick where the first design did not, so both of the start's ways now do their transfers that way | 🔍 read, ideas only (no code copied) | `patches/bsp/0001-usb-host-msc.patch` is written new, not ported from it, so the patched felucca-bsp files stay MPL-2.0 (DESIGN §3) |
| 24 | [SAMPLA](https://danzaimusic.com/firmware/sampla/) 1.6 (2026-12-05): its manual's pages (USB drive, streams, FAQ, install), read 2026-12-11 | DanZai (DanZai Music) | GPL-3.0 (its pages: "The source is in the SAMPLA-1.6-source zip") | — (the source zip is not linked anywhere on its site; not read) | **An FM-1 firmware that reads and writes a stick while it plays**: FAT32 and exFAT, songs saved to `/SAMPLA`, up to four WAVs streamed from the stick beside the sampler's own sound, a drive pulled out taken back within 3 s, the port the drive's alone while it streams (no computer meanwhile). Its numbers: two 44.1 kHz mono streams play fine; three or four want 22 kHz files (DESIGN §3, the gate) | 🔍 manual read; source not available | Candidate for M1, if its source comes (GPL-3.0 entitles a user of the firmware to it). Until then, facts from its manual only |
| 25 | [TinyUSB](https://github.com/hathach/tinyusb) `src/class/msc/msc_host.c`, `src/portable/mentor/musb/hcd_musb.c` | Ha Thach and contributors | MIT | `f2710fc64efe8ead185861ac586bd4d7cf1339c1` (2026-12-11; `msc_host.c` read the same day, `hcd_musb.c` listed, not read) | For M1: a mass-storage host class that never blocks (each command's completion a callback). Taken as ideas: BOT's stages (CBW, data, CSW, a failed stage ending the command) and its reset recovery (the reset, then the IN's halt and the OUT's cleared). `hcd_musb.c` is a host driver for Mentor's MUSB controller, which the FM-1's USB controller looks to be derived from (its POWER, DEVCTL and ReqPkt); a candidate for stage 2 | 🔍 `msc_host.c` read, ideas only (no code copied); `hcd_musb.c` not read | `patches/bsp/0001-usb-host-msc.patch` (written new): the transport's stages and recovery |
| 26 | [CherryUSB](https://github.com/cherry-embedded/CherryUSB) `class/msc/usbh_msc.c`, `port/musb/usb_hc_musb.c` | sakumisu and contributors | Apache-2.0 | `e4180f3bae9e68696ed87d0af6c80792939ff497` (2026-12-11; files listed, not read) | Candidate for M1: a mass-storage host class (READ(10), WRITE(10), FatFs glue) and an MUSB host driver | 🔍 listed, not read | — |
| 27 | The WAVE file format: Microsoft and IBM's *Multimedia Programming Interface and Data Specifications 1.0* (1991, RIFF and WAVE), `WAVE_FORMAT_EXTENSIBLE`, and the `smpl` chunk's sampler loops (as computer samplers write it) | Microsoft, IBM; the MMA | Public formats | — | A library master's header: its chunks, the PCM format, the data chunk, the first loop (DESIGN §3, Masters and dubs) | ✅ written here from the formats | `app/wav.h` (`mw_parse`), `tests/wav_test.c` |
| 28 | [Emscripten](https://github.com/emscripten-core/emscripten) 6.0.10, with LLVM's compiler-rt and musl | The Emscripten authors; LLVM; Rich Felker and others | MIT (Emscripten also under the University of Illinois licence; musl MIT; compiler-rt Apache-2.0 with LLVM exceptions) | 6.0.10 | Builds the browser emulator (`tools/build.sh --web`); small parts of its C library are linked into `app.wasm` and `stick.wasm` | ✅ to use, not vendored | `app/build/emu` (2026-12-16) |
| 23 | IMA ADPCM (the Interactive Multimedia Association's *Recommended Practices for Enhancing Digital Audio Compatibility in Multimedia Systems*, 1992) | IMA | A public standard | — | The 4-bit ADPCM algorithm and its step and index tables, for the flash build's loops | ✅ written here from the algorithm | `app/dsp/adpcm.h` (the decoder), `tools/make_loops.py` (the encoder) |

### Hardware references

| # | Source | Author | Licence | What we take | Status |
| --- | --- | --- | --- | --- | --- |
| 8 | [m-card](https://github.com/jvitkauskas/m-card) | jvitkauskas | not checked | The FM-1 microSD mod that fm1-base's `sd = true` drives: a possible second drive (DESIGN D1, M5) | 🔍 reference only |
| 9 | [m-vave/fm1_open](https://github.com/m-vave/fm1_open) | M-VAVE | APP: GPL-3.0 with an SDK linking exception; engine: binary SDK under separate terms | Not used; hardware reference only | — |

### Ideas only: instruments, records and products

None of these has code we read or took. "Taken" says which idea goes where; [INSPIRATION.md](INSPIRATION.md) has
the detail.

| # | Source | Author | Where read | Taken |
| --- | --- | --- | --- | --- |
| 10 | OP-1 tape mode (tape tricks, tape speed, lift and drop); OP-1 field | Teenage Engineering | [OP-1 guide: tape mode](https://teenage.engineering/guides/op-1/original/tape-mode); [Sound On Sound: OP-1 field](https://www.soundonsound.com/reviews/teenage-engineering-op-1-field) | Tape tricks on keys, speed steps, recording at another speed, the motor seen slowing (DESIGN §4.2, §6) |
| 11 | Generation Loss MKII | Chase Bliss × Cooper FX | [quick guide (PDF)](https://www.chasebliss.com/s/Generation-Loss-MKII_Pedal_Chase-Bliss_Quick-guide.pdf) | Separate WOW and FLUTTER; FAILURE's dropouts with pitch snags, as DROPS (§4.4) |
| 12 | Morphagene | Make Noise | [Sound On Sound's review](https://www.soundonsound.com/reviews/make-noise-morphagene) | Reels as WAV files on removable storage; splices (later) |
| 13 | norns softcut | monome | Its documentation (code not read) | A deck's PRE, REC and FADE controls (§4.2, §4.3) |
| 14 | Traverse | Audio Damage | [KVR news](https://www.kvraudio.com/news/audio-damage-releases-traverse-lo-fi-tape-effect-for-macos-windows-linux-and-ios-67152) | The tape inside the echo's feedback loop (§4.5) |
| 15 | Tape practice: Eno (*Discreet Music*, *Music for Airports*), Fripp & Eno (Frippertronics), Reich (*It's Gonna Rain*), Basinski (*The Disintegration Loops*), Roland RE-201, the cassette Portastudio | — | General knowledge; [Sound On Sound: tape effects](https://www.soundonsound.com/techniques/tape-effects-reaper) | Unequal free-running loops, PRE below 1, WEAR and PRINT, the echo's heads and runaway, bounce (INSPIRATION §2) |
| 23 | *The Art of VA Filter Design*, rev. 2.1.2 (2018): the topology-preserving (trapezoidal) state-variable filter | Vadim Zavalishin (Native Instruments) | Known from the book (not fetched for this); a standard, widely published method | The per-tape FILTER's state-variable filter (DESIGN §4.4): its form only, written here, no code copied |

### Ideas only: other FM-1 firmwares

These were read for ideas and comparison (READMEs and docs; no code). The table in INSPIRATION §5 has the detail.

| # | Source | Author | Licence | Taken |
| --- | --- | --- | --- | --- |
| 16 | [The Firmware Hub](https://thefirmwarehub.com/) catalogue (`catalog.json`, 448 firmwares) | its maintainers | — | The survey of prior art. Package identities in use, to choose ours (DESIGN D7) |
| 17 | [VISCERA:TAPE](https://github.com/De-Pattern/viscera) | De-Pattern | **No licence stated** | ⛔ **Ideas only, no code or assets.** A Portastudio-style four-track looper: punch-in, bounce, per-track speed |
| 18 | [REEL-1](https://github.com/rubenbass/fm1-reel1) | Ruben Bass | MPL-2.0 | Its REC RATE trades a reel's length for bandwidth, as our tape speeds do (D3) |
| 19 | [LOOPHEADS](https://github.com/jaak-stjaaques/LOOPHEADS-public) | Jaak St-Jaaques | GPL-3.0 | Four tapes, one each with its own sound and loop |
| 20 | [AMB-1](https://github.com/charlesvestal/fm1-amb) | Charles Vestal | MPL-2.0 | Eno's unequal loops on the FM-1 |
| 21 | [fm1-tape](https://github.com/bryanf2311/fm1-tape) (`OP1_UI.md`) | bryanf2311 | not checked | An OP-1-style tape screen on the FM-1 |
| 22 | ECHOFIELD, Tekstuur, DAYV-X, hawk-chua, CHOPPAH, PT/FM, Beiwagen (repos in INSPIRATION §5) | their authors | MIT, MPL-2.0 and GPL-3.0 (per the hub) | Comparison only |

## Notes

- **GPL and JieLi's binaries.** Do not enable fm1-base's `ble = true` or `wifi = true` on JieLi's stacks. They link
  JieLi's binary libraries, which a GPL firmware cannot do (fm1-base LICENSING.md). This firmware needs no radio.
- **fm1-base's fonts** (Barlow Semi Condensed and Terminus, SIL OFL 1.1) are rasterised into the firmware. Their
  licence texts travel with a release.
- **Patches to MPL-2.0 files** (#1, #2) are published as the patches themselves, under MPL-2.0. They should be
  offered upstream once they work. The exception is a patch that ports GPL-3.0 code (PHREAK's, #7): the patched
  files are then GPL-3.0-only, and the patch says so.
- **Test audio.** The flash build's loops are made from the developer's own WAV files (`tools/make_loops.py`) into
  `local/`, which git ignores, as are the debug logs read into `local/logs/`. No audio is committed or published.
