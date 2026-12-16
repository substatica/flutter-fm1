# flutter: design

flutter, an Experimental Tape Machine for the M-VAVE FM-1 that keeps its loops on a USB stick.
This document covers how it is built
and why. Where the ideas come from: [INSPIRATION.md](INSPIRATION.md). Sources and licences: [SOURCES.md](SOURCES.md).

**Status (2026-12-10):** milestone 0. The tape engine and the send effects run and are tested on a PC, over a
simulated drive (§8). No firmware exists yet: the next step is the USB drive on the FM-1 (§9, M1).

## 0. The idea

Four tape players, each running a loop of its own length, so they drift against each other as Eno's loops do. The
loops play from, and record onto, a USB stick plugged into the FM-1. A loop is a tape. It runs at any speed, forwards
or backwards, and starts and stops with a motor's inertia. It wobbles (wow and flutter), saturates, dulls, hisses and
drops out. While recording, it can wear a little more on every pass, as Basinski's loops did. A three-head tape
echo and a reverb sit on sends.

The stick also carries loops between the FM-1 and a computer, as plain WAV files in both directions.

**Why a stick.** The FM-1 has about 512 KiB of RAM and no PSRAM. Every tape looper on the FM-1 so far keeps its
audio in the FM-1's own memory, so its loops last seconds. VISCERA:TAPE holds 2.4–4.8 s a track, and REEL-1 a
2.7 s reel at 44.1 kHz ([INSPIRATION.md](INSPIRATION.md) §5). Streaming from a stick lifts that limit: four loops of
minutes each, with RAM used only as a window onto them.

## 1. Platform facts

| | |
| --- | --- |
| SoC | JieLi AC79 (WL82), dual-core pi32v2 with a single-precision FPU, 360 MHz (396 optional) |
| RAM | ~512 KiB on chip, **no PSRAM**. fm1-base gives an app a 336 KiB pool plus 96 KiB of RAM, or one budget of 464 KiB with `ram_layout = "packed"` |
| Audio | I2S at ~44,117.6 Hz; the app renders 256-frame blocks of 24-bit stereo (5.8 ms) |
| USB | One USB-C port, full speed (12 Mbit/s). Device mode (a computer) or, at run time, host mode. **The FM-1 does not power its port**: a stick needs an OTG Y cable with a charging input, or a powered hub (as murmur's audio interface does). Not every hub works: see §3 |
| Inputs | No analog audio input. Keys (27), 4 knobs, 3 encoders, MASTER, 14 buttons, TRS MIDI in |
| Toolchain | JieLi clang 4.0.1, Linux x86-64 only (WSL locally: `~/.jieli/toolchain`, `~/fw-AC79_AIoT_SDK`) |
| Platform | [fm1-base](https://github.com/charlesvestal/fm1-base) on [felucca-bsp](https://github.com/hugelton/felucca-bsp), pinned (`tools/fetch_platform.sh`), as murmur does |

## 2. Decisions

| # | Decision | Status |
| --- | --- | --- |
| D1 | **Storage: a USB mass-storage stick on the FM-1's port**, in host mode. FatFs for files; raw sector streaming for the tapes. The layer above the drive does not care what the drive is, so the m-card microSD mod (`sd = true`, already in fm1-base) can serve as a second drive later | proposed |
| D2 | **Power-on is always USB device mode** (the invariant that keeps updates working). Proposal: if no computer has enumerated the FM-1 within ~2 s of power-on, switch to host mode and look for a drive. OPTIONS' DRIVE switches back. Never saved | **your call** |
| D3 | **Sample files are master tapes** (§3, Masters and dubs). A deck plays a library WAV where it is, as its *master*, with every playback feature. Masters are write-protected: REC on one makes a *dub*, a copy the deck records on, so library files are never written. The library can also make a dub on request: for a file too heavy to stream, or for a slower tape speed's sound. No LOAD setting. **Format of the tapes the FM-1 writes** (dubs and new recordings): mono int16 WAV, its data starting 4 KiB into the file, the file contiguous and a whole number of 4 KiB pages long; loop points in a `smpl` chunk (which computer samplers read). A dub made by REC keeps its master's sample rate. New recordings and Make dub use three tape speeds: 15 ips (44.1 kHz), 7½ ips (22.05 kHz), 3¾ ips (11.025 kHz). Each halving halves the file for the same playing time, and halves the bandwidth, so it sounds duller, as slower tape does. Make dub as built (§3) halves the master's own rate: a 44.1 kHz master's dubs are at these three rates, a 48 kHz master's at 48, 24 and 12 kHz (a fractional rate change, to 22.05 kHz, is not built) | proposed |
| D4 | **Four decks, each with its own motor** (independent loops, Eno). Later, LINK gangs them into one four-track transport (OP-1, Portastudio) | proposed |
| D5 | **What gets recorded: the output.** The FM-1 has no audio input, so it records what it plays, the decks' mix with the effects: onto an armed tape (bouncing, sound on sound) or into a new file (§6, REC). A computer's audio is left for now: the FM-1 has one USB port, so with a computer on it there is no stick to record onto (it would need the SD card mod). Later, maybe: a USB audio interface beside the stick behind a powered hub, which needs a host that serves two devices; a voice on the keys, as the OP-1 records its synths | decided |
| D6 | **The engine** is portable C, tested on a PC over a simulated drive, as murmur's is | done (M0) |
| D7 | **Package identity** `FM-1_827` (dev `FM-1_82700`, releases `FM-1_827XXYYZZ`): unused in The Firmware Hub's catalogue of 448 firmwares, 2026-12-10. Check it again before the first release. **Every version and release is a beta for now** (2026-12-11): releases `X.Y-beta` (`tools/build.sh` adds `-beta`, keeps `-beta2` and so on, and refuses another suffix; the version `X.Y-BETA`, the package `flutter-X.Y-beta.fwsc`), dev builds `DEV-BETA`, BETA on the boot screen, "Beta." first in the package's description | proposed |
| D8 | GPL-3.0-only, as murmur (the reverb is MIT, kept as such) | proposed |
| D9 | **Name: flutter**, subtitle **Experimental Tape Machine** (README, boot screen, package description). Repository and folder `flutter-fm1` | decided |

## 3. Storage

### On the stick

```
(anywhere)   the library, the master tapes: any WAV outside /TAPES (16/24-bit, mono/stereo, 8–192 kHz), copied on
             from a computer, at the top or in folders (no folder needed: one asked for would confuse); played where
             they are, never written
/TAPES/      tapes the FM-1 writes: dubs of masters ("Rain.wav", "Rain 7.5 ips.wav": Make dub names them after
             their master) and new recordings (TAPE001.WAV ...), D3's format, readable by any computer
/RECORDINGS/ the output recorded (REC001.WAV ...): 16-bit stereo WAV, loaded onto a deck as a master is
/SESSIONS/   the session, kept by itself (below): LAST A.TXT and LAST B.TXT, 16 KiB of text each
```

**File systems.** FAT32 and exFAT (as sticks over 32 GB come), through fm1-base's FatFs with its exFAT built in
(`exfat = true` in fm1.toml: `patches/fm1-base/0002-exfat.patch`, §3): long names, 512-byte sectors, LBA32 (sticks
up to 2 TB). exFAT makes FatFs's file sizes 64-bit; a WAV over 4 GiB, which only exFAT can hold, is refused (OVER
4 GB). A file in one piece on exFAT has no chain in the FAT (its entry says so); FatFs's `get_fat` makes one up for
it, so its fast-seek map (the decks' and the preview's), `f_expand` (a dub's file, the speed test's) and the dubs'
raw writes work on both alike.

**The session** (`app/session.c`, 2026-12-16). The rack in its order (each WAV's path), which tape is on which deck,
every loop's start and end, every deck's settings, speed and mute, the effects' own, the lock and its transport:
kept on the stick by itself and put back when the stick goes in again, unless RESUME SESSION (§6) is OFF.

- **When it is saved:** nothing that changes the state says so; its sum is taken four times a second, and a state
  that has changed and then rested 2 s (or kept changing for 15) is written. A change not written yet is written at
  once as the port goes back to COMPUTER or the stick's test begins. Pulled out, the stick has it as of the last save.
  Nothing is written on a stick until a WAV is put on the rack.
- **Two files, in turn.** Each has a number that goes up and, on its END line, a sum (FNV-1a) of every byte before
  it. The newest with a right sum is the session, so a stick pulled out in the middle of a write has the one before. A
  file edited on a computer has a wrong sum, so it is passed over.
- **How it is written:** as a dub's pages are. Both files are made through FatFs at their full 16 KiB, in one piece,
  as the first WAV goes on the rack (nothing plays off the stick then); after that their four pages are written raw
  into their own sectors, begun and polled, in turn with the decks' (first) and the preview's. If the state changes
  in the middle, the write is given up and begun again once it rests.
- **Put back:** the settings, then a WAV a frame onto the rack (each opened and mapped as when it is chosen), then
  the decks' tapes, **paused**, the lock's transport stopped. A WAV not found (or refused) is left out, its deck empty,
  and the top line says how many and the first one's name; the files are not written again until something changes, so
  a WAV put back where it was is found the next time. A loop is put back only if its WAV is the length it was set on.
- **Its text:** lines of words and whole numbers (`DECK 1 TAPE 2 SPEED 50 ..`, `FX ..`, `LOCK ..`, `TAPE 1 start end
  length path`); a word not known is passed over, so a later version can add some.
- Not kept: what plays and where in its loop, the page shown, solo's memory of who was on, the settings page's rows
  (those are the FM-1's, in its flash). Later: several sessions with names, chosen in the library.

**Masters and dubs.** A sample file is a master tape; a tape in `/TAPES` is a dub or a new recording. Either loads
onto a deck and plays at once. Nothing is copied to play.

- **A master plays where it is.**
  - Its pages are converted as they load: channels mixed to mono, 24 bits cut to 16.
  - Its own sample rate sets the deck's step, so a 48 kHz file plays at pitch.
  - Its loop points as it loads: the session's, if the session has them for it; else its WAV's own, the first loop
    of its `smpl` chunk, if it has one and WAV LOOPS is on (a setting, on by default, §6); else the whole tape.
  - Every playback feature works on it, as on any tape: speed, reverse, the motor, loop points and FADE, the tape
    character, level, pan and the sends.
  - Loop points set on the FM-1 are kept in the session, not written into the file. No file of their own beside
    the WAV (a `.json` for each was weighed): the session holds them, and the WAV's own are its default.
- **A master is write-protected**, like a cassette with its tab broken out. Recording, punch-in, WEAR and PRINT all
  write, so they need a dub.
- **REC on a master makes a dub and records at once:**
  - The dub keeps the master's sample rate, in mono 16-bit, so a sample's position is the same on both. The deck
    moves from one to the other without a jump.
  - The dub's file is allocated at the master's full length, in one piece (FatFs `f_expand`), at once.
  - Every page the deck records on is written to the dub, whole, because the cache holds whole pages that came
    from the master.
  - The rest of the master is copied in behind while the drive is otherwise idle. That takes about a fifth of the
    playing time at USB full speed: a minute of stereo (10.6 MB) in about 13 s. Until a page is in the dub, the
    deck reads it from the master.
  - A bitmap marks which pages are in the dub. Only one dub fills at a time, and its 4 KiB bitmap covers masters up
    to about 25 minutes at 44.1 kHz. A longer master is copied before recording starts, and the screen shows it
    winding on.
- **Make dub** (library) copies a master onto a dub before it plays: at the master's rate, or at a slower tape
  speed (7½ or 3¾ ips: fewer samples a second, so a smaller file that sounds duller). A dub holds the whole sample,
  start to end. Use it for a file too heavy to stream beside the other decks (Bandwidth, below).
- Later, maybe: write-enabling a master to record straight onto the original. That would be destructive, and clean
  only for mono 16-bit WAVs.

**The library as built (M2).** Nothing is built into the firmware (a developer's build can have loops in it, §9),
so the rack starts empty, and the decks with it. Once a stick is mounted (on STICK; on STICK + TEST, once its speed
test ends) the rack is the stick's, still empty. SAVE opens the library page (§6) on the stick's top: every WAV on
the stick is a master, wherever it is (`/TAPES` made by the first dub, below; a WAV in it goes on the rack and plays
as a master does). A folder is listed a folder at a time (`sk_list_step`, from `drv_tick`: its entries read for 4 ms
a pass of the main loop, the decks playing on; 400 entries and 8 KiB of names at most, the rest counted and left
out), its folders first, then its WAVs (any case of `.wav`) and its other sound files (MP3, AIFF, FLAC, Ogg, Opus,
M4A, AAC, WMA by their names' ends: listed dim so that choosing one can say why it does not play), each by name,
case ignored ("Take.wav" before "Take 2.wav"); files and folders starting with "." and hidden or system ones are left
out, so a Mac's `._` companions are. A file is checked only when chosen, not as it is listed. A WAV chosen is
opened once for its header (`app/wav.h`: the format, the data chunk, the `smpl` chunk's first loop) and its fast-seek
map, then closed, and goes on the rack after the tapes there (64 at most,
`RACK_MAX`), labelled as `make_loops.py` labels a loop (the name before " - ", 31 characters at most). The maps lie
one after another in a 4 KiB pool (`sk.pool`: a master in one piece takes 4 words), in the rack's order, closing up
when one comes off. A file that is not 16/24-bit PCM, mono or stereo, or is in more than 15 pieces on the stick, is
refused, the page saying why and what to do (§6, its popup: MP3 INSIDE THE WAV / CONVERT IT TO A PCM WAV; its format
tag, bits, channels and rate in the log) (a dub of one in more pieces plays: REC held). Chosen again, a WAV comes
off the rack, unless a deck plays it (a paused deck holding it is emptied). A WAV put on the rack (or a dub made)
also goes onto the first empty deck, paused, if there is one, so the first four chosen fill the four decks (asked
for, 2026-12-13); the top line says where (RACK 5, TAPE 2). The decks holding tapes are left as they are: HOME's
TAPE dial changes one. When the stick goes its tapes leave the rack, and the decks holding them are emptied (a
playing one faded out over 30 ms first). FatFs runs only with nothing under way on the stick (`sk_settle` first). A master's page is read in
up to 9 sectors at a time (`sk_stage`), so a mono 16-bit page takes one command, a stereo 16-bit page two, and a
stereo 24-bit page three. EDIT's waveforms of the masters, and its zoomed view, are read a page at a time while
the engine wants none (`side_pump`, from `stream_pump`: a page under way ended first, then the zoom's, then the
waveforms'), their frames summed as they come off the stick, and never begun in a pump run in which the engine asked
for a page. The engine's drive has each master at sector (65 + *i*) × 2^20, past a developer's build's loops, *i*
its id: a master put on the rack takes the next id not on it, counting round 4,031, so a page cached of one taken
off, or of another stick's, is never taken for a later one's (a master's first 2^28 samples, ~1.7 hours, have a
place: past that it is cut).

**Make dub as built (M2, `app/dub.c`).** REC held on a WAV in the library asks for a dub of it: the WAV is opened for its
header and where it lies (a map of up to 511 pieces: so a file in too many pieces for the rack can be dubbed, and its
dub plays), and the page asks its speed, SELECT choosing: 15 ips (the master's rate), 7½ ips (half) or 3¾ ips (a
quarter), each with its rate and its file's size (a speed whose rate would fall under 8 kHz is not offered; the last
speed chosen is offered first). REC makes it, OCT− (or REC held again) does not. Then:

- **Its file, at once (FatFs):** `/TAPES` made if it is not there; `/TAPES/DUB.TMP` made (over any left from before),
  its whole size found in one piece (`f_expand`), and where it lies read from its fast-seek map, as a master's is (one
  piece, or the dub is not made: NO ROOM IN ONE PIECE). FatFs walks the FAT from where it last allocated to find the
  room, which on a stick with space after its files is a few sectors; on one nearly full it can walk the whole FAT,
  seconds in which the decks run dry. The log says how long it took.
- **Its pages, as the stick has time:** the master's pages read as a tape's are (`sk_page` on the master's own slot,
  `SK_SRC`), halved once or twice (`wav.h`'s half-band: 47 taps, a Kaiser-windowed sinc, flat to 0.2 of the rate,
  -6 dB at 0.25, 70 dB down from 0.3; its output centred on every second input, so the dub's sample *i* is the
  master's 2*i* or 4*i*, and loop points scale with it), and the dub's pages written raw, a 4 KiB page a command
  (`sk_write`), each checked to fall within the file's sectors. They take the stick only when the engine wants no
  page (`side_pump`), in turn with EDIT's waveforms, never in a pump run in which the engine asked for one, so a
  deck waits for one dub command at most (a 4 KiB write: 9 ms on the stick tested, 17 at the longest).
- **Its header, last:** the header page (D3's format: fmt; `smpl` with the loop, if it has one; JUNK to 4088; the
  data chunk's head) written after the samples and their tail, then the file renamed (FatFs): the master's label
  (as the rack labels it), " 7.5 ips" or " 3.75 ips" after it, " 2" and on if that is taken, ".wav". So a dub cut
  short (the stick pulled out, the power gone) is only `DUB.TMP`, never a WAV, and the next dub makes it over; a dub
  stopped (REC held twice) or failed is deleted. Its loop is its master's on the rack, if one is set there, else its WAV's
  own.
- **Then on the rack,** after the tapes there (if there is room; it says so if not), and `/TAPES` listed again if it
  is the folder shown, the cursor on the dub.

One dub at a time; the decks play on, and the library can be browsed and the rack changed meanwhile. The page shows
how far it is, on the master's row and at the foot. Its buffers are the stick test's (`drv_buf`, 16 KiB), which never
runs while the library does. Masters are still never written: only the dub's own file is. A dub is a tape like any
other for now; recording onto one comes with M4.

**Streaming.** Once a deck's file is open, the decks never go through FatFs.

- FatFs's fast seek (`FF_USE_FASTSEEK`, on in fm1-base) gives each deck a map of where its file's clusters lie, so
  a file split across the stick streams too.
- The streamer reads and writes sectors directly, a 4 KiB page at a time (`tp_io_t`).
- A master is read in the sectors that cover a page's bytes, which is at most one sector more than the page. The
  data goes into one 4 KiB staging buffer and is converted into the page. A page of 24-bit stereo (12 KiB raw)
  takes three reads.
- A dub or new tape is in the engine's own format and in one piece, so a page is one read with no conversion. Only
  these are ever written (and the session's own two files, above).
- FatFs runs only while the streamer is idle. `tp_sync` writes every dirty page back before a file is closed,
  renamed or deleted.

### The USB drive (milestone 1: new platform code)

felucca-bsp's USB host enumerates devices (alone or behind one hub) and runs MIDI. murmur's patch added audio
interfaces. Neither handles mass storage.

**PHREAK already reads sticks on the FM-1** ([dagnazty/phreak-fm1](https://github.com/dagnazty/phreak-fm1) 1.9,
GPL-3.0, `firmware/src/usbstick.c`; SOURCES #7). Holding OCT+ at power-on opens LOAD FROM USB, which browses a
FAT32 stick and loads WAVs into flash. It also previews a WAV by streaming it from the stick (up to 30 s, with 0.5 s
read ahead). Its author tested it on one FM-1. It proves the hardware path, and it is where the patch starts.

**SAMPLA streams from a stick while it plays** ([SAMPLA](https://danzaimusic.com/firmware/sampla/) 1.6, DanZai,
GPL-3.0; SOURCES #24). Up to four WAVs stream from the stick beside its sampler, songs are saved onto it, FAT32 and
exFAT, and a drive pulled out is taken back within 3 s. Its manual's numbers bear on the gate: two 44.1 kHz mono
streams play fine, and three or four want 22 kHz files. If that is the port's limit and not SAMPLA's, four decks
at 15 ips (353 KB/s) will not stream and the tapes want 7½ ips (D3); M1's speed test says which. Its source is
said to be in a zip that its site does not link: under GPL-3.0 a user of the firmware may ask for it. If it comes,
its driver may be a better start than PHREAK's, as it already streams without stopping the audio and writes.
Open-source USB stacks with a mass-storage host and a driver for MUSB controllers, which the FM-1's looks to be
derived from, are references for the transport: TinyUSB (MIT, its class never blocks) and CherryUSB (Apache-2.0)
(SOURCES #25, #26).

- **What it has.**
  - Host mode on USB0, after the AC79 SDK's `usb_h_sie_init`: pull-downs on, no pull-up, `CON0 |= 0x25`.
  - Waiting for a full-speed device on DEVCTL, then a bus reset through POWER.
  - Enumeration at address 0, then SET_ADDRESS 1. It takes the first interface if it is class 08 with protocol
    0x50 (bulk-only), and its bulk endpoints.
  - Host endpoints 1 (OUT) and 2 (IN) set up with MAXP 0xFF: the SDK's way, where the DMA count sizes the packets.
  - Bulk-only transport: CBW, data a 64-byte packet at a time (ReqPkt for each IN packet), then CSW, read again
    after a stall.
  - INQUIRY; TEST UNIT READY retried with REQUEST SENSE (up to ~3 s, since some sticks are slow to wake); READ(10).
  - On a stalled bulk IN: CLEAR_FEATURE(ENDPOINT_HALT) and the data toggle reset.
  - Its own FAT32 reader (MBR or no partition table, 512-byte sectors, long names). A host test runs it on a disk
    image (`tests/usbstick_test.c`).
- **What it lacks, for us.**
  - It only reads: no WRITE(10), no READ CAPACITY.
  - It reads one 512-byte sector per command. That is three transactions (CBW, data, CSW) for every 512 bytes;
    we read 4 KiB per command.
  - Every wait is a busy loop with a 1 s timeout. It runs as a separate power-on mode with no audio interrupt, no
    TIMER5 and the device side off. Our streamer must never block (§4.1).
  - It has no hub support, no Bulk-Only Mass Storage Reset, and no unplug handling beyond a timeout.
- **What its notes confirm.**
  - A stick needs an OTG adapter with a charging port and a charger in it.
  - A stick or hub appears only when it sees 5 V from the host side. So a plain OTG adapter fails, and its notes
    say a hub that powers only its own ports does too. (PHREAK cannot use a hub anyway; felucca-bsp's host can.)
  - Sticks over 32 GB come as exFAT.

This firmware adds mass storage to felucca-bsp's host as patches, the way murmur does. The code is written new on
felucca-bsp's own host, and stays MPL-2.0 like the files it changes. Nothing is ported from PHREAK. PHREAK and the
AC79 SDK were read for the controller's register sequences, and TinyUSB's `msc_host.c` for the transport's stages
and recovery. No code was copied from any of them (docs/SOURCES.md #5, #7, #25).

- `patches/bsp/0001-usb-host-msc.patch`, behind `FELUCCA_USB_HOST_MSC` (off by default, so the host's code stays
  as it was): Bulk-Only Transport and SCSI in `usb_host.c`.
  - Enumeration takes a device without MIDI that has an interface of class 08, subclass 06 (SCSI), protocol 50
    (bulk-only), with a bulk IN and a bulk OUT endpoint. It may be on the root port or behind the hub. Packets are
    64 bytes at full speed, and a high-speed stick's 512 is taken as 64. A device with MIDI is still the MIDI device.
  - Commands: INQUIRY, TEST UNIT READY, REQUEST SENSE, READ CAPACITY(10), READ(10), WRITE(10). Only 512-byte
    sectors, up to 2 TiB. Host EP1 is the stick's OUT and EP2 its IN. A packet's DMA goes straight to or from the
    caller's buffer, through a 68-byte bounce only when it is short, unaligned or the buffer's last.
  - **Stage 1, this patch:** each command blocks the main loop until it is done, with the audio interrupt running
    on. The calls are `usb_drive_read` and `usb_drive_write`, up to 128 sectors a command. A packet the stick holds
    back waits up to 3 s. That is enough for the probe (mount, list, the speed test), but not for streaming.
  - **Stage 2, after the speed test on the device:** a command becomes a state machine (`ux`: CBW, data in or out a
    packet at a time, CSW), driven by USB0's interrupt. The speed test showed why (Bandwidth, below): packets the main
    loop waits on stop for each of the render's bursts. The interrupt is the SIE's (number 9, enabled by CON0 bit 11;
    SOURCES #5), at priority 4, above the audio (3), as fm1-base's SD read-ahead. It is on only while a command runs,
    and only it touches the SIE then. It handles each packet's end and starts the next. The main loop starts a command
    and waits for its end, and it handles the timeouts and the recovery as in stage 1. A stick's start tries the
    interrupt (a SOF comes each millisecond). If none comes, the main loop steps the same machine, as stage 1 did, and
    so it does when asked (`plat_drive_irq(0)`), and if the interrupt keeps coming with nothing pending (it then turns
    itself off). `usb_drive_read` and `usb_drive_write` still block. **Begun and polled** (`plat_drive_begin`,
    `plat_drive_poll`, the shape of `tp_io_t`, §4): a transfer is begun and left going, its commands one after
    another, and each poll looks at it. The interrupt moves its packets between polls; without the interrupt, each
    poll moves a millisecond or two of them. Only a failure waits, in the poll: the sense, or the reset recovery, and
    the command goes once more as a blocking call's does. One transfer at a time (`DRIVE_E_BUSY`). A blocking read or
    write waits for a begun transfer first and keeps its end for the poll. While one runs, the host's task watches
    the line (CON0, not the SIE) but leaves the hub's port alone, since a request to the hub would take the SIE and
    FADDR. A stick gone, or the port's mode switched, ends it `DRIVE_E_GONE`. The probe has a phase of it (below).
    Still to do for streaming: a stick `tp_io_t` in the app, and `stream_pump` not spinning on a transfer that is
    still going (today `tp_stream` returns 1 then, as the flash build's poll is never 0).
  - Recovery:
    - A data stage the stick stalls has its halt cleared, and then its CSW is read.
    - A transport that fails (a phase error, a CSW of another command, a timeout) gets BOT's reset recovery, and
      the command goes once more.
    - A stick is gone if it refuses reset recovery, if the line is quiet for 100 ms, or if its hub port changes.
      The host then looks for a device again (`UH_MSG_LOST`).
  - Messages: `UH_MSG_DRIVE` (ready) and `UH_MSG_NODRIVE` (a stick that would not start: another sector size,
    never ready, or hung).
  - **The start's ways and trace.** Both ways do their transfers as PHREAK's reader does, which work on the FM-1:
    no GET MAX LUN, the target endpoint written before each packet, an OUT packet done once TxPktRdy clears, the
    pipes' other registers left alone, and a zero-length status stage on control reads. A start whose transfers
    fail is tried again, with the stick found again:
    1. at once: 100 ms to settle after SET_CONFIGURATION;
    2. slowly: 1 s to settle, and 0.5 s between INQUIRYs.

    A stick that said no (another sector size, never ready) is not tried again. Each probe is traced from the bus
    reset: the device's descriptors, SET_ADDRESS, its interfaces (the first one's class, and a stick's endpoints),
    SET_CONFIGURATION; then the start: each command and the stage it reached, the registers at the first timeout,
    each reset recovery, and the end's reason. The probe logs the trace after every message about a device found
    (`plat_drive_trace`), "not a stick" too.

    After a start, the stick's first failure is traced as well: when, the registers at the first timeout, the
    command, its recovery, the commands after it, and why the stick was taken as gone (reset recovery refused, the
    line quiet, its hub port), with the controller's DEVCTL and FADDR and the line's state at that moment. The probe
    logs it when a test command fails, at the test's end, and when the stick is gone. A FADDR of 0 there means the
    controller's registers were cleared, as they are when the stick drops off the bus; a FADDR still set with a
    request pending means the stick stopped answering.

    Both traces also record the bus: after each root reset, at a failure, at the start's end and when the stick is
    gone. Each such event lists the controller's bus events since the last one (INTRUSB: connect, disconnect,
    babble, SOF, suspend, resume; latched in host mode by INTRUSBE, polled, as the device side does) and how many
    frames went out in 3 ms. Three frames means SOFs are going out and the stick has no reason to suspend; a
    disconnect and a connect mean the stick left the bus and came back by itself.

    Nothing is asked of a device on the root port before the controller has it (DEVCTL's FSDev, as PHREAK's reader
    waits for) and its frames go out after the reset: a root reset with no frames after it is done again (within
    the root's five tries). On the FM-1 no frames went out after the first root reset of a session, so the stick
    had been asleep for most of 100 ms when it was asked. A device on the root port that answered and then failed a
    request (SET_ADDRESS, its configuration descriptor, SET_CONFIGURATION) is reset and asked again, within the same
    tries, as a computer does. Felucca-bsp's own host does neither; that remains its behaviour without
    `FELUCCA_USB_HOST_MSC`.

    How it came to this (the device tests, all 2026-12-11, with one stick, a 4 GB "General UDisk": EP0 64 bytes, bulk
    IN and OUT both endpoint 1):
    - The first: the stick was found and configured, but INQUIRY, its first bulk command, never completed, three
      times at 3 s. The stick answered control requests throughout. The start then had one way, as first designed:
      GET MAX LUN, no settle, the pipes' every register written, a packet's endpoint set once, an OUT packet done
      once its FIFO was empty too.
    - The second said "not a stick" after 2 s. That build also read the whole device descriptor before
      SET_CONFIGURATION, for the trace's VID and PID. That read is gone again.
    - The third tried the first design and then PHREAK's way. In the first design, GET MAX LUN was answered (one
      LUN). Then INQUIRY's CBW was taken but its data never came: the IN request was still pending at the timeout
      (RXCSR1 0x20). PHREAK's way started the stick 100 ms after SET_CONFIGURATION, and the speed test passed
      (Bandwidth, below). Which of its differences the stick needed is not known. So the first design is no longer
      tried, and its flags stay in `usb_host.c` for a build that finds out.
    - The fourth had PHREAK's way first, then the same slowly. The first start failed again: INQUIRY's data never
      came, and at its timeout the controller's registers had been cleared (FADDR 0, the pipe's registers 0) with a
      device on the line, so the stick had dropped off the bus and come back. Reset recovery then timed out. The slow
      way started it, but the speed test's first 4 KiB read failed after the 512 B reads had passed, and the stick
      was gone. It then answered nothing for 14 s. So in every test the first start failed and the next one, seconds
      later, worked, and the stick also dropped off once after it had started. Its power (through the OTG Y cable
      and the charger) or the stick itself are suspected, not the transfers, which were the same as in the third
      test. Since then the slow way goes first, which costs a second at the start, and the failure trace above was
      added.
    - The fifth, with the slow way first: INQUIRY's data never came again, the registers intact this time (the IN
      request pending), so the settle did not help. Found again, the stick answered INQUIRY but then said "medium not
      present" (sense 2/3A/00) for 5 s.
    - The sixth and seventh (power plugged in first; then another OTG cable and another power source): the stick
      answered its device descriptor, then failed its configuration descriptor, so it was left as "not a stick";
      later probes had no answer at all. The stick works on a computer.
    - In every test the stick ignored the first two requests after the first bus reset and answered the third, and
      its first INQUIRY after its first configuration never completed while a later one did. Both point at a stick
      that, after its first configuration, leaves the bus and comes back, which a computer handles by enumerating
      it again. Since then the bus's events are traced, and a device that answered and then failed a request is
      asked again.
    - The eighth, with the bus traced: after the first root reset no frames went out (0 in 3 ms, the frame number
      0); at the first INQUIRY's failure and in every later look they did (about one a millisecond), with no bus
      events. So the FM-1 sent the stick no SOFs at first, and a device without SOFs suspends after 3 ms. The first
      start failed as before; the second started at once, and the speed test passed: reads 410, 439 and 457 KiB/s
      at 512 B, 4 KiB and 16 KiB a command, writes 433 and 432 KiB/s, the file read back right. Since then the host
      waits for its frames before it asks (above).
    - The ninth, with that wait: after the first root reset the controller had latched a babble and sent no frames;
      reset again, frames went out (SOF latched, about one a millisecond), and the stick answered every request the
      first time. The slow way started it 1 s after SET_CONFIGURATION, 1.6 s after the port became a host, and the
      speed test passed as in the eighth (reads 414, 439 and 453 KiB/s, writes 443 and 429 KiB/s, read back right).
      The babble may be what stops the first reset's frames. With the cause found, the 100 ms way goes first again
      (the slow one stays as the second), saving a second at the start.
    - The tenth, with the 100 ms way first: frames went out after the first reset this time (no babble), the stick
      started 104 ms after SET_CONFIGURATION, 0.48 s after the port became a host, and the speed test passed as
      before (reads 414, 442 and 455 KiB/s, writes 440 and 432 KiB/s, read back right).
    - The eleventh timed each packet (Bandwidth, below): about 131 µs from its start to its end, and only about 5 µs
      of the processor's work. It started as the tenth did, and its rates were the same.
    - The twelfth, stage 2's first build, crashed when the stick had started (CPU exception, at the write of the
      interrupt's vector). fm1-base write-protects the vectors once the boot has attached its own
      (`fm1_guard_lock_top`), so a vector attached later opens that window around the write, as its radio does.
    - The thirteenth, with that fixed: the interrupt came at the start, and the speed test passed at about twice
      stage 1's rates (Bandwidth, below), the file read back right. The audio had no late blocks.
- `patches/fm1-base/0001-usb-drive.patch`: `usb_drive = true` in fm1.toml (it needs `usb_host`) turns
  `FELUCCA_USB_HOST_MSC` on and gives the app `plat_drive_*`, as `plat_sd_*`:
  - start (FatFs mounted on the stick, as `PLAT_DRIVE_PATH`), stop, state, what (an error's words), sectors, name,
    info (the commands' counts), and raw `plat_drive_read` and `plat_drive_write`;
  - `plat_usb_host_state` is `USBH_DRIVE` while a stick is ready.
  FatFs's `diskio` takes the stick as its second drive when the SD card's is on (it never is on the FM-1). The host
  simulator stands a disk image in for the stick (`usbh stick FILE` in a script, or `FM1B_DRIVE_IMAGE`), each command
  taking its time (`FM1B_HOST_DRIVE_CMD_US`, `FM1B_HOST_DRIVE_SECTOR_US`). A stream, as `plat_sd_read_next`, comes
  with stage 2.
- `patches/fm1-base/0002-exfat.patch`: `exfat = true` in fm1.toml turns on FatFs's exFAT (`FM1B_SD_EXFAT`, on the
  device, the host and the web). In `ff.c` (FatFs's licence, kept), exFAT's percent in use, written into the
  volume's boot sector at a sync, is worked out in 32 bits: with exFAT on, it was the one 64-bit multiply the build
  found inlined beside a load (felucca-bsp docs/CPU.md).
- **The probe** (`app/drive.c`), stage 1's test on the device. The settings page's USB PORT row (§6) makes the port a
  host. A stick found is logged (its name and size) and mounted. On STICK + TEST its top is listed, then it is
  timed (on STICK its library goes on the rack at once, untimed):
  - raw reads: 256 of 512 B, 128 of 4 KiB and 64 of 16 KiB a command, each kind 4 MiB from the last, so the
    stick's own cache does not help. The 4 KiB reads go three times: first with their packets moved by the main
    loop, then by the interrupt, as every other phase is (stage 2), and then 256 of them begun and polled
    (`plat_drive_begin`) from `stream_pump`, as a tape's streamer will: each pass of the main loop and between the
    screen's strips, the next begun as soon as one ends. That phase also logs how long the main loop spent in its
    calls, and it checks its last three pages against plain reads of them;
  - writes into a scratch file, `/FLUTTER.TMP` (1 MiB, made contiguous with `f_expand`): 128 of 4 KiB, then 32 of
    16 KiB;
  - the file read back in 16 KiB and checked byte for byte, then deleted.
  Nothing else is written; the masters are only listed. Each phase logs its rate, its mean and longest
  command, and a histogram of the commands' times (under 1, 2, 5, 10, 20, 50, 100 ms, more). It also logs where its
  packets' time went, who moved them, and a histogram of the packets' times (`plat_drive_timing`). The row then shows
  "R *read* W *write* KB/S", at 16 KiB a command. Commands run for 8 ms of each pass of the main loop, so the audio
  plays on and the screen keeps up. The log waits in its RAM ring while the port is a host (§8.2).
- Tests: felucca-bsp's USB host model (`tests/run_usb_host_tests.sh`, mode `host-msc`) with a modelled stick. It is a
  BOT device on a RAM disk, and both ends' data toggles are kept. Its faults: not ready, a unit attention, a stalled
  read, a phase error, a CSW of another tag, a write held back, a hung stick (refused in both ways), one whose first
  start hangs (started by the second way), one that refuses its configuration descriptor once (asked again, started)
  or always (given up within the root's tries), one that hangs after it started (its failure traced), and pulled
  out between commands, during one, or from the hub. Transfers begun and polled are tested too: by the interrupt and
  by the main loop, direct and behind the hub (the hub's port not asked while one runs), a second refused, a blocking
  read waiting for one, a unit attention, a write given up, and the stick pulled out or the mode switched during one.

### Bandwidth

| Load | Needs |
| --- | --- |
| One deck at speed 1, 15 ips (44.1 kHz mono int16) | 88 KB/s |
| Four decks at speed 1 | 353 KB/s |
| A deck recording (sound on sound: the page read, then written back) | +88 KB/s |
| At 7½ ips / 3¾ ips | ½ / ¼ of the above |
| At speed 2 | ×2 |
| One deck playing a master: 16-bit stereo 44.1 kHz / 24-bit stereo 48 kHz | 176 / 288 KB/s |
| Recording the output into a file: 16-bit stereo 44.1 kHz / 22.05 kHz | 176 / 88 KB/s |
| A dub filling in behind (the master read, the dub written), only when the drive has time | what is left |

Four decks playing 24-bit stereo masters (1.15 MB/s) will not stream at full speed. A deck whose master cannot keep
up offers to make a dub of it.

The simulated drive (§8) at 800 KB/s with 1 ms per command:

- Four decks at speed 1: the drive is 54 % busy, with no dropouts.
- Add one deck recording, with 3 % of writes stalling 150 ms (as USB sticks do): 80 % busy, with no dropouts.
- Four decks at speed 2: 102 % busy, with dropouts.

Two things help, once M1 has measured a real stick:

- Merging adjacent pages into one command, so fewer command and status packets per page.
- Telling the player what fits: the screen shows the drive's load, and slower tape speeds cost less.

**The gate for M1:** about 500 KB/s sustained reads in 4 KiB commands, and the stick's worst write stall. If a stick
cannot do it, we drop to fewer decks, or 7½ ips by default. The first stick passes it with stage 2 (702 KB/s, below);
its worst write stall so far is 40 ms, and other sticks are still to be tried.

**Measured (stage 1, 2026-12-11)**, the probe's speed test on the FM-1 with the 4 GB "General UDisk", directly on the
port. Each command blocks, with the audio interrupt running:

| Phase | Rate | Mean command | Longest |
| --- | --- | --- | --- |
| Read 512 B a command (256) | 406 KiB/s | 1.2 ms | |
| Read 4 KiB (128) | 440 KiB/s | 9.1 ms | |
| Read 16 KiB (64) | 455 KiB/s | 35 ms | |
| Write 4 KiB (128) | 437 KiB/s | 9.1 ms | 16 ms |
| Write 16 KiB (32) | 428 KiB/s | 37 ms | 40 ms |
| The file read back, 16 KiB | 444 KiB/s, every byte right | | |

- Reads in 4 KiB commands come to 451 KB/s, about 10 % short of the gate. Four decks at speed 1 (353 KB/s) would
  keep the drive 78 % busy, and a deck recording as well would take it to about 98 %.
- The rate hardly changes with the command's size, and reads and writes run at the same rate. So a command costs
  little, and the time goes into the packets: about 140 µs for each 64 bytes, where full speed has room for about
  19 a 1 ms frame. Merging pages into longer commands would not help much.
- Where a packet's time goes (the eleventh device test, `plat_drive_timing`): about 2 to 4 µs setting it up (its
  buffer, the SIE's writes), about 131 µs from its start to its end (117 µs at 512 B a command), and 1 to 4 µs
  taking it (its count read, the packet released). One SIE register read costs 0.4 µs. So the processor's own work
  is about 5 µs a packet, and the wait is the rest. The audio render explains the wait. It takes 58 % of the
  processor (`stat`: 3.3 ms of each 5.8 ms block). While it runs, the main loop does not, so the packet under way
  ends and the bus then idles until the render is done. A packet takes about 55 µs on the wire, so the main loop's
  42 % gives about 0.42 × 64 B / 60 µs ≈ 450 KB/s, as measured. Commands of 512 B show it too: most take under 1 ms,
  and one in six takes 2 to 5 ms (a burst). fm1-base's SD read-ahead met the same and moved its transfers into an
  interrupt above the audio: 366 KB/s polled, 702 KB/s that way. So stage 2 moves the packets in USB0's interrupt
  (above). The probe now also logs, for each phase, who moved the packets and a histogram of their times. The 4 KiB
  reads go once each way.
- No write stalled for long (40 ms at most), but 160 writes is a small sample.

**Measured (stage 2, 2026-12-11)**, the same stick and test, the packets moved by USB0's interrupt (one phase by the
main loop, to compare):

| Phase | Packets moved by | Rate | Mean command | A packet's wait |
| --- | --- | --- | --- | --- |
| Read 512 B a command (256) | the interrupt | 412 KiB/s | 1.2 ms | 63 µs |
| Read 4 KiB (128) | the main loop | 428 KiB/s | 9.3 ms | 133 µs |
| Read 4 KiB (128) | the interrupt | 686 KiB/s | 5.8 ms | 57 µs |
| Read 4 KiB begun and polled (256; test 14) | the interrupt | 689 KiB/s, the last three pages right | 5.8 ms | 57 µs |
| Read 16 KiB (64) | the interrupt | 942 KiB/s | 17 ms | 56 µs |
| Write 4 KiB (128) | the interrupt | 717 KiB/s | 5.6 ms (longest 10) | 60 µs |
| Write 16 KiB (32) | the interrupt | 726 KiB/s | 22 ms | 60 µs |
| The file read back, 16 KiB | the interrupt | 731 KiB/s, every byte right | 22 ms | 56 µs |

- The render was the cause. With the main loop moving them, 7470 of the 8448 packets took under 60 µs and 194 took
  over 3 ms (a burst). With the interrupt, none took over 1 ms.
- **The gate is passed:** 686 KiB/s (702 KB/s) in 4 KiB commands. Four decks at speed 1 (353 KB/s) would keep the
  drive about half busy, and a deck recording as well (441 KB/s) about 63 %.
- The cost, over the test's minute: the processor's peak 64 % (58 % without the stick), the render's longest block
  3.8 ms (3.4 ms) as the interrupt preempts it, no late blocks. About one interrupt a packet, and a SOF's each
  millisecond.
- What is left: a 4 KiB command's 66 packets take about 3.8 ms on the bus, but the command takes 5.8 ms. The main loop
  still begins each command and sees its end, and it waits out a burst for about half of them. 16 KiB commands hide
  it (942 KiB/s), as 512 B ones show it (412 KiB/s). Merging adjacent pages into one command, or the interrupt
  starting the next command queued (as the SD read-ahead chains its runs), would take most of it back. Neither is
  needed for the gate.
- Begun and polled (test 14, 2026-12-11): the same rate as the blocking 4 KiB reads, but the main loop spent 6.8 ms
  of the phase's 1503 ms in its 2380 calls (under 0.5 %), where a blocking read holds it for the whole command. The
  gap between commands is still there (5.8 ms a page): a command that ends during a render burst is seen, and the
  next begun, only after it. The window over the test: processor peak 64 %, render longest 3.8 ms, no late blocks or
  drops.

## 4. The engine (`app/dsp`)

Portable C with no hardware access and no C library calls, single-precision floats and 32-bit integers only (no
doubles, no 64-bit multiplies: the FM-1's CPU fault, felucca-bsp docs/CPU.md). The firmware and the PC tests build
the same files.

```
 drive ──4 KiB pages──► page cache (12 a deck) ──► play head (Hermite, wraps round the loop) ──► splice crossfade
   ▲                          ▲   │                                                                    │
   └──── written back ◄── dirty ◄─ record head (2 behind): what stays × PRE, worn, + input × REC         ▼
                                                              wow · flutter · snags ─► speed    dropouts · AGE · SAT
                                                                                                       │
                                                  ┌──────── LEVEL, PAN ─────────────────────── mix ◄───┤
                                                  │                                                    │
                                  ECHO send ──► tape echo (3 heads) ──┬─► returns ─► mix ◄─ REVERB ◄─ VERB send
                                                                      └─► into the reverb
```

### 4.1 Page cache and streamer (`tape.c`)

- Each deck has 12 page slots of 4 KiB (2,048 samples), keyed by the drive sector the page came from. A page left
  dirty by a tape that has been unloaded is still written back to the right place.
- A slot's state says who owns it. The streamer owns EMPTY and LOADING; the render owns CLEAN, DIRTY and FLUSHING.
  The render marks a page DIRTY when it writes to it, or sets `again` if that page is being written back. The
  render is an interrupt, so it never sees a half-made change. After a write-back the streamer sets CLEAN first and
  checks `again` second, so a write by the render in between is not lost.
- `tp_stream` (main loop) moves one page at a time and never waits:
  - What the decks want next: each head's own page, the page behind it (Hermite's tap, the record head), 8 pages
    ahead round the loop, and the splice's tail past the loop point.
  - The most urgent missing page goes first, urgency being the time until the head reaches it at its speed. A read
    that is not needed within ~186 ms lets a write-back go first.
  - A deck whose slots are all wanted makes room by writing back a dirty page that is no longer wanted.
  - `tp_sync` writes back every dirty page, the heads' own too.
- **A page that is not there when the head reaches it is a dropout**: silence, counted on the screen. A recording
  onto a missing page is lost, and counted too.
- Two decks may play the same tape, but only one may record on it, because each deck has its own cache.
- **A seek waits for its pages.** `tp_seek` (a cue, a jump) asks the streamer for the pages at the target first, and
  the head jumps only once they are in (a quarter second at most, then it jumps anyway). The old place fades out
  over the splice's FADE, so a jump does not click (tested on a drive with 3 ms a command: no dropout). "The pages
  at the target" are the tape from just behind it to a page past it, the way the head goes (`tp_lands`: at most two
  pages). A landing a few samples before its page's end once dropped out on the stick, the head off the page before
  the next came in. The flash hid it: its pages decode at once.
- **A tape change is a seek onto another tape.** `tp_change` (the rack, §6) gives a deck its next tape and that
  tape's loop points; until the change the head keeps the loop it has, and the streamer fetches the new tape's pages
  at its loop start (a page's run past it, as a seek's). NOW changes once those pages are in (a quarter second at most), the old tape fading out over
  FADE as the new one starts. LOOP changes at the very sample the playing loop comes round: the old tape's run past
  its loop end fades out, the new one starting on its loop start (the overshoot carried over). Called with no tape it
  calls a waiting change off. The cache is keyed by where pages lie on the drive, so the fading tail reads the old
  tape; while `tp_change` writes, the render neither changes nor takes up the new loop. Tested: a NOW change on a
  drive with 3 ms a command (no dropout, no step), a LOOP change at its exact sample, and the fuzz.

### 4.2 Heads, loops, speed

- **Position:** a sample index plus a 16-bit fraction. The speed is a Q16.16 step that glides across each block,
  so the motor and the wobble move without zipper noise. Up to ±4 × the tape's rate.
- **Play head:** 4-point Hermite interpolation, its taps wrapping round the loop, so a loop recorded here is seamless.
- **Loop:** `loop_start` to `loop_end` anywhere in the tape, at least 64 samples.
- **Splice:** for a loop cut from longer material, FADE crossfades the loop point (≤ 46 ms, equal power). A second
  head carries on past the loop end and fades out while the main head fades in from the loop start.
- **Motor:** the speed slews toward its set value at one speed unit per MOTOR seconds. PLAY off with MOTOR 0.5 s is
  a tape stop; PLAY on is a spin-up; speed 1 to -1 is a scratch through zero.
- **A stopped tape is silent:** below speed ¼ the playback fades with the speed (the head hears the tape move), so a
  tape stop bends down and dies away, and a parked head holds no level (tested).
- **Tape speed (D3):** a tape's rate sets its base step (rate ÷ output rate), so a 22.05 kHz tape plays at the right
  pitch. Recording onto it averages pairs of input frames: a slower tape is darker, at half the bandwidth.
- **The lock (`tp_lock_t`, SEQ: §6):** every deck on one transport, as the reels of one machine. The transport's
  speed glides toward its set speed (0 stopped) on one motor, and a held deck runs at its ratio of it (its own speed
  as the lock came on), so the speeds keep their proportions through every glide, stop and turn. Each held deck has
  a place that the transport moves (a sample and a float fraction, advanced each block by its ratio times the
  transport's speed across the block, round its loop), and its head is pulled toward it: the distance over 0.25 s
  added to its step, at most 3 % of its speed (a third of a semitone). So wow, flutter and snags wander and come
  back. A head 0.5 s of tape from its place (never, in the tests) is put there and counted (`lk_lost`). Each deck's
  own glide can't do this: the Q16 steps round differently, and the wow and the snags random-walk. A deck not at its
  share as the lock comes on (paused, or gliding) glides there on the lock's motor and is held from where it gets
  there. After a jump (a seek, START moved, the loop's ends moved, a change at the loop) the place is where the head
  lands. A change at once on a held deck is cued 0.15 s ahead of its place, so the streamer loads the pages there
  first, and lands as far into the new loop as the place was into the old one (scaled by the tapes' rates). With
  the lock off, each deck's own motor goes on from its speed. In `tape_test`, a minute of four decks (ratios 1, 0.5,
  −0.75 and 1.5; tapes at 44.1, 22.05 and 48 kHz; the transport faster, stopped, turned round, slower, and ×2 at
  once): every place within 0.13 samples of a double-precision model, the clean deck's head on its place, the heads
  with wow or snags within 8 to 20 ms of tape, none lost, no dropouts.
- **REWIND ALL (`tp_rewind`):** every deck to its loop's start (its end, going backwards). The streamer loads each
  deck's pages there first; once all are in (or 0.25 s on) the render sends every deck there in the same block, each
  old place fading out as a seek's does. Locked, the places go there too.

### 4.3 Recording

- **REC on a deck that has a loop overdubs it and keeps its length** (decided for now). A loop whose length is set
  by recording (an empty deck: REC to start, REC again to close the loop) comes with new tapes in M4.
- **What a tape records is the output** (D5): the decks' mix and the effects' returns, without the tape's own dry
  sound, which is PRE's to keep (in the input too, it would count twice). Its sends still come back through the
  effects, so its echo goes round onto it. Summed to mono. The engine's one record input (`tp_render`'s `in`) is to
  become the output of the block before, less the recording tape's own part: 5.8 ms late, as a bounce between two
  machines would be.
- The record head sits two samples behind the play head, so recording never touches the samples the play head is
  interpolating from.
- **At any speed, forwards or backwards.** Slower than 1, the input frames that fall on one tape sample are averaged,
  a box filter. Faster than 1, each tape sample crossed gets the input interpolated between frames. A recording
  made at speed ½ plays back an octave up at speed 1 (tested).
- **Sound on sound:** each sample becomes `what stays × PRE + input × REC`, through a knee that is untouched below
  half scale and soft to full. PRE 1 keeps everything (growth), 0.8 is Frippertronics, 0 replaces.
- **WEAR (generation loss):** on every pass the old signal goes through a one-pole low-pass along the tape, gains a
  little noise, and now and then flakes: a printed dropout of 2–35 ms, down to 15–60 %. **PRINT**, which is REC on,
  REC level 0, PRE 1 and WEAR up, wears a loop on its own as it plays: Basinski's Disintegration Loops. It is
  destructive, but only to the dub: the master is untouched (§3).

### 4.4 Playback character (per deck, not destructive)

- **WOW:** a 0.53 Hz sine with a random drift, up to ±1.2 %. **FLUTTER:** 7.9 Hz and 13.1 Hz with jitter, up to
  ±0.3 %. Each deck has its own, as each machine would.
- **DROPS** (DAMAGE on the panel): level dips of 20–150 ms; half of them also snag the tape, slowing it 2–8 % for
  30–100 ms.
- **AGE:** a two-pole low-pass, from open down to ~3 kHz, with hiss.
- **SAT:** tape saturation (a tanh-like curve, its drive up to ×6, with makeup). Its level is still to be tuned by
  ear.
- **FILTER** (−1 to 1), after the character and before the level and the sends (so the effects hear it): a
  trapezoidal state-variable filter (after Zavalishin, SOURCES #23) with a little resonance (Q 1.25). Below 0 a
  low-pass closing from 20 kHz to 120 Hz, above 0 a high-pass opening from 20 Hz to 6 kHz, both on an exponential
  sweep; 0 is no filter (and no cost). Its setting glides (~30 ms) and its cutoff is set once a block. Within 0.1 of
  the centre it is blended with the dry sound, all dry at 0: going from one side to the other, the filter starts
  afresh there (the low-pass from the sound's own level, the high-pass from rest) where it is barely heard, so
  nothing clicks (tested on a sine turned through 0 and back).

### 4.5 Send effects (`fx.c`)

- **ECHO, a tape echo with three playback heads** at ⅓, ⅔ and all of TIME, chosen by HEADS (bits). Heads 1 and 2
  are panned apart and head 3 is centred.
  - The echo tape runs at half rate: 1.49 s in 64 KiB, and darker, as an echo tape is.
  - TIME glides (~0.15 s), so turning it bends the repeats' pitch.
  - WOBBLE gives the echo tape its own wow, drift and flutter.
  - In the loop: a 60 Hz high-pass, TONE's low-pass (700 Hz to 9 kHz) and DRIVE's saturation. FDBK past ~0.9 runs
    away into the howl, held by the saturation (tested: it stays bounded).
  - The echoes can go on into the reverb (ECHO→VERB).
  - After murmur's delay (its int16 line and glide), with Traverse's idea that the tape sits inside the feedback
    loop, so each repeat is re-processed.
- **REVERB:** Mutable Instruments Clouds' reverb (MIT), murmur's port taken unchanged, all wet on its own send.
  DECAY 0.35–0.98 and DAMP as in murmur.
- **CHORUS, tape double-tracking:** the send played back twice from a 1,024-sample line (23 ms), each copy 7–19 ms
  late, its delay swaying: a wave at RATE (0.15–3 Hz) with one at 0.37 of it under it, so it doesn't sound
  mechanical; DEPTH is the sway, 0.3–6 ms either side. Left and right sway in opposite phase. The copies are a
  touch darker (a one-pole at ~6 kHz), as a second tape's would be.
- **FLANGER, tape flanging** (two machines, a thumb on one reel): the send 0.25 ms to 0.75–8 ms (DEPTH) late, from a
  512-sample line, swept at RATE (0.03–1.5 Hz), longer at the short delays where the comb's teeth move fast. Left
  and right a fifth of a sweep apart. FDBK to 0.85, with a 40 Hz high-pass and the tape's soft limit in the loop,
  and the return lowered as it rises (it builds up). The comb is the return against the tape's own sound in the
  mix, so it is deepest with the send at full.
- The chorus and the flanger work out their delays once a block and slide them across it (no steps). Each rests
  once its send has had nothing in it for a second (its line cleared), so an unused one costs a scan of its bus.
  These two are flutter's own; the earlier plan, a second playback head on the deck's own pages, would have made
  them per tape. Chosen instead: shared, on sends, as the echo and the reverb are.

### 4.6 Mix

LEVEL (squared) and PAN for each deck: balance law, both sides at full at centre. The sends are taken after the
level. The six gains (left, right, and the sends to the echo, the reverb, the chorus and the flanger) glide across
each block from the last block's, so a level turned, a tape muted or a send turned down makes no step: no zipper,
and no click going round the echo. The sum is clamped to 24 bits; a limiter comes later, as in murmur.

## 5. Memory

| What | Size | Where |
| --- | --- | --- |
| Tape pages: 4 decks × 12 × 4 KiB | 192 KiB | pool |
| Echo line: 32,768 int16 at 22.05 kHz (1.49 s) | 64 KiB | pool |
| Reverb: 16,384 int16 | 32 KiB | pool |
| Drawing canvas, 120 × 84 RGB565 (one cassette; the screen is drawn in strips) | 20 KiB | pool |
| The debug log's ring (§8.2) | 8 KiB | NOINIT (outside the SRAM budget) |
| The debug log's save buffer (one store object) | 3.75 KiB | pool |
| Engine state with its mix and four send buses (`tp_engine_t`, measured on the device) | 7.8 KiB | RAM |
| The effects' state, the reverb's block, the chorus's and the flanger's lines (1,024 + 512 int16; fx.c's bss) | 5.2 KiB | RAM |
| The tapes' waveforms for EDIT: 16 slots × 228 columns, a peak and an RMS byte each (the decks' tapes', then the last looked at) | 7.1 KiB | RAM |
| FatFs (`FF_FS_TINY`), long-name buffer, exFAT's entry-set buffer (640 B), the USB drive's buffers | ~2.7 KiB | RAM |
| The stick's probe's buffer, a 16 KiB command (`app/drive.c`; M1's first stage only); Make dub's while the library runs (never both): a page of the master, two of the dub, the master's map of 1,024 words (`app/dub.c`) | 16 KiB | pool |
| The session (`session.c`): the page written or read (4 KiB), and the rack's files' paths (`stick.c`: 8 KiB, 128 bytes a tape on average; a path with no room left is logged and its tape left out of the session) | 12 KiB | pool |
| Staging buffer for converting a master's pages: 9 sectors, a page of mono 16-bit however it falls (`app/stick.c`) | 4.5 KiB | pool |
| Bitmap of the dub filling in (one at a time) | 4 KiB | pool |
| The library's preview (`preview.c`, PLAY on its page): a ring of 4 pages of mono 16-bit, and its file's map (128 words) | 16.5 KiB | pool, RAM |
| The library (`stick.c`): 64 tapes' headers, labels and ids, their fast-seek maps (a 4 KiB pool); the folder listed (400 entries, 8 KiB of names); the rack (64 tapes, their loops); EDIT's zoomed view being read off the stick; Make dub's state, its two half-band filters (`dub.c`, 1.6 KiB) | ~23 KiB | RAM |
| The output recorder's ring, 16-bit stereo, riding out the stick's write stalls (sized by M1: 64 KiB is 0.37 s) | ~64 KiB | pool |

**The Make dub build (M2), measured:** 411 KiB of the 464 (RAM code 5 KiB, RAM 73, pool 333), 53 KiB free past the
spare; the image 196 KB, with no loops in it. The library adds 27 KiB, 8.8 of them the folder listed, 1.6 Make dub
(the library page build before it: 409 KiB, the image 188 KB; the first M2 build, the rack filled at once with 64
masters, 16.7; with 16, 9.9). With the library on the stick's top, its popups and its 15 px font (2026-12-13): the
same RAM, 53 KiB free, the image 198 KB. With the preview: 16.6 KiB more (the ring in the pool), 36 KiB free past
the spare, the image 200 KB. With exFAT: 0.7 KiB more RAM, 35.7 KiB free past the spare, the image 205 KB. With
SEQ's lock and REWIND ALL (the engine's lock state, a few words a deck): 192 B more, 35.5 KiB free past the spare,
the image 210 KB. With the session: 12 KiB more in the pool and 0.8 of RAM, 22.7 KiB free past the spare, the image
218 KB. With MIDI: 0.4 KiB more, 22.3 KiB free past the spare, the image 223 KB.

**The flash build, measured:** 365 KiB of the packed budget's 464 (RAM code 5 KiB, RAM 48, pool 312), 91 KiB free
past the 8 KiB kept spare; the image 867 KB of the 881 KB slot (`app_end` 0xDC000, §9), 701 KiB of it eight loops.

**The probe build (M1's first stage), measured:** 383 KiB of the 464 (RAM code 5 KiB, RAM 50, pool 328), 81 KiB
free past the spare. The image is 887 KB, 6 KB over the slot with eight loops of 8 s. FatFs is 9.5 KiB of what it
adds, the USB host and the stick's driver about 5, the probe and its log's words the rest. The loops are 702 KiB of
the image, so they make the room: the flash build's loops are a stand-in until the stick's library plays. With seven
loops (614 KiB) the image is 797 KB, 83 KB under the slot.

With the USB drive's parts, about 334 KiB of pool (~398 with the output recorder's ring): over the separate pool's
328 KiB usable once the platform's own needs are counted, so flutter uses fm1-base's `ram_layout = "packed"` (from
the flash build on): the RAM code, the RAM and the pool in one budget of 464 KiB, 456 of it usable (8 KiB kept
spare). The flash build is 365 KiB
in all; the stick build ~387 (an estimate until M1 measures the USB host's own), ~451 with the recorder's ring. That
fits, only just, so the plan takes the first of these at once and the rest as needed:
- The USB audio rings (16 KiB) lent from the recorder's ring (fm1-base's `usb_audio_mem = "app"`): a computer
  streams only with the computer on the port, and the recorder runs only with the stick on it, never both (−16 KiB).
- The ring sized to M1's measured stalls: 32 KiB rides out 0.19 s at 44.1 kHz, 0.37 s at 22.05 (−32 KiB).
- `TP_SLOTS` 10, less look-ahead (−32 KiB); the echo at 0.74 s (−32 KiB); a 48-row canvas (−8 KiB). The engine may need to run from RAM (murmur's `ram_engine.py`)
if the flash cache stalls the render while the USB host works.

## 6. Controls and screen

The FM-1's panel has 14 buttons (FX, SEL, ENV, LFO, EDIT, GLO, HOME, SAVE, ARP, SEQ, PLAY, REC, OCT−, OCT+), three
encoders (SELECT, ALGO, PRESET), K1–K4, MASTER and 27 keys.

**As built** (`app/app.c`; layout A of the canvas "flutter UI options", a private Claude artifact). The first
build gave the keyboard four sets of tape controls, one set a deck; that proved confusing, so one tape is now
selected and the controls are its:

- **SELECT** turns to a tape (on the settings page: a setting), as do its two select keys (below). The buttons never change it: they are for its
  options.
- **HOME's TAPE dial (K1)** turns the selected tape's loop through the rack (below): the cassette, the dial (5/8)
  and the top line show where it is (TAPE 2, 5/8 RAIN), and the loop changes once the knob rests (`PICK_MS`, 330 ms),
  so turning past loops neither plays nor reads them. Before the rack's first is EMPTY (the dial shows -, the
  cassette EMPTY): at rest there the deck's tape comes off, faded out if it plays (`deck_empty`), and an empty deck
  turns from there. It stops at the rack's ends; SHIFT makes no difference (the
  selected deck's alone). Selecting another tape mid-turn changes the first at once. CHANGE TAPE (a setting) says
  when. On the library page, K1 does the same. (Until 2026-12-13 this was SHIFT + SELECT, a turn with a key held;
  a dial on HOME is found without being told, and FILTER, which it replaced there, stays on FX.)
- **PLAY** plays or pauses the selected tape (the motor glides over half a second; the tape stays where it is). Its light is green while that
  tape plays.
- **PRESET** is the selected tape's speed: ×0 to ×2 in steps of 0.05, and on through 0 into reverse, to −×2.
- **K1–K4** turn the selected tape's settings on the page shown. **A button brings up a page** of options under the
  tapes; its light is on, and the other pages' buttons glow dim. A page holds them in **sets of four: ALGO scrolls
  them** (stopping at the ends), and a page with more than one set has a tick for each on the right of the row, the
  one shown orange and longer; turning ALGO names the set on the top line. Each page remembers its set. An empty
  place is left blank.
  - HOME: TAPE (the deck's tape, through the rack, above: its place and the rack's count, - with none), LEVEL,
    SPEED (the same as PRESET), WOBBLE (wow and flutter taken together toward their most, on top of TAPE's own:
    TAPE's dials set the tape's character, WOBBLE is for playing it).
  - ENV, TAPE: CHARACTER (WOW, FLUTTER, AGE, SAT), then DAMAGE (the engine's dropouts and motor snags, §4.4: set
    for good, where a live button's DAMAGE is held).
  - FX, set 1, SENDS: the tape's sends, ECHO, VERB, CHORUS and FLANGER. (Until the sends a per-tape FX switch came
    first, mixing the tape after the effects when off and dimming their dials; with one of each effect that is the
    same as every send at 0, so it went.)
  - FX, set 2, FILTER: the tape's FILTER (§4.4: OFF in the middle, LP and how far to the left, HP to the right; a
    detent 1 %, as PAN's), beside its sends. (HOME had it too, till its TAPE dial took its place.)
  - FX, set 3, the echo: TIME, FDBK, TONE, WOBBLE (the echo tape's own wow and flutter).
  - FX, set 4, the reverb: SIZE (its time), DAMP (its loop's low-pass, open to dark).
  - FX, set 5, the chorus: RATE, DEPTH. Set 6, the flanger: RATE, DEPTH, FDBK. There is one of each effect (§4.5), so
    sets 3 to 6 are the same for every tape.
  - EDIT: START, END, PAN, and the selected tape's waveform in place of the cassettes (below). START and END are
    seconds into the tape, to hundredths: a detent 10 ms (or a thousandth of the tape, on a long one), a fast turn's
    steps growing as the square of its detents, the loop kept at least 50 ms. Moving START sends the tape to it (a
    seek: the old place fades out), so the new start is heard at once; moving END before the head sends it round to
    the start through the splice's fade. SHIFT moves every tape's. While either turns, and 2 s after, the waveform
    zooms in round it (below).
  PAN and SPEED's bars run from a mark in the middle (left: panned left, or backwards). (Until this layout HOME was
  MIX, with LEVEL, PAN, ECHO and VERB, and ALGO was the speed.)
- **The keys:** F3 and G5 (keys 0 and 26, the lowest and the highest) are both SHIFT, either one, so either hand
  has it. Then five keys a tape: its three **live buttons** on the first, third and fifth, and the two between
  select it. Left to right the groups are tapes 1, 3, 2, 4: each half of the keyboard a
  column of the screen, its top tape first, so the top tapes' live buttons are black keys and the bottom tapes'
  white. Tape 1 is F♯3 to A♯3 (the live buttons on the black keys; G3 and A3 select it), tape 3 C4 to E4 (C, D and
  E; C♯4 and D♯4 select it), tape 2 F♯4 to A♯4, tape 4 C5 to E5. (The groups were tapes 1 to 4 in order at first;
  numbering the screen down its columns instead was tried and undone.)
  - What each live button does is a setting (below), the same for every tape; PLAY, DRAG and MUTE at first. Two
    may do the same; two held at once both act. The actions:
    - PLAY toggles: play, or pause (the motor glides; the tape stays where it is). A tape can't jump: there is no
      stop-and-return-to-start, and no one-shots, as this is a tape machine, not a sampler.
    - MUTE toggles: the tape's level to 0 (the engine glides it) and so its sends, which come after the level, while
      the motor runs on.
    - DRAG, held: the motor's target 0, its glide the drag's time (2 s a speed unit by default), so a touch dips the
      pitch and a long hold drags the tape to a halt; let go, back to the set speed at the motor's glide.
    - PUSH, held: toward twice the set speed, at the drag's time.
    - REVERSE toggles: the set speed's sign turned over (the same speed the other way, the motor gliding round
      through 0).
    - THROW, held: the echo send at full, after the level (a dub throw).
    - DAMAGE, held: the engine's dropouts and motor snags at full, whatever TAPE's DAMAGE dial says.
    The log gives each hold's length and the speed it reached.
  - Lights: every tape's three at the mid light (`plat_lights_mid`), the selected tape's lit; the engaged ones
    (playing, muted, reversed, held) flash at 2 Hz on every tape, a step down in the off half: the selected tape's
    lit to the mid light, the others' the mid light to dark. Under a muted cassette MUTE replaces the counter, in
    red. B3, F4, B4, F5 and F♯5 are unused and dark.
  - (Tried and changed: separate STOP and PLAY keys, then PAUSE and PLAY; one toggle is enough. Then PLAY and MUTE
    fixed either side of a configurable third key, until all three became live buttons.)
- **SEQ: the lock and REWIND ALL** (asked for on the device, 2026-12-15). A press (let go within 500 ms) locks every
  tape to one transport (§4.2), or unlocks them. SEQ's light is on while locked, and the top line says LOCK and the
  transport's speed (LOCK X1.20, or LOCK alone where the pages leave no room). Locked, each tape's share is its speed
  as the lock came on. The speeds shown are the shares to hundredths, and a trim keeps the rest, so a tape unlocked
  goes on at exactly its speed. PRESET and SPEED turn the transport (100 as locked, stopping where the fastest tape
  reaches ×2); PLAY (any tape's, or SHIFT's) plays or stops it, and a tape paused as it locked starts with it; DRAG,
  PUSH and REVERSE, on any tape, are the transport's. MUTE, the levels, the sends, the character, THROW and DAMAGE
  stay each tape's. TAPE on a locked deck lands as far into the new loop (with CHANGE TAPE at AT LOOP, at its start
  as the old one comes round); START and END move that tape alone, and it is held from where it lands. To change
  one tape's share: unlock, change it, lock. SEQ held 500 ms is REWIND ALL (once a hold), locked or not.
- **SHIFT** (F3 and G5) glows at the platform's mid light (`plat_lights_mid`, "half brightness"), and both keys
  light while either is held. Held, the controls act on every tape: PLAY plays every loaded tape when none is playing, or pauses them all when any is
  (its light green while any plays); PRESET and the tapes' own dials move every tape's value by the same step, each clamped to its range (so
  differences between tapes are kept until one hits an end). While it is held every cassette is orange and the top
  line says SHIFT: ALL TAPES; the settings row still shows the selected tape's values. The tapes' keys are not
  SHIFT's: each always acts on its own tape. (Holding PLAY for the play-all was tried first, and SHIFT was F♯3
  before the keys took the tapes; G5 was made a second SHIFT with the rack.)
- **GLO: the settings page**, in place of the tapes (the top line says SETTINGS and how to use it). A row a setting:
  its name, its value under it, what it does on the right; SELECT picks one (a bar beside it, its name in the accent;
  ALGO did until it moved to SELECT, as a list is SELECT's to scroll, and ALGO now does nothing there), K1 (any of
  K1–K4) changes it, each stopping at its ends. SELECT turns to the tapes again once the page closes. Five rows show
  at once; the page scrolls with SELECT, and a bar on the right shows where the rows shown are among them all.
  GLO again, or a page's button, closes it, and what changed is saved to the store (`OBJ_SETTINGS`, 12 bytes with
  a magic and a version, 5; a bad or missing one: the defaults; version 1's, with its one third key, becomes live
  button 2, PLAY and MUTE either side, versions 1 and 2 get WAV LOOPS on, versions 1 to 3 CHANGE TAPE AT
  ONCE, and versions 1 to 4 RESUME SESSION ON). Everything else (PLAY, PRESET, the
  keys) works on while it shows. The settings:
  - LIVE BUTTON 1, 2, 3: PLAY, MUTE, DRAG, PUSH, REVERSE, THROW, DAMAGE (PLAY, DRAG, MUTE).
  - DRAG AND PUSH: 0.5 to 8.0 s a speed unit (2.0).
  - MOTOR: the glide of play, pause and speed changes, 0 (at once) to 3.0 s a speed unit (0.5).
  - SPEED STEP: PRESET's and SPEED's, 0.01, 0.02, 0.05 (the default) or 0.10 a detent.
  - WAV LOOPS: ON (the default), a tape loads on its WAV's own loop points (§3), if it has them and the session
    doesn't; OFF, on the whole tape. It acts as a tape goes on the rack.
  - CHANGE TAPE: AT ONCE (the default), the TAPE dial's change as the knob rests; AT LOOP, a playing tape's waits
    for its loop to come round (CUED in place of its counter until then; a paused tape changes at once). Turning
    back to the loop playing calls a waiting change off.
  - ACCENT: the highlight colour (C_SEL: the selected cassette, the page, bars, ticks, the boot screen's name):
    orange (the default), amber, red, pink, violet, blue, cyan, green. Loaded before the boot screen is drawn.
  - USB PORT: COMPUTER (always, at a start), STICK, or STICK + TEST: the port a host for a stick (§3, the probe).
    Never saved (D2). On STICK the rack is the stick's as soon as it is mounted, its session put back (§3), or empty till
    SAVE's page puts WAVs on it; on STICK + TEST its speed is tested first (a scratch file written and deleted), its tapes off the rack
    meanwhile. Turned between the two with a stick in, the test begins or stops. Its right side says what the port
    has: "A computer's, every start", looking for a stick, "SAVE opens the library", "3 tapes on the rack", testing
    its speed, the result ("R 612 W 405 KB/S"), or what went wrong (no FAT file system,
    would not start, not a stick, gone).
  - RESUME SESSION: ON (the default), the stick keeps the session and has it put back (§3); OFF, nothing is kept and
    the rack starts empty. The last row, after USB PORT.
- **SAVE: the library page**, in place of the tapes (§3; the top line says LIBRARY, and the folder listed on the
  right): a row an entry, 10 at once (21 px, in FONT_S, Barlow 15 px: FONT_T's 10 px was too small to read at a
  glance), a scroll bar beside them. It opens on the stick's top. The first row is "..", up (the top has none); then
  the folder's folders (their names and "/", grey), then its WAVs (their names, no ".wav") and other sound files
  (dim, their ".mp3" kept), each by name. A WAV on the rack shows its place there on the right (RACK 5), in the
  accent. SELECT picks a row (the chosen one in the accent, a bar beside it); **REC** (let go within 500 ms: it acts
  as it is let go) goes into a folder (or up, on ".."), puts a WAV on the rack after the tapes on it (and onto the
  first empty deck, paused), or takes one on it off (refused while a deck plays it: TAPE 2 PLAYS IT / PAUSE IT
  FIRST); **OCT−** goes up a folder, the cursor on the one come out of. **REC held** 500 ms makes a dub of the WAV
  (§3, Make dub): the last two rows ask, its master's label over the speed (15 IPS 44100 HZ 5.3 MB, with < and >
  where SELECT can turn), SELECT choosing, REC making it, OCT− (or REC held again) not. While it is made its
  master's row says how far (DUB 42%), the foot too, REC held twice (within 3 s) stops it, and the rest of the page
  works on; once made it goes on the rack (DUB MADE: RACK 6). The foot says how to use the page, and how many tapes
  the rack has (REC: ON/OFF  HOLD REC: DUB  RACK 5/64). OCT+ and SEL do nothing on the page.
  A refusal (a file not added or not taken off, no dub, a folder not opened) takes the last three rows until the
  next turn or press on the page: what and to which file (NOT ADDED: VINYL), why in red with a red bar (MP3 INSIDE
  THE WAV, 32-BIT FLOAT, IN TOO MANY PIECES, THE RACK IS FULL...), and what to do (CONVERT IT TO A PCM WAV), the
  chosen row scrolled above it; the log has it, and the screen reader says it. Checked as it is chosen: the listing
  reads names only, so a folder of hundreds lists as fast as one of ten.
  With no stick, or none mounted yet, the page says so (NO STICK, GLO: USB PORT TO STICK); a folder with nothing to
  list says that, its ".." still there (NO WAVS ON THE STICK: PUT YOUR WAVS ON IT ON A COMPUTER; NO TAPES YET: HOLD
  REC ON A WAV FOR A DUB). SAVE again, GLO
  or a page's button closes it (and a dub being asked for with it, and a preview; one being made goes on); PRESET,
  K1 (the selected deck's tape, as HOME's TAPE), SHIFT + PLAY and the keys work on meanwhile (K2–K4 and ALGO do
  nothing there). SAVE and the page's
  three buttons are lit while it shows.
  **PLAY** there plays the WAV under the cursor, to hear it before it goes on the rack (`preview.c`): from its start,
  round again at its end, mixed in after the tapes and effects at a deck's LEVEL 80, linearly interpolated from its
  rate to 44.1 kHz, its row saying PLAYING, PLAY lit and the foot PLAY: STOP. Then each WAV the cursor rests on
  (300 ms) plays in its place, a folder silent, one that will not play saying why (NOT PLAYED, as a refusal does);
  PLAY again, or the page closed, stops it. Starts and stops fade over 6 ms. Its pages are read as a tape's are
  (`sk_page`, into a map of its own, `SK_PRE`, so a dub being made goes on), into a ring of four, as the stick has
  time: before a dub's and the waveforms' reads, after the engine's; a page not there in time holds it, silent
  (counted: "frames held" in the log).
- **SEL** opens SOLO, a page whose four dials are the four tapes' MUTE (`D_M1`..`D_M4`: right on, left muted; the
  same mute as the MUTE live button). **SEL held** (`HOLD_MS`) solos the selected tape (`solo`): every other muted,
  it unmuted; when it is already the only one on, every tape unmuted. (2026-12-15; SEL did nothing before.)
- **SHIFT + FX** resets the selected tape's sends and FILTER to `SET0`'s, asked first on the top line (RESET TAPE n
  FX? SHIFT+FX: YES): SHIFT + FX again within `ASK_MS` (3 s) resets them; any other press, or the time, calls it
  off. The effects' own settings (echo, reverb, chorus, flanger), shared by the four tapes, stay. (2026-12-15)
- **SHIFT + SAVE** clears everything, asked the same way (CLEAR EVERYTHING? SHIFT+SAVE: YES): every deck emptied
  (`deck_empty`: faded out if it plays) and stopped, the lock off, every mute (and so a solo) off, every tape's
  settings (`SET0`) and speed (x1.00) and the effects' own settings as at start (`fxs0`, the echo's time 450 ms);
  the rack stays. (2026-12-15. Until
  then it saved the debug log to the flash, which the console's `save` still does, §8.2; and before 2026-12-13 SAVE
  held a second did, but a press held while the page was slow to show saved the log instead of opening it.)
- **The boot screen:** FLUTTER in orange, its letters spaced out, over a cassette the size of a deck's (drawn by the
  same function), and BETA under it, small and grey (D7), through fm1-base's splash hook (`APP_SPLASH`) as the FM-1 starts, before the engine. Once the main
  loop runs, its hubs turn for 2.5 s (the motor gliding up to speed over 0.6 s), then the UI. Any control (a press, a
  turn, SHIFT) ends it at once and does what it does. (A cassette twice a deck's size was tried: too big.)
- **Screen** (240 × 240, on black):
  - **A line at the top:** the selected tape (SHIFT: ALL TAPES while it is held; or a message for a moment) on the
    left, and after it, on a page of more than one set, the set's name in orange (CHARACTER, ECHO, FLANGER...: it
    stays; until this build it showed only for a moment as ALGO turned); the pages on the right with the one shown
    in orange, and a red mark once any deck has dropped out.
  - **The four cassettes, two by two**, numbered across the rows (1 and 2 on top, 3 and 4 below; SELECT turns
    through them in that order). Each is 108 × 68 px in a real cassette's proportions (the hubs 42.5 mm apart on a 100.4 mm
    shell, ~22 mm spools, ~50 mm full packs). Each is drawn as an outline:
    - the shell, its corners rounded (5 px, ~4.6 mm on a real one; 3 px was too little);
    - the tape on its two spools, each pack's edge in the tape's brown, the left pack emptying into the right as the
      loop plays (each pack's area is its share of the tape). (Filled packs were tried, as the first build had them,
      solid, then side by side with 50 % and 30 % fills, rings like wound layers, a dithered fill and a rim band:
      the outlines were kept);
    - the tape's path, from the outside of each pack round a roller in each bottom corner and along the bottom;
    - the hubs, turning anticlockwise as a cassette's do playing forwards, the emptier one faster;
    - the loop's name in capitals across the top, on black where the packs run under it.
  - The selected cassette is orange; a shell edged red has just had a dropout. Under each: an arrow (its way) or a
    pause sign (paused; a square: playing at speed 0), the speed and the counter (CUED while a change of loop
    waits).
  - **EDIT's waveform**, in the cassettes' place (240 × 168): the tape's name and the loop's length of the tape's;
    the whole tape in 228 columns, each its loudest sample with its RMS inside it, lighter, scaled to the tape's
    loudest; START and END as orange lines flagged at the top, the tape outside them faded; the head, a white line;
    the tape's state line under it. The columns are read from the flash at the start, a page a frame (`wave_step`:
    decoding as the streamer does, keeping no samples; the four tapes in a few seconds, mostly under the boot
    screen). A tape on the USB stick will need its own (read as it loads, or kept beside it), and recording will
    have to keep it up to date.
    - **Zoomed**, while START or END turns and 2 s after: ~1.1 s round it, a column 5 ms (a detent's 10 ms is two
      columns), the times shown at the top right in orange (ZOOM 0.00 TO 1.14 S), the same scale as the whole
      tape's. Read from the flash as the view moves (`zoom_view`: about 12 pages decoded, a few ms of the main loop),
      and only when the marker comes within a tenth of the view's edge: then it is centred on it again. A tape too
      short to gain (under 2.3 s) is not zoomed. A master on the stick: its view read off it a page at a time while
      the engine wants none (`zoom_pump`, ~25 pages: a mono 16-bit master's ~0.15 s on the FM-1's stick, a stereo
      24-bit one's three times that), the view before it shown till then (none yet: the whole tape).
  - **Under the cassettes:** the page's set of four, each a name, a value and a bar, and the sets' ticks on the
    right. A message too long for the top line hides the pages' names while it shows.

**MIDI in** (`app/midi.c`; built 2026-12-16; the manual's part 10 has the tables). The FM-1 has a TRS MIDI IN jack and
no output, so flutter follows. USB MIDI needs the port that the stick is on.
- **Start, Stop and Continue** act at once: the motor takes 2.5 ms a speed unit for 60 ms (`MIDI_MOTOR`), so a block of
  the render glides its speed and its level and nothing clicks. A Start rewinds every tape (`tp_rewind`), and the
  paused ones wait till the pages at all their loops' starts are read, so each starts on its first sample, together.
  They are taken between the screen's strips too (`app_blit_gap`), not only once a frame.
- **Channels:** a block of five (MIDI CHANNELS, its first 1 to 12), one a tape and one for what the four share.
  Standard controller numbers where there are any (1, 7, 10, 74, 91, 93 to 95), undefined ones for the rest.
- **Values are set outright**, onto the same state as the dials, so the screen, the session and the dials agree.
  Locked, a tape's speed, direction, play, rewind and bend are the transport's, as its buttons are.
- **The pitch bend** multiplies the speed at `apply`, apart from `st.speed`, so it is never saved.
- **A loop's points** can jump anywhere on the tape, where a dial moves them a step. They are set 20 ms after the first
  one comes (a START and an END sent together are set together), and the head goes there by a change of the tape for
  itself (`tp_change`), the old loop playing on till the new one's pages are read.
- **Left out on purpose:** clearing everything, dubs, the library, the port, and controllers 120 to 127 (some sequencers
  send reset and all notes off on every stop).
- **Next:** notes on a tape's channel (the live buttons, then the tape played at pitch), then the clock: speeds and the
  echo's time to the tempo, and Song Position Pointer (a newer fm1-base than the one pinned passes it on).

**Plans for later builds** (draft):

- **More pages, on the other buttons:** LOOP (LENGTH, START, FADE); the tape's other settings (WEAR, MOTOR);
  the echo's heads, drive and send on into the reverb, and the effects' return levels, on FX.
- **More for the live buttons:** REC once there is recording; a chorus or flanger throw (its send at full, held).
- **More effects:** a phaser, a few all-pass stages swept slowly, on a send like the others (asked for with the
  chorus and the flanger, which are done: §4.5). The render's time on the FM-1 to be measured with all six sends
  in use.
- **REWIND ALL:** every tape wound back to its start, at a winding speed (never a jump).
- **The unused keys:** ideas: SCRUB (moving the tape by hand), REC.
- **REC: recording the output** (decided; D5, §4.3). The FM-1 records what it plays, onto a tape or into a file.
  - **REC opens the record page**, full screen in place of the tapes: the target, a tape (its select keys pick it)
    or NEW FILE; K1–K4 the recording's own settings: REC (how much goes on), PRE (how much of the old stays: 1
    overdubs, 0 replaces) and WEAR; and a meter of what would go on. **REC again** goes back to the tapes, armed:
    the tape's cassette red (a file: the top line), REC's light flashing.
  - **It starts with the first PLAY** of any tape, or at once if one is playing. A tape records only while it runs,
    so a paused armed tape starts with its own PLAY.
  - **REC again ends it.** On a tape it punches out (an empty tape's loop closes there, its length the
    recording's: M4). A file asks SAVE or DISCARD. It is named for you, `/RECORDINGS/REC001.WAV` with the next free
    number (renaming later, as typing on the FM-1 is slow).
  - A file is written to the stick as it records, into space set aside in one piece (`f_expand`) and cut to length
    at the end, so SAVE is a rename and DISCARD a delete, both at once. Its header's lengths are written again every
    few seconds, so a power cut loses only the last of it.
  - **One recording at a time to start with.** A file of the output is 176 KB/s at 44.1 kHz, twice a recording
    tape's load on the stick, and recording onto a master makes a dub filling in behind (§3), of which the memory
    plan has room for one. M1's measurements of real sticks decide between 44.1 and 22.05 kHz for a file, and
    whether two can record at once.
  - Later: undo on a tape (the loop as it was, its old pages kept), renaming a file.
- **SAVE's library page** (built: the stick's folders, `/TAPES`, the rack and Make dub, above) to do more: new tape, bounce.
- **The rack** (the stick's WAVs chosen on SAVE's page, and the dubs made; a developer's build: its loops while no stick is in): the
  tapes loaded, more than the four decks, one list for them all; any deck takes any of them, on the fly. It starts
  empty, as do the decks.
  - **HOME's TAPE dial** turns the selected deck's tape through the rack (SELECT the deck, TAPE the tape on it), and
    **CHANGE TAPE** says when it changes (§6).
  - The deck keeps its own settings (speed, level, filter, sends, character) and plays on; the new tape starts on
    its loop. A tape's loop points are its own, kept in the rack (and the session), so changing back finds the
    trim. Two decks may hold one tape (one loop at two speeds, phasing) and share its loop points; two loops of one
    file are two tapes.
  - **How many:** 64 (`RACK_MAX`). A tape not playing is ~120 bytes on the stick (its label, header, loop points
    and where its file lies). EDIT's waveforms (456 bytes each) are kept for 16 tapes: the decks' first, then
    every tape's if they all fit, else the ones last looked at, the longest ago making room, read again when
    wanted. A developer's build holds what fits in the image (~64 s of loops at 22.05 kHz, §9).
  - Filled from the library a file at a time, in the order chosen (a folder's WAVs at once: perhaps later). A deck
    with no tape says NO TAPE; TAPE on it starts from EMPTY, before the rack's first tape (2026-12-15: until then
    turned back it went to the rack's last, and only the library emptied a deck).
- **Screen:** a recording deck's shell red, the top line showing the drive's load. Earlier draft: the loops as
  waveform rings turning past a head, kept as a possible view.
- **Look: retro but plain.**
  - **The background is always black (#000000), with light content on it. No light or tinted backgrounds** (a
    decided rule for the FM-1's screen).
  - At most three colours, plus red kept for recording. Flat fills; no gradients, glow or texture.
  - One typeface (fm1-base's Barlow Semi Condensed or Terminus) and fixed-width digits for the counters.
  - Four directions are drawn as mockups: studio reel, VFD deck, cassette and phosphor scope. They are on the
    canvas "flutter screen directions" (a private Claude artifact).

## 7. The tape engine's limits, known

- No anti-aliasing when a tape plays fast (above speed 1 the Hermite interpolation aliases a little; real tape
  doesn't). A speed-dependent low-pass can follow if it is heard.
- Above speed 1 the record head holds no anti-imaging filter, only its interpolation.
- The playback character and the echo's DRIVE are tuned by reasoning so far, not by ear: `tests/render` is for that.

## 8. Testing

- `sh tests/run_tests.sh` (any Linux/WSL with a C compiler) builds `tests/tape_test.c` under ASan/UBSan
  (float-cast-overflow too) and runs it: 73 checks.
  - Playback bit-exact at speed 1, backwards, at ½, and round a loop inside a tape.
  - The splice's crossfade; a seek to a page not yet loaded (no dropout, the head lands where it was sent), and
    one landing a few samples from its page's end, each way (the next page in first). A change at once onto a loop
    starting so.
  - A stopped tape is silent, parked or stopped by its motor, and unity at speed 1.
  - Recording bit-exact at speed 1 (onto a tape longer than the cache, written back through the streamer).
  - PRE halving a pass; recording at ½ and ×2 (the pitch on the tape); a 22.05 kHz tape recorded and played at pitch.
  - WEAR darkening and fading a loop over five passes.
  - AGE dulling; WOW and FLUTTER moving the speed but not its average; SAT bounded.
  - The motor's tape stop; a deck turning round under a slow motor without dropouts.
  - The echo's heads and repeats in time; the echo running away and staying bounded; the reverb's tail decaying;
    the sends reaching the mix.
  - The streaming budget: four decks, a recording one, and stalls.
  - A minute of random changes (speeds, loads, seeks, loops, recording, effects) with no NaN, and every dirty page
    written back at the end.
- `build/tests/render IN.wav OUT.wav name=value ...` runs the engine over a WAV file to hear it. The input is
  recorded onto a tape by the engine's own record head, optionally worn, then played by up to four decks with
  different loop lengths, with the effects. For example:

  ```sh
  build/tests/render in.wav out.wav loops=4 tape_rate=22050 worn=3 wear=0.7 wow=0.5 flutter=0.4 age=0.3 echo=0.5 verb=0.6
  build/tests/render in.wav stop.wav speed=-0.5 motor=1.5 stop_at=6 seconds=10 verbose=1
  ```
- `tests/wav_test.c` (the same script runs it) checks `app/wav.h`: library WAVs' headers taken and refused, their
  frames made mono 16-bit through pieces of any size, a byte's sector through a fast-seek map; the tapes the FM-1
  writes (lengths round a page's edge, with a loop and without) read back as a library WAV, their tail a JUNK chunk to
  the page's end; and the half-band that halves a rate: its length, its impulse response where it falls, tones at
  0.1 and 0.2 of the rate kept within 0.01 dB and at 0.3 and 0.4 down 65 dB or more, a full-scale step held to 16
  bits.

### 8.1 The host simulator

fm1-base builds the whole firmware for the PC (`sh tools/build.sh --host`: `app/build/host/flutter_host`). It runs a
script of presses, keys, knob turns and waits, and writes the audio to a WAV, the screen to PNGs and the lights as
text (fm1-base's `host/plat_host.c` lists the commands). The debug log goes to stderr there. Every change is run
there before it goes on the device.

`sh tests/run_host_tests.sh` builds it and runs flutter's suites, each a script in `tests/host/` over a stick image
that `tests/host/stick_img.c` makes with FatFs (its masters ramps, frame i's sample (i × 7) & 0x7FFF, so the
simulator build checks every page it reads): **drive** (the USB PORT row, the speed test, pulled out, no file system:
10 checks), **library** (masters onto the rack and refused, played and previewed off the stick, EDIT's zoom, STICK +
TEST: 95), **rack** (`rack_full.py`: 71 masters in folders, the rack filled to 64, tapes taken off under playing
decks: 73), **dub** (Make dub at each speed, stopped, pulled out: 84; then `tests/host/stick_check.c` reads the
image back: every dub against its master's ramp halved in doubles, every cluster in one file, the masters
untouched), **sync** (SEQ's lock on three masters, one paused and one at ×0.50: the transport turned, stopped and
started, DRAGged, REWIND ALL, unlocked; SHIFT + SAVE, SOLO: 163), **session** (saved by itself, put back, saved as the port goes back,
RESUME SESSION off: 69; then its newest file spoiled and a WAV deleted, the one before put back without it: 21;
`stick_check` reads both files back after each: one piece, the sum right) and **midi** (from the
jack with the stick in: the transport, every control, program changes, the bend, the lock, the settings' rows: 161). Each runs on a FAT32 image, then on an exFAT one
(`stick_img --exfat`: `drive-exfat` and so on), where `stick_check` counts the clusters in use in the allocation
bitmap, as a file in one piece has no chain in the FAT.
A suite passes when every `expect` in it says ok. `sh tests/run_host_tests.sh screens` makes the manual's screenshots
(`app/docs/img`) on a stick of demo loops made from sines and noise (`stick_img demo`), so no one's own audio is in
them; `tests/host/png_pack.py` deflates them (~150 KB for the nineteen).

### 8.2 The debug log

`app/dbg.c` keeps a log of lines in an 8 KiB ring, each stamped with the seconds since the start:

- **What goes in:** the start (version, build time, the loops, the memory, a crash before this start with its
  registers); every control used; the knobs' values once they rest; warnings at once when a deck drops out, the
  audio is late or a page fails to load; and a stat line every 5 s while decks play (a minute when not): the audio's
  load (CPU %, the render's average and longest time), the longest frame, the streamer's longest gap, pages loaded,
  the longest page decode and the dropouts per deck.
- **Where it lives:** in NOINIT RAM, after the platform's crash record, so a restart (a crash, the watchdog, an
  update) keeps it. A power-off loses it.
- **Read it over USB:** the firmware has a USB serial port beside USB MIDI (`usb_console`). `python
  tools/flutter_log.py` finds it, prints the whole ring, then follows it, and writes a copy to `local/logs/`. Commands
  (typed, or `--cmd`): help, stat, decks, log, saved, save, clear.
- **Saved to the flash** (store object OBJ_LOG, which a power-off keeps): the newest 3.7 KB when the console says
  `save` (SHIFT + SAVE did too, until 2026-12-15), and by itself at the first start after a crash. The console's `saved` prints it.
- The platform's own records are on too: its crash history and debug stats (`crash_history`, `debug_stats`; read
  with fm1-base's `tools/fm1_remote.py crashes` and `stats`). flutter adds its dropouts, the streamer's gap, the
  worst load and whether decks play to the stats.

### 8.3 The browser emulator

The whole firmware in a web page (`sh tools/build.sh --web`: `app/build/emu`; the site's `emu/`): the host simulator
(§8.1) compiled to WebAssembly and run in an AudioWorklet, with fm1-base's page for the panel, the screen and the
lights (its `web/emu`). It isn't a copy of flutter: `app.c` and the engine are the same source, so it has the same
controls, faults and limits. From fm1-base's optional parts it has **reboot** (Restart, the update mode) and **midi**
(the computer's MIDI ports, in as from the USB port: part 10 of the manual can be tried on it).

Our own part is the USB stick, as flutter has nothing to play without one:

- **Its sectors** are a sparse disk (`app/web/emu/stick/disk.js`): 512 MiB, FAT32, in pieces of 64 KiB made as they
  are first written, so a new stick with its demo loops takes about 7 MiB of memory. The worklet has the stick the
  firmware reads and writes (`app_worklet.js`; `app/web.c`'s `stick_move`, copies in memory, never a wait); the page
  has a copy, sent what changed every half second.
- **Its speed** is the first stick's, as measured on the FM-1 (§3): 0.5 ms a command and 0.47 ms a sector, about
  940 KiB/s, so pages take as long to come as there. A slower stick's dropouts aren't shown.
- **Its files** are read and written by the firmware's own FatFs, compiled for the page (`app/web/stick/stick_fs.c` to
  `stick.wasm`; `volume.js`): the stick formatted, the demo loops made (`demo.h`, the screenshots' ones), WAVs added in
  one piece, dubs downloaded. Two FatFs on one volume would spoil it, so files change only while the stick is out of
  the FM-1: the page pulls it out, changes it and plugs it in again, and the session (§3) puts the decks back.
- **It is kept** in the browser (IndexedDB, `keep.js`), a record a piece, each save one transaction: a page closed in
  the middle leaves what a stick pulled out would have. One tab has it at a time; another gets a copy.
- **A new stick has a session** (`stick/session.txt`), so the first thing a visitor can do is press PLAY: Pad, Bells,
  Beat 90 and Drone on the decks. `node tests/emu_test.mjs --session` makes it by playing the emulator: run it again
  if the session's format or the demo loops change.
- **At power-on the USB port is a device**, as on the FM-1 (§3); a button on the page turns USB PORT to STICK.

`tests/emu_test.mjs` runs `app.wasm` and its worklet under Node (fm1-base's `emu_harness.mjs`), playing both the page
and the player: the stick's files, the session back, four decks for 15 s with no dropout, MIDI, a dub made and read
back from the page's copy, the stick pulled out and changed, a restart. `tests/emu_browser.mjs` opens the page in a
headless Chrome: the sound running, the buttons, the stick kept across a reload, a WAV added, a second tab, a phone's
width. Both want Node 22 or later.

## 9. Milestones

- **M0, done:** the engine, the send effects, the tests and the render tool; this design.
- **The flash build (on the device):** the engine on loops kept in the firmware (up to sixteen, the rack, §6), so
  the sound, the controls and the screen can be tried before the USB drive exists. Since the library page
  (2026-12-11) the firmware has no loops: they are a developer's option, built in only when `local/dev_loops.h`
  (`make_loops.py`'s output) is there, for working without a stick.
  - `fm1.toml`'s `app_end` 0xDC000 makes the app's slot 881 KB (581 KB before), ending where the app's store objects
    begin, so the settings stay where they were (fm1-base's staging, the crash history and the stats are above it).
    That holds ~64 s of loops: `make_loops.py --total 64` shares it among them.
  - `tools/make_loops.py` cuts each loop from your own WAV files: where the sound is steadiest, with the loop point
    crossfaded in, mono at 22.05 kHz, as IMA ADPCM pages (4:1) that decode on their own. Its output
    (`local/dev_loops.h`) is your audio, so it stays out of git; without it the decks are empty.
  - A WAV's own loop (its `smpl` chunk's first) comes with it, as `FL_WAV_LOOP` in samples of the excerpt: the
    excerpt starts 0.4 s before it (its crossfade ahead of the loop, so the loop is the file's sound as it was), and
    the tape starts on it when WAV LOOPS is on. A `loops.h` made before this has none (`FL_WAV_LOOPS` undefined).
  - The firmware decodes a page as a deck reaches it, behind the engine's own `tp_io_t`, so the engine streams the
    flash as it will stream the stick. No recording (no input yet, and the loops are masters).
  - The cassette screen, the key controls and the debug log (§6, §8.2).
- **M1, the USB drive:**
  - The MSC host patch (from PHREAK's reader, §3), the drive's FatFs, and a probe app.
  - Before that, a quick check: PHREAK's LOAD FROM USB on our sticks and adapters, to know the hardware path works.
  - The probe app finds a stick, shows its name and size, runs a read and write speed test with a histogram of
    write stalls, mounts FAT and lists `/LOOPS`.
  - Try several sticks. This decides the page and command sizes and the number of decks (§3, the gate).
- **M2, one deck from the stick:**
  - Browse the library and load a master (or a tape), played where it is.
  - Play, speed, reverse, motor, loop points.
  - The ring screen.
  - **First step, done (2026-12-11, in the simulator, then on the device):** once a stick's test ends, its
    `/LOOPS` masters are the rack (`app/stick.c`, `app/wav.h`), so SHIFT + SELECT browses them and every deck
    control plays them where they are; their waveforms for EDIT are read off the stick while the decks want no
    page; the flash's loops come back when the stick goes. Then: the library as soon as the stick is mounted (the
    speed test only on STICK + TEST), EDIT's zoom on a master, and seeks and changes that wait for a page's run
    past where they land (a START turned on a master dropped out without it). On the device (the 4 GB "General
    UDisk", 16 masters, 15 of them mono 16-bit at 44.1 kHz in 2 pieces, one stereo in 1): `/LOOPS` read in 278 ms;
    four decks played off the stick together with no dropout and no late render, the stream's gap at most 5 ms,
    the CPU 47–50 %; deck 4 turned through all 16 at once, clean; pulled out, the flash's loops back. (The files
    were MP3 inside WAV, format 0x55, which the library refuses: converted to PCM first.) Not yet tried there:
    START and END on a master (the zoom, the landing).
  - **Then, in the simulator (2026-12-11):** 64 masters, and the folders in `/LOOPS`: a stick with 71 in four
    folders and the top (and a hidden folder, and one four deep): the first 64 taken, sorted by folder then name,
    read a file a pass (no dropout meanwhile); EDIT's waveforms in 16 slots, deck 1 turned through 16 tapes (17
    read, the oldest making room); pulled out mid-reading, the reading called off. On the device: four decks off
    the stick with no dropout, deck 3 turned through 15 of the 64, START and END turned on a master; but a paused
    deck at its loop's start, END turned, counted dropouts (its Hermite's sample before the head is round at the
    loop's end, a page that took milliseconds to come): the engine now counts only what is heard (`test_still_edge`).
  - **The library page (2026-12-11, in the simulator):** the rack no longer filled at once, nor anything built in
    (asked for: you choose what goes on it). The rack starts empty; SAVE's page lists `/LOOPS` a folder at a time,
    and SEL puts a WAV on the rack or takes it off (§3, §6). A stick with 71 WAVs in folders: the rack filled to
    64 from five folders, the 65th refused; a tape taken off while a deck played the one after it (that deck on,
    its place one down), refused while a deck played it, a paused deck's emptied; the maps closing up; pulled out,
    the decks emptied.
  - **Make dub and `/TAPES` (2026-12-12, in the simulator):** OCT+ on a WAV makes a dub of it in `/TAPES` at 15, 7½ or
    3¾ ips (§3), the library's top then listing `/LOOPS` and `/TAPES`. A test stick with five masters: dubs at each speed
    of mono 16-bit, stereo 16-bit and stereo 24-bit 48 kHz masters, one in too many pieces for the rack, one at
    22.05 kHz (7½ ips its slowest), one while a deck played another dub (no dropout), one named " 2", one stopped half
    way (deleted), one cut short by pulling the stick out (only `DUB.TMP` left, made over by the next). Read back off
    the image after (a checker with FatFs): every dub one piece, a whole number of pages, its header as D3 has it, its
    samples as the master's ramp halved in doubles has them (off by 0), its loop its master's scaled; every cluster of
    the volume in one file or folder (none shared, none lost); every file outside `/TAPES` as a fresh image has it.
    The simulator's begun transfers end on its clock, which stands still within a frame, so a wait for one (before
    FatFs) never ends if the stick's commands are given a time: these runs give them none, as the other library
    tests do. Still to do: the ring screen.
  - **The stick's top, and refusals that say what to do (2026-12-13):** on the device the first library opened on a
    stick whose `/LOOPS` held WAVs with MP3 inside (format 0x55), listed and then refused with only NOT 16/24-BIT
    PCM. A required folder would confuse, so the library opens on the stick's top and any WAV outside `/TAPES` is a
    master; other sound files are listed (dim), and a file refused gets the three-row popup (§6) with why and what to
    do. The library's text went from FONT_T (10 px) to FONT_S (15 px), 10 rows. SAVE held (the log) became SHIFT +
    SAVE. In the simulator: the masters stick's top (a 32-bit float WAV, MP3 inside a WAV, an MP3, a WAV) each refused
    with its popup, for the rack and for a dub, the popup gone on a turn; the other suites through `LOOPS/` from the
    top.
  - **The preview (2026-12-13):** PLAY on the library page plays the WAV under the cursor (§6), asked for on the
    device. In the simulator: a 1 s WAV played round, 55 pages read and none late, every page its ramp; the cursor
    onto an MP3-inside WAV (stopped; at rest, NOT PLAYED) and back (played again); a master played while a dub of it
    was made (none late, the dub checked after as before); the rack suite's PLAY on the page (a deck paused) moved
    off it.
    On the device (2026-12-15) it went silent after a few tapes were on the rack: its log ("no page heard after 1
    s ... stick busy") showed a 6-minute tape's waveform holding the stick, its reads each beginning the next, so the
    preview's first page never began. The waveforms' reads and a dub's now give way while the preview wants a page
    (its ring is 4 pages, so they still have most of the stick). The simulator's stick is too quick to show it; the
    dub suite plays a preview while a 60 s tape's waveform is read.
  - **The library on REC (2026-12-15):** asked for on the device, in two steps. First OCT+ took choosing from SEL,
    so OCT+ and OCT− were forward and back, and SEL made a dub. Then SEL on the library page proved confusing (it
    reads as "select"), so choosing went to a tap of REC and Make dub to REC held 500 ms (as SEQ's hold rewinds),
    OCT− staying up a folder; OCT+ and SEL do nothing there. While a dub's speed is asked, REC makes it; while one
    is made, REC held twice (within 3 s) stops it. The suites' presses changed to match, and the library suite
    checks that OCT+ and SEL do nothing (94 checks).
  - **SEQ: the lock and REWIND ALL (2026-12-15):** asked for on the device: a lock that keeps the loops' speeds and
    places in proportion, every change of speed, direction or place acting on them all, and a rewind of every tape.
    SEQ pressed locks (§6) and held rewinds all; the engine's side is in §4.2. `tape_test` checks rewind all (on
    their own and locked: every deck in the same block, at its loop's start or end), a minute held, decks joining,
    unlocking, and a change at once while held (it lands on its place, no dropout); the `sync` suite runs it in the
    firmware (75 checks, FAT32 and exFAT).
  - **exFAT (2026-12-13):** sticks over 32 GB come formatted exFAT, and asking a player to format one FAT32 first
    loses them at the start. FatFs's exFAT is on (§3, File systems; `0002-exfat.patch`), the drive's log names the
    file system and its cluster size, and a WAV over 4 GiB is refused. In the simulator every suite runs on exFAT
    images too, all passing: masters in one piece and in many, 71 in folders, six dubs made (each in one piece, the
    clusters in use 2,275 in files and folders and 2,275 in the bitmap, none shared). Still to do: an exFAT stick
    on the device.
  - **MIDI in (2026-12-16):** the transport, then control and program changes (§6), asked for to play along with other
    machines. Writing its suite found three older faults. A tape with loop points of its own, put on an empty deck,
    started part-way into its loop (`tp_change` loaded it at sample 0). A deck emptied while it played kept its last
    step, so the next tape moved 3 ms before it was played. The session's and the preview's waits ended at once when
    they began on an even millisecond (`plat_ms() | 1u` is then a millisecond ahead). In the simulator; the jack itself
    is still to be tried on the device.
- **M3, four decks:** the character pages, the effects, the mixer. RAM code if the render stalls.
- **M4, recording:** new tapes, dubs (REC on a master, filled in behind; Make dub), overdub and punch, the record page, the output into a file (§6, REC), PRINT. **The session on the stick: built (2026-12-16, §3), in the simulator**; sessions with names later.
- **M5, release:**
  - The SD card as a drive.
  - Manual and site. **Drafted (2026-12-12):** `app/docs/MANUAL.md` (for players: what you need, the library and
    Make dub, the decks, the pages, the keys, the settings, what is written on the stick, troubleshooting) with the
    simulator's screenshots, and the site's front page `app/site/landing.md`, where fm1-base's `make_site.py` looks for
    them; `fm1.toml` has the site's `install`, `site` and `screenshot` for firmware.json (substatica.github.io/flutter-fm1). `make_site.py` also wants the browser emulator's build (`emu/app.wasm`; below).
  - The site without the emulator. **Made (2026-12-15):** `tools/make_site.sh X.Y [OUT]` builds the release and
    the site, with `--no-emu` (`patches/fm1-base/0003-site-without-emu.patch`: no `emu/`, no Emulator link; the
    pages' header shown for a title of the firmware's name in any case, as flutter's "flutter" is FLUTTER in
    fm1.toml): the front page, the web installer, the manual and the download. On the repository's `gh-pages` branch. The installer's page also has flutter's own
    words on powering a USB drive (`app/site/install.html`, put there by `0004-site-install-words.patch`).
  - The browser emulator. **Built (2026-12-16, §8.3)**, in Chrome on the PC; `tools/make_site.sh` puts it on the site
    from 0.2-beta on. Safari, Firefox and a phone are still to be tried.
  - Release. **0.1-beta, the first (2026-12-16):** the repository public, the package on its releases page, the site.
    **0.2-beta (2026-12-16):** MIDI in, and the browser emulator on the site. MIDI through the real jack is untried.
- **Later:** a computer's audio as a source (with the SD card, D5); a voice on the keys (D5); a hub with a stick
  and an audio interface; LINK (the four decks as one four-track); lift and drop
  between decks (OP-1); splice markers (`cue` chunk, Morphagene); loop lengths locked to MIDI clock.
