# Inspiration

Where the ideas in [DESIGN.md](DESIGN.md) come from, and what else exists for the FM-1. Everything here is used for
ideas only: no code, text or art was taken from any of it. Licences are in [SOURCES.md](SOURCES.md).
Research done 2026-12-10.

## 1. The OP-1's tape

Teenage Engineering's OP-1 records onto a virtual four-track tape, and the tape is the instrument as much as the synths
are ([OP-1 guide: tape mode](https://teenage.engineering/guides/op-1/original/tape-mode)).

- **Tape tricks.** With the tape running, keys do things to it: loop a stretch, play it reversed, a *break* (tape
  stop) and a *chop*.
- **Tape speed** steps 25, 50, 100 and 200 % (shift and the white encoder): recording at half speed and playing back at
  full is how the OP-1 gets its octave-up and lo-fi sounds.
- **Lift and drop:** cut a stretch of tape and drop it elsewhere, or on another track.
- The tape is drawn as turning reels. You see it moving and slowing down.
- The OP-1 field adds a speed nudge and momentary reverse and stop.
  ([Sound On Sound's review](https://www.soundonsound.com/reviews/teenage-engineering-op-1-field))

**Taken:** tape tricks on the keys, speed as a performance control, the motor that is seen and heard to slow down,
recording at a speed other than playback (D3, §4.3). Lift and drop is for later.

## 2. Real tape loops

- **Brian Eno, *Music for Airports* (1978)** and ***Discreet Music* (1975):** loops of different lengths, never
  lining up the same way twice, so the piece keeps changing on its own. *Discreet Music* runs a synth through two tape
  machines as a long echo, where the repeats decay as the tape passes from one machine to the other.
  **Taken:** four decks of unequal loop lengths, free-running. The ring screen exists to show it (§6).
- **Fripp & Eno, Frippertronics:** two reel-to-reel machines a few seconds apart, the second playing back onto the
  first, so each pass is played over and partly kept. **Taken:** PRE below 1 (§4.3, sound on sound).
- **Steve Reich, *It's Gonna Rain* (1965):** the same loop on two machines drifting out of phase. **Taken:** two decks
  can play one tape with different loop lengths or speeds.
- **William Basinski, *The Disintegration Loops* (2002):** old loops shedding oxide as they played while he recorded
  them, the music falling apart over an hour. **Taken:** WEAR and PRINT (§4.3): the tape is worn a little more each
  pass, low-passed, noisier, flaking.
- **Roland RE-201 Space Echo:** a tape loop passing several playback heads, the heads chosen in combinations, with
  feedback that runs away into a howl. **Taken:** the send echo's three heads, its HEADS bits and its runaway (§4.5).
- **The cassette Portastudio:** four tracks, bounce down, varispeed. **Taken:** bouncing the mix onto a deck (D5),
  LINK later (D4).
- **Tape itself:** wow (slow speed wobble from the capstan and reels), flutter (fast wobble), saturation, a high end
  that rolls off as tape slows down or ages, hiss, dropouts where the oxide is thin, and inertia when the motor stops.
  ([Sound On Sound: tape effects](https://www.soundonsound.com/techniques/tape-effects-reaper))
  **Taken:** all of §4.4, and the tape speeds of D3: 15, 7½ and 3¾ ips.

## 3. Digital tape emulators

- **Chase Bliss × Cooper FX, Generation Loss MKII** (pedal): a worn VHS deck. Separate WOW and FLUTTER, SATURATE,
  FAILURE (dropouts and pitch snags), hiss and dull filters
  ([manual](https://www.chasebliss.com/s/Generation-Loss-MKII_Pedal_Chase-Bliss_Quick-guide.pdf)).
  **Taken:** separate WOW and FLUTTER; DROPS that snag the pitch as well as the level (§4.4).
- **Make Noise Morphagene** (Eurorack): reels of WAV files on a microSD card, up to 32. Splices mark the reel, and
  genes are grains within a splice. Vari-speed runs +12 to −26 semitones, through zero and backwards
  ([Sound On Sound's review](https://www.soundonsound.com/reviews/make-noise-morphagene)).
  **Taken:** audio as WAV files on removable storage, readable by a computer (D3); splice markers later.
- **monome norns, softcut:** buffers with a play and a record head, rate, PRE and REC levels, and crossfades at loop
  points. Known from its documentation; its code was not read. **Taken:** the shape of the deck's controls: PRE,
  REC, FADE at the splice (§4.2, §4.3).
- **Audio Damage Traverse:** a tape echo with the tape inside the feedback loop, so every repeat is re-processed
  ([KVR](https://www.kvraudio.com/news/audio-damage-releases-traverse-lo-fi-tape-effect-for-macos-windows-linux-and-ios-67152)).
  **Taken:** the echo's tone, drive and wobble sit inside its feedback (§4.5).
- **Recurse and other "disintegration" plug-ins** (after Basinski): degradation that builds up over loop passes.
  **Taken:** WEAR builds up on the tape, so it survives a reload and a power cycle.

## 4. What is new here

Every tape machine above keeps its loops in its own RAM, or on its own card. On the FM-1, every tape firmware so far
keeps its audio in the FM-1's own memory (§5), so loops last seconds.

Two FM-1 firmwares read USB sticks. **PHREAK** (§5) loads WAVs from a stick into flash and previews them streamed
from it. **SAMPLA** 1.6 (DanZai, GPL-3.0, December 2026; SOURCES #24, found 2026-12-11) does it while it plays: up
to four WAVs streamed from the stick beside its sampler, songs saved onto it, FAT32 and exFAT. Its source is said to
be in a zip that its site does not link. As far as we found, nothing on the FM-1 yet records back onto a stick as
it plays. That needs a mass-storage host that never blocks and can write, beside the audio. PHREAK's reader is where
it starts (DESIGN §3), or SAMPLA's, if its source comes.

## 5. Other FM-1 firmwares

From [The Firmware Hub](https://thefirmwarehub.com/)'s catalogue (448 firmwares, read once on 2026-12-10) and a GitHub
search. In the catalogue, none mentions USB storage. PHREAK and SAMPLA, which are not in the catalogue, read USB
sticks.

### Reading USB sticks

| Firmware | Repo | Licence | What it does |
| --- | --- | --- | --- |
| **PHREAK** 1.9 | [dagnazty/phreak-fm1](https://github.com/dagnazty/phreak-fm1) (`firmware/src/usbstick.c`) | GPL-3.0 | A six-track groovebox, built on SLOOP. **LOAD FROM USB** (hold OCT+ at power-on) browses a FAT32 stick through an OTG adapter with a charger. It loads WAVs into the FM-1's flash as 22 kHz ADPCM sample slots, about 6.3 s each, and previews a WAV streamed from the stick for up to 30 s. It is read-only and a separate mode, with no music running and the computer link off. Its author tested it on one FM-1. DESIGN §3 has what it does and lacks; M1 ports its reader |

### Tape loopers and tape samplers

| Firmware | Repo | Licence | What it does with tape | Notes for us |
| --- | --- | --- | --- | --- |
| **VISCERA:TAPE** | [De-Pattern/viscera](https://github.com/De-Pattern/viscera) ([site](https://de-pattern.github.io/viscera/)) | none stated | A four-track cassette Portastudio looper: four mono tracks of 4-bit ADPCM, 2.4–4.8 s each. Records from Bluetooth or USB audio; overdub and punch-in; per-track speed, pitch and pan; bounce through a resonant filterbank; knob-motion recording; slicing; two LFOs | The closest to this design. It is on M-VAVE's official SDK, so it is limited to seconds in RAM. **Ideas only** (no licence) |
| **REEL-1** | [rubenbass/fm1-reel1](https://github.com/rubenbass/fm1-reel1) | MPL-2.0 | A tape-reel sampler after the Morphagene. The reel holds 2.7 s at 44.1 kHz, 5.4 s at 22 kHz or 10.9 s at 11 kHz (REC RATE). Cut into splices, played as genes on four drifting tracks; sequencer, delay, reverb freeze. A phone mode has a 3-minute reel | Its REC RATE trades length for bandwidth, as our tape speeds do (D3). Its reel lives in RAM |
| **LOOPHEADS** | [jaak-stjaaques/LOOPHEADS-public](https://github.com/jaak-stjaaques/LOOPHEADS-public) | GPL-3.0 | Four "tapes" of note loops (MIDI events, not audio) with overdub, scales, and notes fading by "Memory Leak" | Loops of notes, not sound. Its fading is like our WEAR |
| **fm1-tape** | [bryanf2311/fm1-tape](https://github.com/bryanf2311/fm1-tape) | — | An OP-1-style tape UI (reels, splices, lifting and dropping sequencer content) over M-VAVE's own sealed engine. Its new engines run only in a browser preview. Inactive since October | GitHub only, not in the hub |
| **ECHOFIELD** | [Philip-Bos/echofield-fm1](https://github.com/Philip-Bos/echofield-fm1) | MIT | A granular sampler: a few seconds of sound become clouds and tape loops; delay, reverb, tape | Seconds of audio in RAM |
| **Tekstuur** | [barnierg76/tekstuur-fm1](https://github.com/barnierg76/tekstuur-fm1) | MPL-2.0 | Four layers play recorded sources as drifting loops, grains, time-stretch or strings | Drifting loops, as our decks are |
| **AMB-1** | [charlesvestal/fm1-amb](https://github.com/charlesvestal/fm1-amb) | MPL-2.0 | Generative, after *Music for Airports*: bells on tape loops of unequal length | The same root as our four decks (§2), but generated rather than recorded |

### Tape character and tape tricks

| Firmware | Repo | Licence | Tape features |
| --- | --- | --- | --- |
| DAYV-X | [halfman73/dayv-x](https://github.com/halfman73/dayv-x) | GPL-3.0 | AGE: a tape stage with wow, flutter and hiss on the whole mix |
| hawk-chua | [Plieuw/hawk-chua](https://github.com/Plieuw/hawk-chua) | GPL-3.0 | A four-track tape recorder beside its synth |
| CHOPPAH | [profikid/fm1-break-choppah](https://github.com/profikid/fm1-break-choppah) | MPL-2.0 | Tape stop and reverse on pads |
| PT/FM | [hitosu/ptfm](https://github.com/hitosu/ptfm) | GPL-3.0 | A loop station and two DJ decks inside a tracker |
| Beiwagen | [DPangerl/beiwagen](https://github.com/DPangerl/beiwagen) | GPL-3.0 | A USB sidecar for the OP-1 field: streams its four tape tracks to the FM-1 |
| ANDROMEDA | [drophlex/ANDROMEDAFM1](https://github.com/drophlex/ANDROMEDAFM1) | GPL-3.0 | A three-head "SPACE TAPE" echo with spring |
| Bass Something 2 | [imijes/bass-something-2](https://github.com/imijes/bass-something-2) | MPL-2.0 | An RE-201-style tape echo and spring reverb |
| ORBIT, GR!MM, Faded Signal, Loom, many more | (the hub) | mostly GPL-3.0 | Tape echoes, tape stop, tape colour on the mix, four-track tape screens |

Tape echoes and tape colour are common on the FM-1. A tape machine whose loops outlast its RAM is not.
