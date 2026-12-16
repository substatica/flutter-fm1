# flutter

**Experimental Tape Machine** for the M-VAVE FM-1, with its loops on a USB stick.

**Status: beta, in early development.** Every build and release is a beta for now (releases are named `X.Y-beta`,
and the boot screen says BETA): expect changes and rough edges. The tape engine and its effects run and are tested on
a computer. On the FM-1 it plays WAV files from a USB stick: choose them in its library, up to 64 on the rack, any of
them on any of the four tapes, and make dubs of them (copies at a slower tape speed, or of a file that won't play
as it is). Recording comes later ([milestones](docs/DESIGN.md#9-milestones)).

## Install

Open the [install page](https://substatica.github.io/flutter-fm1/install/) in Chrome or Edge, with the FM-1 connected
by USB, and press Install. The same page puts M-VAVE's own firmware back. You install it at your own risk. The
packages are on the [releases page](https://github.com/substatica/flutter-fm1/releases), and the
[manual](https://substatica.github.io/flutter-fm1/manual/) has how to play it.

**To play loops from a USB drive you also need a USB-C OTG charge splitter cable or a powered USB hub**, as the FM-1
doesn't power its USB port: see [Hardware](#hardware).

To try it without an FM-1, the [emulator](https://substatica.github.io/flutter-fm1/emu/) is the same firmware running
in your browser, with demo loops or your own WAVs on its USB stick.

## The idea

- **Four tape decks**, each running a loop of its own length, so they drift against each other as Eno's tape loops
  did.
- **Tape on a USB stick.** The loops are played from and recorded onto a stick plugged into the FM-1, so they last
  minutes rather than seconds. They are plain WAV files that a computer can read and write.
- **Your samples are the master tapes.** A WAV file plays straight from the stick with every deck feature. Recording
  onto one makes a dub, a copy on the stick, so your originals are never changed.
- **Each deck has its own motor:** any speed, forwards or backwards, tape stops and spin-ups, and three tape speeds
  (15, 7½ and 3¾ ips).
- **Sound on sound:** overdub and punch in at any speed, from the FM-1's own output: the other decks bounced onto
  one, its echo going round. A loop can also wear as it plays, losing a little with every pass (generation loss).
- **Record the output:** the whole mix into a WAV file on the stick, from the first PLAY to REC.
- **Tape character:** wow, flutter, dropouts and snags, saturation, age and hiss.
- **Effects:** a three-head tape echo, a reverb, a chorus (tape double-tracking) and a tape flanger, on sends.

Where the ideas come from, including the OP-1, Frippertronics, the Space Echo, Basinski and other FM-1 firmwares:
[docs/INSPIRATION.md](docs/INSPIRATION.md).

## Playing it

The [manual](app/docs/MANUAL.md) has all of this, with pictures of the screen.

At power-on, FLUTTER and a cassette playing show for a couple of seconds; touch any control to skip it. Then the
screen shows the four tapes as cassettes, empty (NO TAPE): the tapes come from a USB stick.

1. Put your WAV files (16 or 24-bit PCM, mono or stereo) on the stick, at its top or in folders. MP3 files, and MP3
   inside a WAV, don't play: they're listed, and choosing one says why and what to do.
2. Plug the stick in (see Hardware), press **GLO**, turn SELECT to USB PORT and turn K1 to STICK.
3. Press **SAVE** for the library: SELECT picks a row, **REC** opens a folder or puts a WAV on the rack (its
   place shows on the right; REC again takes it off) and onto the first empty deck, so the first four fill the
   decks. **OCT−** goes back up. **PLAY** plays the WAV, to hear it first (and then each one the cursor stops on,
   till PLAY again). A file it can't play gets a message in the last rows: why,
   and what to do. SAVE again goes back to the tapes.
   - **REC held** (half a second) makes a dub of a WAV: a mono copy in the FM-1's own format, put in `TAPES` (at the
     stick's top), at 15 ips (its own rate), 7½ ips (half: half the size, duller) or 3¾ ips (a quarter). SELECT
     picks the speed, REC makes it, OCT− doesn't. It's made while you play (the row and the foot show how far; REC
     held twice stops it), then goes on the rack. A dub is named after its WAV ("Rain 7.5 ips.wav"). A file the
     rack refuses as being in too many pieces on the stick plays once dubbed.
   - OCT+ and SEL do nothing in the library.
4. **PLAY** plays the selected deck. **K1** (TAPE, HOME's first dial) puts another tape from the rack on it.

One tape is selected (orange), and the controls are its:

- **SELECT** picks the tape (on the settings page, a setting).
- **PLAY** plays or pauses it. The PLAY light is green while it plays.
- **PRESET** is its speed, up to ×2, and on through zero into reverse.
- **K1–K4** turn its settings. A button brings up a page of them under the tapes (its light is on), four at a time;
  **ALGO** scrolls to a page's next four; ticks on the right show which you're on, and its name stays on the top
  line:
  - **HOME:** its tape, then level, speed and wobble (wow and flutter together, from the tape's own up to
    seasick). TAPE turns through the rack (the name shows on the cassette and the top line, its place on the dial),
    and the tape changes once the knob rests for about a third of a second. The deck plays on at its own speed and
    settings, and each tape keeps its own start and end. Before the rack's first tape is EMPTY, which takes the
    deck's tape off.
  - **ENV**, TAPE: wow, flutter, age, saturation; ALGO goes on to damage (dropouts and snags).
  - **FX:** the tape's sends to the echo, the reverb, the chorus and the flanger (the reverb's 20, the rest 0).
    ALGO goes on to its filter (turn left from OFF for a low-pass, right for a high-pass), the echo (time,
    feedback, tone, wobble), the reverb (size, damping), the chorus (rate, depth), then the flanger (rate, depth,
    feedback); those are shared by all four tapes. The flanger is deepest with its send at full. **SHIFT + FX**
    resets the tape's sends and filter, once SHIFT + FX again within 3 s confirms it.
  - **EDIT:** the loop's start and end, and pan. The tapes give way to the selected tape's waveform, with the start
    and end marked on it and the tape outside them faded; while you turn the start or end it zooms in round it.
    Moving the start sends the tape there.
  - **SEL**, SOLO: each tape on or muted, a dial each (right on, left muted). **SEL held** solos the selected tape;
    held again, with it the only one on, every tape is on again.
- **The keys:** the lowest and the highest, F3 and G5, are both **SHIFT** (either one, so either hand has it). Then each tape has five keys in a row: live button 1, a select key,
  live button 2, a select key, live button 3. Left to right the groups are tapes 1, 3, 2 and 4, so each half of the
  keyboard is a column of the screen, top tape first, and the top tapes have their live buttons on black keys, the
  bottom ones on white. Tape 1 is F♯3 to A♯3 (the live buttons on the black keys, G and A select it), tape 3 is C4
  to E4 (the live buttons on C, D and E; C♯ and D♯ select it), tape 2 is F♯4 to A♯4, and tape 4 is C5 to E5.
  - **The live buttons** are set on the settings page (below); at first they are PLAY, DRAG and MUTE.
    - **PLAY** plays the tape, or pauses it (it stays where it is).
    - **MUTE** silences it (and its sends to the effects) while it plays on; press again to bring it back. A muted
      tape shows MUTE in red under its cassette.
    - **DRAG**, held, slows the tape like a finger on the reel: a touch dips the pitch, a long hold drags it to a
      halt, and let go it comes back up to its speed.
    - **PUSH**, held, speeds it up toward twice.
    - **REVERSE** turns the tape round at the same speed; press again to turn it back.
    - **THROW**, held, sends all of it into the echo.
    - **DAMAGE**, held, gives it all the dropouts and snags it can take.
  - Every tape's three glow at half brightness, and the selected tape's are fully lit. The ones engaged (playing,
    muted, reversed, held) flash, on every tape: the selected tape's between full and half, the others' between half
    and off.
- **SHIFT** (both keys) glows at half brightness, and lights while either is held. Hold it and the controls act on all four tapes (every
  cassette turns orange): PLAY plays them all if none is playing, or pauses them all; PRESET and the dials move
  every tape's setting by the same step. The tapes' keys aren't affected: each always acts on its own tape.
- **GLO** opens the settings page; GLO again, or a page button, goes back (and saves the settings, which a power-off
  keeps). SELECT picks a setting (the page scrolls) and K1 changes it: the three live buttons, how hard DRAG and PUSH
  pull, the motor's glide (how long playing, pausing and speed changes take), PRESET's step (0.01 to 0.10), WAV
  LOOPS, CHANGE TAPE, the accent colour (orange, amber, red, pink, violet, blue, cyan or green), USB PORT, RESUME
  SESSION and MIDI's (below).
  - **WAV LOOPS** (on at first): a tape starts on its WAV's own loop points, if the WAV has them (a `smpl` chunk,
    as samplers and loop editors write). Off, it starts on the whole tape. It acts as a WAV goes on the rack.
  - **CHANGE TAPE**: AT ONCE (the default), the TAPE dial changes the loop as the knob rests. AT LOOP, a playing
    tape finishes its loop first (CUED shows under the cassette until it comes round); turning back to the loop
    playing calls the change off.
  - **USB PORT**: COMPUTER at every start. STICK makes the port a host for a USB stick (FAT32 or exFAT, on a powered OTG
    cable: see Hardware); once the FM-1 finds it, the session is back as you left it, or, on a new stick, the
    rack is empty until you choose WAVs in the library. STICK + TEST first measures the stick's speed and shows it ("R 612 W 405 KB/S"): it writes a 1 MiB
    file, `FLUTTER.TMP`, reads it back and deletes it. Apart from that, the dubs you make (in `TAPES`) and the
    session (in `SESSIONS`), nothing on the stick is written: your WAVs never are. On STICK, a
    computer can't see the FM-1 (to update it, or for its log). Turn the row back to COMPUTER, then
    `python tools/flutter_log.py` shows what happened (switch the FM-1 off first and its log is lost).
  - **RESUME SESSION** (on at first): the stick keeps the session. Off, nothing is kept, and the rack starts empty.
- **The session is kept on the stick by itself:** the rack, each deck's tape, the loops' ends, every setting and the
  lock, a couple of seconds after the last change. Put the stick in again (USB PORT to STICK) and it's all back,
  paused. A WAV that's gone is left out, and the top line names it.
- **MIDI** comes in on the TRS jack, with the stick in. Start, Stop and Continue play every tape from its loop's start,
  pause them and play them on, at once. Tapes 1 to 4 are on channels 1 to 4 (control changes for the dials, program
  changes for the rack's tapes, pitch bend for the speed), and channel 5 is for what they share. The settings have MIDI
  IN (everything, start and stop alone, or off), MIDI CHANNELS, and MIDI MONITOR, which shows the last message. The
  [manual](app/docs/MANUAL.md) has the tables. The tempo isn't followed yet.
- **SAVE** opens the library (above); SAVE again goes back. **SHIFT + SAVE** clears everything: every deck emptied and
  stopped, the lock, mutes and solo off, every tape's settings and speed and every effect as they started, once SHIFT + SAVE again within 3 s confirms it.
- **SEQ** locks the tapes together, as the reels of one machine (its light on, LOCK on the top line): each keeps its
  speed as a share of the transport's and its place against the others, while PRESET, SPEED, PLAY, DRAG, PUSH and
  REVERSE, on any tape, move them all. SEQ again unlocks, each tape going on at its speed. **SEQ held** half a second
  rewinds all: every tape to its loop's start at the same moment, locked or not.

B3, F4, B4, F5 and F♯5 aren't used yet.

## Hardware

- **A USB thumb drive** formatted FAT32 or exFAT, as they come (not NTFS or a Mac's own formats):
  [Amazon](https://referrals.substatica.com/?sku=usb-thumb-drive),
  [AliExpress](https://referrals.substatica.com/?sku=ali-express-usb-thumb-drive). An external hard drive or SSD
  should work too if it's formatted the same way, up to 2 TB, but none has been tried on an FM-1 yet.
- **A way to power it. The FM-1 does not power its USB port**, so a drive plugged straight in isn't found. Use one of
  these:
  - **A USB-C OTG charge splitter cable** (a Y cable with a charging input), with a charger plugged into it:
    [Amazon](https://referrals.substatica.com/?sku=usb-charge-splitter),
    [AliExpress](https://referrals.substatica.com/?sku=ali-express-usb-charge-splitter).
  - **A USB hub with its own power supply.** Not every hub works: some power only their own ports, and the FM-1
    doesn't find those.

The Amazon and AliExpress links are referral links: buying through them supports flutter.

## For developers

- The design, its decisions and the open questions: [docs/DESIGN.md](docs/DESIGN.md).
- Sources and licences: [docs/SOURCES.md](docs/SOURCES.md).
- Engine tests (Linux or WSL, any C compiler; ASan and UBSan when available):

  ```sh
  sh tests/run_tests.sh
  ```

- Hear the engine: `build/tests/render IN.wav OUT.wav name=value ...` (see DESIGN §8).
- The firmware in the host simulator (DESIGN §8.1): the stick, the library, the rack, Make dub, the lock, the session and MIDI, over
  stick images made for them; and the manual's screenshots:

  ```sh
  sh tests/run_host_tests.sh                # drive, library, rack, dub, sync, session, midi
  sh tests/run_host_tests.sh screens        # app/docs/img, on a stick of demo loops
  ```
- The firmware (Linux x86-64 or WSL, with JieLi's toolchain; see the script):

  ```sh
  python tools/make_loops.py --total 64 a.wav b.wav    # optional: a developer's build's loops in the firmware (up
                                                       # to 16, 64 s shared), from your own WAVs: local/dev_loops.h
  sh tools/build.sh                                    # app/build/flutter.fwsc
  sh tools/build.sh --host                             # the host simulator (DESIGN §8.1)
  sh tools/build.sh --web                              # the browser emulator, app/build/emu (DESIGN §8.3; Emscripten)
  python platform/fm1-base/tools/fm1_install.py app/build/flutter.fwsc   # needs mido and python-rtmidi
  ```

- **The debug log** (DESIGN §8.2): with the FM-1 on USB, `python tools/flutter_log.py` prints the log, follows it
  and keeps a copy in `local/logs/` (needs pyserial). Type `help` for its commands.
- The platform: `sh tools/fetch_platform.sh` fetches the pinned fm1-base and felucca-bsp into `platform/`.

## Licence

GPL-3.0-only ([LICENSE](LICENSE)). `app/dsp/reverb.c` is Mutable Instruments Clouds' reverb (MIT, Emilie Gillet), as
ported by [murmur](https://github.com/substatica/murmur-fm1). It is built on
[fm1-base](https://github.com/charlesvestal/fm1-base) and [felucca-bsp](https://github.com/hugelton/felucca-bsp)
(MPL-2.0). Not affiliated with M-VAVE or Teenage Engineering.
