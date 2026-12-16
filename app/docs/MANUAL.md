# flutter

flutter is an experimental tape machine for the M-VAVE FM-1. It has four tape decks, and each one plays a loop at
its own speed and length, so the loops drift against each other. The loops are WAV files on a USB stick, and every
deck has a motor you can slow, stop, push and reverse, plus tape character (wow, flutter, age, saturation and
damage) and sends to a tape echo, a reverb, a chorus and a flanger.

flutter is a beta. It changes from build to build, and some of what it's for (recording onto the loops, sound on
sound) isn't built yet. The boot screen says BETA.

![The boot screen: FLUTTER in orange over an outlined cassette, BETA under it](img/screen-boot.png "The boot screen")

---

## Contents

1. Install
2. What you need
3. Getting started
4. The screen
5. The library
6. Playing the tapes
7. The pages
8. The keys
9. The settings
10. MIDI
11. What flutter writes on the stick
12. Troubleshooting

---

## 1. Install

To install flutter from a browser, use Chrome or Edge. Connect the FM-1 by USB, open the install page on flutter's
site and press Install. Allow MIDI when the browser asks. Don't unplug the cable while it writes.

To install from a terminal, use fm1-base's installer: `python3 tools/fm1_install.py flutter-VERSION.fwsc`. It
needs Python with `mido` and `python-rtmidi`.

The FM-1 always starts with its USB port facing a computer, even if you switched it to a stick before. So you can
always reach it to update it: switch it off and on, and connect it.

To go back to M-VAVE's own firmware, use the last section of the install page. For an FM-1 that doesn't start, see
Troubleshooting.

### Try it in your browser

The site's [emulator](https://substatica.github.io/flutter-fm1/emu/) is this same firmware running in a web page, with
a USB stick of demo loops in it, so you can try everything here without an FM-1. Press **Switch on**, then **Set USB
PORT to STICK**, then PLAY. Drop your own WAVs on the page to put them on its stick, and download the dubs you make.
The stick is kept in your browser: nothing is uploaded. In Chrome, Edge and Firefox, **MIDI ports** plays it from a
MIDI controller.

---

## 2. What you need

You need three things: a USB stick, a way to power it, and your loops on it as WAV files.

### A USB stick

Any USB stick (thumb drive) formatted FAT32 or exFAT, as sticks come. NTFS and a Mac's own formats (APFS, Mac OS
Extended) don't work: format the stick FAT32 or exFAT on a computer first. You can buy one from
[Amazon](https://referrals.substatica.com/?sku=usb-thumb-drive) or
[AliExpress](https://referrals.substatica.com/?sku=ali-express-usb-thumb-drive).

An external hard drive or SSD should work in place of a stick, if it's formatted FAT32 or exFAT and is no bigger than
2 TB, but none has been tried on an FM-1 yet. It needs more power than a stick, so use a powered hub, or a drive with
a supply of its own.

### Power for the stick

**The FM-1 doesn't power its USB port**, so a stick plugged straight into it gets no power and isn't found. Connect it
through one of these:

- **A USB-C OTG charge splitter cable**, a Y cable with a charging input. You can buy one from
  [Amazon](https://referrals.substatica.com/?sku=usb-charge-splitter) or
  [AliExpress](https://referrals.substatica.com/?sku=ali-express-usb-charge-splitter). Plug its USB-C plug into the
  FM-1, the stick into its USB socket, and a USB charger into its charging input.
- **A USB hub with its own power supply.** Plug in the hub's supply, the stick into the hub, and the hub into the FM-1.
  Not every hub works: some power only their own ports, and the FM-1 doesn't find those. Use one hub, not one behind
  another.

The links to Amazon and AliExpress are referral links: buying through them supports flutter. You don't need a stick,
a cable or a hub to install flutter or update it: for that, connect the FM-1 straight to the computer.

### Your loops

Put your loops on the stick as WAV files, at its top or in folders.

- They can be 16-bit or 24-bit PCM, mono or stereo, at any rate from 8 kHz to 192 kHz. A stereo file plays in mono.
- MP3 files don't play, and neither does MP3 inside a WAV file, which some sample packs use. Convert those to 16-bit
  PCM WAV first. If you pick one, the library tells you what's wrong with it.
- A loop point saved in the WAV (a `smpl` chunk, which samplers and loop editors write) is used: the tape starts on it.
- A file plays for up to about 100 minutes at 44.1 kHz. Past that, only its start is used.

---

## 3. Getting started

At power-on, FLUTTER and a turning cassette show for a couple of seconds. Touch any control to skip them. Then you
see four empty decks, each saying NO TAPE.

![Four empty cassettes, each saying NO TAPE, with TAPE -, LEVEL 80, SPEED 1.00 and WOBBLE 0 under them](img/screen-empty.png "Four empty decks")

1. Plug the stick in through the charge splitter cable, its charger connected, or the powered hub.
2. Press **GLO** for the settings. Turn **SELECT** down to USB PORT, and turn **K1** to STICK. Once the stick is
   found, the row says "SAVE opens the library". Press GLO again to go back to the decks.
3. Press **SAVE** to open the library. Turn **SELECT** to a WAV and press **REC** to put it on the rack. Do this
   for a few. The first four also go onto the four decks, one each. Press SAVE again to go back.
4. Press **PLAY** to play the selected deck. Turn **SELECT** to the next deck, and press PLAY again.
5. To put another tape from the rack on the selected deck, turn **K1** (TAPE, the first dial on HOME).

Next time, only steps 1 and 2 are needed: the stick keeps your session, and everything comes back as you left it,
paused (see The session, in part 5).

![The settings page with USB PORT set to STICK, and "SAVE opens the library" beside it](img/screen-usb.png "USB PORT on STICK")

---

## 4. The screen

![Four decks playing: PAD selected in orange at x1.00, BELLS at x0.80, BEAT 90 at x1.00, DRONE reversed at x0.50; under them TAPE 3/7, LEVEL 80, SPEED 1.00, WOBBLE 24](img/screen-playing.png "Four decks playing, HOME's dials under them")

| Part | What it shows |
| --- | --- |
| Top line | The selected deck (TAPE 1), or for a moment what you just did. When a page has more than one set of dials, the set's name in orange follows, and while the decks are locked, LOCK and the transport's speed. On the right are the four pages, HOME, TAPE, FX and EDIT, with the one shown in orange. A red mark there means a deck has dropped out since the start. |
| Cassettes | The four decks, 1 and 2 on top, 3 and 4 below. Each shows its tape's name, the tape winding from one spool to the other as the loop plays, and the hubs turning. The selected deck is orange. A shell edged in red has just dropped out (the stick was too slow for a moment). |
| Under each cassette | Which way it's going (an arrow), or a pause sign. Then its speed and where it is in the loop. CUED means a change of tape is waiting for the loop to come round. MUTE in red means it's muted. |
| Dials | The four dials of the page shown, for the selected deck: K1 to K4 under them, left to right. Ticks on the right show which set of the page you're on. |

---

## 5. The library

**SAVE** opens the library, in place of the decks. It starts at the top of the stick, and lists its folders and then
its WAVs, by name. A WAV on the rack shows its place there on the right (RACK 3). Other sound files (MP3, AIFF, FLAC
and so on) are listed dimmed, so you can see they're there, but they don't play.

![The library at the top of the stick: DRUMS/, FIELD/, SESSIONS/, then BELLS, DRONE, PAD and PULSE on the rack as RACK 1 to 4, PAD chosen, and VINYL; at the foot REC: ON/OFF  HOLD REC: DUB  RACK 6/64](img/screen-library.png "The library")

| Control | What it does |
| --- | --- |
| SELECT | Picks a row. |
| REC | Opens a folder, or goes up on "..". On a WAV, puts it on the rack, or takes it off if it's on. If a deck is empty, the WAV goes onto it too (below). It acts when you let go. |
| REC, held | Held for half a second on a WAV, makes a dub of it (below). |
| OCT− | Goes up a folder. |
| PLAY | Plays the WAV, so you can hear it first (below). PLAY again stops. |
| SAVE | Goes back to the decks. So do GLO and the page buttons. |

PRESET, K1 (the selected deck's tape, as HOME's TAPE dial), SHIFT + PLAY and the keys keep working while the
library shows, so you can change what's playing from here.

### Hearing a WAV first

Press **PLAY** on a WAV to hear it. It plays from its start and goes round again at its end, at the level of a deck
at LEVEL 80, with no tape character or effects. The decks play on. Its row says PLAYING, and PLAY is lit.

![The library with PAD's row saying PLAYING, and PLAY: STOP at the foot](img/screen-preview.png "Hearing a WAV")

While PLAY is lit, turn SELECT and the WAV you stop on plays next, after about a third of a second. A folder is
silent, and a file that can't play says why. Press PLAY again, or leave the library, to stop. With four decks
playing, a slow stick may make the preview skip: the decks come first.

### The rack

The rack is the list of tapes the decks can play: up to 64, in the order you chose them. Each deck takes any tape on
it, and two decks can play the same tape. The rack is empty on a new stick. After that it comes back each time the
stick goes in (see The session, below).

A WAV you put on the rack also goes onto the first empty deck, if there is one, paused. So with all four decks
empty, the first four WAVs you choose fill decks 1 to 4, and the rest only go on the rack. The top line says where
it went (RACK 5, TAPE 2). A dub you make does the same.

You can't take a tape off while a deck plays it: the library says TAPE 2 PLAYS IT. Pause that deck first. Taking
off a paused deck's tape empties the deck. If you pull the stick out, the rack empties and the decks stop.

If a file can't go on the rack, the library says so in its last three rows: what it didn't do and to which file,
then why (in red), then what to do about it. Turning SELECT clears the message.

![The library with VINYL chosen, and under it: NOT ADDED: VINYL, then MP3 INSIDE THE WAV in red, then CONVERT IT TO A PCM WAV](img/screen-refused.png "A WAV the library can't play")

| Why | What it means |
| --- | --- |
| MP3 INSIDE THE WAV | The file is named `.wav`, but it holds MP3, as some sample packs do. Convert it to a 16 or 24-bit PCM WAV. |
| MP3, NOT A WAV | An MP3, AIFF, FLAC or other sound file that isn't a WAV. Convert it to a PCM WAV. |
| 32-BIT FLOAT | Save it as 16 or 24-bit PCM. 8-BIT and 32-BIT are the same: 16 and 24-bit play. |
| COMPRESSED (ADPCM), NOT PCM | Convert it to a PCM WAV. |
| NOT A WAV INSIDE | It's named `.wav`, but it isn't one, or its header is broken. Save it again as a WAV. |
| NO SAMPLES IN IT | The file is empty after its header: it may have been cut short while it was copied. |
| OVER 2 CHANNELS, UNDER 8 KHZ, OVER 192 KHZ | Save it as mono or stereo, at 8 kHz to 192 kHz. |
| IN TOO MANY PIECES | The file is scattered across the stick. Make a dub of it (hold REC; the dub plays), or copy it off the stick and back. |
| THE RACK IS FULL | 64 tapes are on it. Take one off first. |
| NO ROOM FOR ITS MAP | The rack keeps a map of where each file lies on the stick, and those maps are full. Take a tape off. |
| ITS PATH TOO LONG | Its folders go too deep. Move it up a folder or two. |
| OVER 4 GB | Only an exFAT stick can hold a file this big. Cut it into shorter files. |

### Make dub

A dub is a copy of a WAV made on the stick, in flutter's own tape format: mono, 16-bit, at a tape speed you choose.
Dubs go in a folder called `TAPES` at the top of the stick, made with the first dub. Your WAV is only read, never
changed.

1. In the library, turn SELECT to a WAV and hold **REC** for half a second. The last two rows ask for the speed.
2. Turn **SELECT** to choose it. The row shows the speed, the dub's sample rate and its size.
   - **15 IPS** keeps the WAV's own rate.
   - **7.5 IPS** halves it, so the dub is half the size and duller.
   - **3.75 IPS** quarters it.
3. Press **REC** to make it, or **OCT−** not to.

![The library asking: DUB OF PAD, and < 7.5 IPS 22050 HZ 361 KB > with SELECT: SPEED  REC: MAKE  OCT-: NO at the foot](img/screen-dub.png "Make dub asking for the speed")

The dub is made while you play. Its WAV's row and the foot show how far it is. To stop it, hold REC twice; the
part made is deleted. When it's done, the top line says DUB MADE and its place on the rack, as the dub goes straight
on the rack.

![The library while a dub is made: PAD's row says DUB 31%, and the foot MAKING A DUB 13%  HOLD REC: STOP](img/screen-dub-making.png "A dub being made")

A dub is named after its WAV and speed: "Pad.wav" at 7.5 ips makes "Pad 7.5 ips.wav", and " 2" is added if that
name is taken. It keeps the WAV's loop points (from the WAV's `smpl` chunk, or the start and end you set in EDIT if
the WAV is on the rack).

![The TAPES folder: PAD 7.5 IPS, RACK 7](img/screen-tapes.png "Your dubs, in TAPES")

Make a dub when:

- The library says IN TOO MANY PIECES. The dub is made in one piece and plays.
- You want a tape at a slower speed: duller, smaller, and easier on the stick when four decks play at once.

Speeds that would go below 8 kHz aren't offered: a 22.05 kHz WAV can be dubbed at 15 or 7.5 ips, but not 3.75. A
48 kHz WAV gives dubs at 48, 24 and 12 kHz. Making the dub needs room on the stick in one piece. If the stick is
nearly full, finding that room can take a few seconds, and the decks may drop out meanwhile.

### The session

flutter keeps your session on the stick by itself: the rack, which tape is on which deck, where each loop starts and
ends, every deck's settings, speed and mute, the effects, and the lock. There's nothing to press. It's saved about
two seconds after the last change, while the decks play on, and at once when you turn USB PORT back to COMPUTER.

When the stick goes in again and USB PORT is on STICK, the top line says SESSION BACK and how many tapes. The decks
are paused, so press PLAY when you're ready. Each stick keeps its own session, so you can have one a stick.

If a WAV has been moved, renamed or deleted since, the top line says so (1 WAV NOT FOUND, and its name). Its deck is
empty and the rest comes back. If you put the file back where it was before you change anything, it's there the next
time.

To start afresh each time, turn RESUME SESSION off in the settings. To clear the decks and settings but keep the
rack, use SHIFT + SAVE (part 7).

---

## 6. Playing the tapes

One deck is selected (orange), and these controls are its:

| Control | What it does |
| --- | --- |
| SELECT | Selects a deck: 1, 2, 3, 4. On the settings page and in the library, it picks a row instead. |
| PLAY | Plays or pauses the deck. The motor takes half a second to get up to speed or to stop, and the tape stays where it is. The PLAY light is green while the selected deck plays. |
| PRESET | The deck's speed, from ×0 to ×2 in steps of 0.05. Turn on through zero and it plays backwards, down to ×−2. |
| K1 to K4 | The dials of the page shown (below). |
| ALGO | Scrolls the page to its next set of four dials. |

Each tape keeps its own loop start and end (EDIT), so changing back to a tape finds them as you left them.

**Hold SHIFT** and the controls act on all four decks, and every cassette turns orange. PLAY plays every deck that
has a tape if none is playing, or pauses them all. PRESET and the dials move every deck's setting by the same step,
so differences between the decks are kept. The decks' own keys aren't affected by SHIFT.

![SHIFT held: every cassette orange, and the top line says SHIFT: ALL TAPES](img/screen-shift.png "SHIFT held")

### SEQ: lock and rewind all

**Press SEQ** to lock the decks together, as if they were the reels of one tape machine. The SEQ light stays on, and
the top line says LOCK and the transport's speed, which starts at ×1.00.

- Each deck keeps the speed it had as a share of the transport's. PRESET and the SPEED dial now set the transport's
  speed, so a deck at ×0.50 always runs at half the speed of one at ×1.00. Turn on through zero and they all play
  backwards. The transport stops speeding up when its fastest deck reaches ×2.
- The decks also keep their places against each other. Wow, flutter and snags still wander, and the lock pulls each
  deck back into place within a fraction of a second.
- PLAY, for any deck or with SHIFT, plays or pauses all the decks together. A deck that was paused when you locked
  starts with the rest.
- DRAG, PUSH and REVERSE act on the transport, so every deck slows, speeds up or turns round together.
- MUTE, the levels, the sends, the character, THROW and DAMAGE stay each deck's own.
- A new tape on a locked deck (TAPE) starts as far into its loop as the old one was. With CHANGE TAPE at AT LOOP,
  it starts at its loop's start as the old one comes round, as it does unlocked.
- Moving a deck's START or END moves that deck alone, and the lock holds it from where it lands.

Press SEQ again to unlock. Each deck plays on at the speed it had, on its own again. To change one deck's speed
against the others, unlock, change it, and lock again.

**Hold SEQ** for half a second to rewind all. Every deck goes back to its loop's start (or its end, if it plays
backwards), all at the same moment, with the splice's short fade. Rewind all works locked or unlocked.

![Locked: LOCK X1.10 on the top line, and every deck's speed its share of it](img/screen-lock.png "SEQ: the decks locked")

---

## 7. The pages

A button brings up a page of dials under the decks, four at a time, for the selected deck. The page's button is lit,
and the other pages' glow dim. A page with more than one set has ticks on the right; **ALGO** scrolls through the
sets, and each page remembers its set.

| Button | Page | Dials |
| --- | --- | --- |
| HOME | HOME | TAPE: the deck's tape. Turn through the rack, and the name shows on the cassette and the top line, its place on the dial (3/7). The tape changes once the knob rests for about a third of a second, so you can turn past tapes without hearing them, and the deck plays on at its own speed and settings. Before the rack's first tape is EMPTY: rest there and the deck's tape comes off (fading out if it plays). Then LEVEL, SPEED (the same as PRESET) and WOBBLE (wow and flutter together, from the tape's own up to seasick). |
| ENV | TAPE | CHARACTER: WOW, FLUTTER, AGE (dulling, as an old tape) and SAT (saturation). Then DAMAGE: dropouts and motor snags. |
| FX | FX | SENDS: how much of the deck goes to the ECHO, VERB, CHORUS and FLANGER. VERB is 20 at first and the rest 0. Then FILTER (turn left from OFF for a low-pass, right for a high-pass), then the effects' own: ECHO (TIME, FDBK, TONE, WOBBLE), REVERB (SIZE, DAMP), CHORUS (RATE, DEPTH), FLANGER (RATE, DEPTH, FDBK). There's one of each effect, so their own dials are the same for every deck. |
| EDIT | EDIT | START, END and PAN, with the tape's waveform in place of the cassettes (below). |
| SEL | SOLO | TAPE 1 to TAPE 4: each deck ON, or MUTE. Turn right to hear it, left to mute it (below). |

![The TAPE page: CHARACTER, with WOW, FLUTTER, AGE and SAT under the cassettes](img/screen-tape.png "TAPE: the tape's character")

![The FX page: SENDS, with ECHO 40 and VERB 30](img/screen-fx.png "FX: the sends")

**SHIFT + FX** resets the selected deck's sends and FILTER to how they were at first. The top line asks first
(RESET TAPE 2 FX?): press SHIFT + FX again within 3 seconds to reset them. Any other button, or the wait, leaves
them as they are. The effects' own dials, which every deck shares, aren't reset.

**SHIFT + SAVE** clears everything for a clean start. Every deck's tape comes off (fading out if it plays) and
every deck stops. The lock goes off, and so does every mute and solo. Every deck's own settings go back to how they
started: level, pan, character, damage, wobble, sends and FILTER, and the speed to ×1.00 forward. The shared ECHO,
REVERB, CHORUS and FLANGER dials go back too. It asks first (CLEAR EVERYTHING?): press SHIFT + SAVE again within 3
seconds. The tapes stay on the rack, ready for the TAPE dial.

The flanger is deepest with its send at full. The echo is a tape echo, so turning its TIME bends the pitch of what's
in it, as a real one does.

### EDIT: the loop

EDIT shows the selected deck's tape as a waveform: the whole tape, with the loop's start and end as orange lines,
the tape outside them faded, and the head as a white line. The top right gives the loop's length and the tape's.

![EDIT: PAD's waveform, START at 1.00 s and END at 7.00 s marked, LOOP 6.00 OF 8.00 S](img/screen-edit.png "EDIT: the loop on the whole tape")

- **START** and **END** are seconds into the tape, to hundredths. A click moves them 10 ms, and a fast turn moves
  them further. The loop is never shorter than 50 ms.
- Moving START sends the tape there, so you hear the new start at once. Moving END before the head sends it round to
  the start.
- While you turn START or END, and for two seconds after, the waveform zooms in to about a second around it, so you
  can place it on a beat.
- **SHIFT** moves every deck's start or end together.

### SOLO

**Press SEL** for the SOLO page: its four dials are the four decks, ON or MUTE, whichever deck is selected. A muted
deck goes silent, its sends too, but its motor runs on, so it comes back in time. It says MUTE under its cassette.

**Hold SEL** for half a second to solo the selected deck: it plays and every other deck is muted. If it's already
the only one on, holding SEL turns every deck back on. Mutes made by a deck's MUTE live button are the same
mutes, so either way works.

![The SOLO page: TAPE 1, 2 and 4 ON, TAPE 3 MUTE, and MUTE under the third cassette](img/screen-solo.png "SOLO: tape 3 muted")
- **PAN** places the deck from left to right.

![EDIT zoomed in round END at 6.80 s: ZOOM 6.42 TO 7.56 S](img/screen-zoom.png "EDIT zoomed in while END turns")

---

## 8. The keys

The lowest and the highest keys, **F3 and G5, are both SHIFT**, so either hand has one. In between, each deck has
five keys in a row: a live button, a select key, a live button, a select key, a live button. A select key selects
its deck, as SELECT does.

The groups run, from left to right, decks 1, 3, 2 and 4. So each half of the keyboard is a column of the screen, top
deck first, and the top decks' live buttons are black keys while the bottom decks' are white.

| Deck | Live button 1 | Select | Live button 2 | Select | Live button 3 |
| --- | --- | --- | --- | --- | --- |
| 1 | F♯3 | G3 | G♯3 | A3 | A♯3 |
| 3 | C4 | C♯4 | D4 | D♯4 | E4 |
| 2 | F♯4 | G4 | G♯4 | A4 | A♯4 |
| 4 | C5 | C♯5 | D5 | D♯5 | E5 |

B3, F4, B4, F5 and F♯5 aren't used yet.

### Live buttons

What the three live buttons do is set on the settings page, the same for every deck. At first they're PLAY, DRAG
and MUTE. Two can do the same thing, and two held at once both act.

| Action | What it does |
| --- | --- |
| PLAY | Plays or pauses the deck. There's no stop-and-go-back-to-the-start: it's a tape machine. |
| MUTE | Silences the deck, and its sends to the effects, while the tape runs on. Press again to bring it back. |
| DRAG | Held: slows the tape like a finger on the reel. A touch dips the pitch, a long hold drags it to a halt; let go and it comes back up to speed. |
| PUSH | Held: speeds the tape up, toward twice its speed. |
| REVERSE | Turns the tape round at the same speed, the motor gliding through zero. Press again to turn it back. |
| THROW | Held: sends all of the deck into the echo, for a dub throw. |
| DAMAGE | Held: all the dropouts and snags the tape can take. |

Every deck's live buttons glow at half brightness, and the selected deck's are fully lit. The ones engaged (playing,
muted, reversed, held) flash.

---

## 9. The settings

**GLO** opens the settings in place of the decks. Turn **SELECT** to a setting and turn **K1** to change it (K2 to
K4 work too). GLO again, or a page button, goes back and saves them, so they come back the next time the FM-1
starts. The decks keep playing meanwhile.

![The settings page: LIVE BUTTON 1 PLAY, LIVE BUTTON 2 DRAG, LIVE BUTTON 3 MUTE, DRAG AND PUSH 2.0 s, MOTOR 0.5 s](img/screen-settings.png "The settings")

| Setting | What it does | At first |
| --- | --- | --- |
| LIVE BUTTON 1, 2, 3 | What each deck's live buttons do: PLAY, MUTE, DRAG, PUSH, REVERSE, THROW or DAMAGE. | PLAY, DRAG, MUTE |
| DRAG AND PUSH | How long DRAG takes to bring a tape at ×1 to a stop, from 0.5 to 8.0 s. PUSH speeds up at the same rate. | 2.0 s |
| MOTOR | How long the motor takes to change speed by ×1, when you play, pause or turn PRESET: from 0 (at once) to 3.0 s. | 0.5 s |
| SPEED STEP | How far PRESET and SPEED move a click: 0.01, 0.02, 0.05 or 0.10. | 0.05 |
| WAV LOOPS | ON: a tape starts on its WAV's own loop points, if it has them. OFF: on the whole tape. It takes effect as a WAV goes on the rack. | ON |
| CHANGE TAPE | AT ONCE: the TAPE dial changes the tape as the knob rests. AT LOOP: a playing deck finishes its loop first, showing CUED until it comes round; turning back to the tape playing calls the change off. | AT ONCE |
| ACCENT | The highlight colour: orange, amber, red, pink, violet, blue, cyan or green. | Orange |
| USB PORT | COMPUTER, STICK or STICK + TEST (below). It's never saved: the FM-1 always starts on COMPUTER. | COMPUTER |
| RESUME SESSION | ON: the stick keeps your session, and it comes back when the stick goes in. OFF: nothing is kept, and the rack starts empty. A session already on the stick stays there. | ON |
| MIDI IN | What flutter takes from MIDI (part 10). EVERYTHING; START AND STOP: only Start, Stop and Continue; OFF: nothing. | EVERYTHING |
| MIDI CHANNELS | The five MIDI channels it listens to: one for each deck, then one for what they share. | 1 TO 5 |
| MIDI MONITOR | Shows the last MIDI message that came in. There's nothing to change. | |

### USB PORT

The FM-1 has one USB port, and this says what's on it.

- **COMPUTER**: a computer, for updates, USB audio and MIDI, and flutter's log.
- **STICK**: the port looks for a USB stick. Once the stick is found, your session on it comes back, or the rack is
  empty until you choose WAVs in the library. The row's right side says what's happening: looking for a stick, "SAVE opens the library",
  how many tapes are on the rack, or what went wrong.
- **STICK + TEST**: first measures the stick's speed and shows it (R 612 W 405 KB/S, its reads and writes). It
  writes a scratch file, reads it back and deletes it. The rack is empty while it runs, and then your session comes
  back, paused.

While the port is on a stick, a computer can't see the FM-1. Turn the row back to COMPUTER, or switch the FM-1 off
and on.

---

## 10. MIDI

Another machine can start and stop the decks, and set most of what the dials do. Connect its MIDI output to the
FM-1's **MIDI IN** jack with a TRS MIDI cable. The jack works while the USB stick is in. MIDI from a computer on the
USB port does the same, but only while there's no stick on that port. The FM-1 has no MIDI output jack, so it always
follows.

The settings have three rows for it, after RESUME SESSION: MIDI IN, MIDI CHANNELS and MIDI MONITOR.

![The settings page: MIDI IN EVERYTHING, MIDI CHANNELS 1 TO 5, MIDI MONITOR CC 74 = 64 from channel 1](img/screen-midi.png "The MIDI settings")

MIDI MONITOR shows the last message that came in, and its channel. If it says NOTHING YET after you press play on the
other machine, nothing is arriving: check the cable and that the machine sends MIDI. Some TRS MIDI cables and
adapters are wired the other way round (type A and type B), so try another one.

### Start and stop

These work with any sequencer or drum machine that sends its transport. They have no channel.

| Message | What it does |
| --- | --- |
| Start | Every deck plays from its loop's start. |
| Stop | Every deck pauses where it is. |
| Continue | Every deck plays on from where it is. |

They act at once, whatever MOTOR is set to, so the loops start in time with the other machine. The tempo isn't
followed yet: a loop keeps its own length, so match it to the other machine's bars with SPEED, START and END.

### Channels

Each deck has its own MIDI channel, and a fifth is for what the decks share. At first decks 1 to 4 are on channels 1
to 4 and the shared one is 5. MIDI CHANNELS moves all five together, up to 12 to 16.

### A deck's channel

| Message | What it sets |
| --- | --- |
| Program change 1 to 64 | The deck's tape, by its place on the rack. CHANGE TAPE in the settings applies. |
| Program change 128 | Takes the deck's tape off (EMPTY). |
| Pitch bend | Bends the speed up to two semitones either way. It isn't kept as the deck's speed. |
| CC 1 (mod wheel) | WOBBLE |
| CC 7 | LEVEL |
| CC 10 | PAN, 64 in the centre |
| CC 20 | SPEED: 0 is stopped, 64 is ×1.00, 127 is ×2.00. The direction stays as it is. |
| CC 21 | Direction: 64 and up plays backwards, below 64 forwards |
| CC 22, CC 23 | The loop's START and END, along the whole tape. Send both together to move the loop. |
| CC 24, 25, 26, 27, 28 | WOW, FLUTTER, AGE, SAT, DAMAGE |
| CC 74 | FILTER: 64 is OFF, lower a low-pass, higher a high-pass |
| CC 80 | 64 and up plays the deck, below 64 pauses it, with MOTOR's glide |
| CC 81 | 64 and up mutes it, below 64 brings it back |
| CC 82 | 64 and up solos it, below 64 turns its solo off |
| CC 83 | 64 and up sends it back to its loop's start |
| CC 91, 93, 94, 95 | The sends: VERB, CHORUS, ECHO, FLANGER |

### The shared channel

| Message | What it sets |
| --- | --- |
| Pitch bend | Bends every deck |
| CC 20, CC 21 | The speed and direction of all the decks together, while they're locked |
| CC 80 | 64 and up plays every deck, below 64 pauses them, with MOTOR's glide |
| CC 81 | 64 and up locks the decks, below 64 unlocks them |
| CC 82 | 64 and up turns every mute and solo off |
| CC 83 | 64 and up rewinds all |
| CC 102, 103, 104, 105 | The echo's TIME, FDBK, TONE, WOBBLE |
| CC 106, CC 107 | The reverb's SIZE, DAMP |
| CC 108, CC 109 | The chorus's RATE, DEPTH |
| CC 110, 111, 112 | The flanger's RATE, DEPTH, FDBK |

- While the decks are locked, CC 20, 21, 80 and 83 and the pitch bend on any deck's channel move every deck, as that
  deck's own buttons would.
- CC 80 to 82 are on or off by value. If your controller's buttons can be set to toggle or momentary, use toggle.
- A message sets the value outright. A dial you turn afterwards goes on from there, and the session keeps it.
- Notes do nothing yet. Clearing everything, dubs, the library and USB PORT can't be reached by MIDI.

---

## 11. What flutter writes on the stick

Your WAVs are never written. flutter reads them where they are and plays them straight from the stick.

flutter writes only:

- **Your dubs**, in `TAPES` (made if it isn't there). A dub is made as `TAPES/DUB.TMP` and named only when it's
  finished, so if the stick is pulled out or the power goes while it's made, `DUB.TMP` is all that's left, and the
  next dub uses it again. You can delete it on a computer.
- **Your session**, in `SESSIONS`: two small text files, `LAST A.TXT` and `LAST B.TXT`, written in turn so that one
  is always whole, even if the stick is pulled out in the middle. They're for flutter only: one that's been edited
  isn't used. Delete them and the stick starts with an empty rack.
- **The speed test's scratch file**, `FLUTTER.TMP` (1 MiB), with STICK + TEST only. It's deleted when the test ends.

Dubs are ordinary WAV files: a computer plays them, and you can copy, rename or delete them there. A dub's name is
your choice afterwards, but keep it in `TAPES`.

---

## 12. Troubleshooting

**The stick isn't found.** The FM-1 doesn't power its port: use a USB-C OTG charge splitter cable with a charger
plugged into it, or a powered hub (part 2 has links). Check that USB PORT is on STICK. Some sticks don't answer at
first, and flutter tries again by itself; if the row still says it's looking, pull the stick out and put it back. If
it says the stick has no FAT file system, it's formatted NTFS or for a Mac: format it FAT32 or exFAT on a computer.

**The library says NO WAVS ON THE STICK.** Put your WAVs on it on a computer, at its top or in folders.

**A WAV isn't on the list.** Only files ending `.wav` are listed (and other sound files, dimmed). Hidden and system
files, and files and folders whose names start with a dot, are left out. A folder lists its first 400 entries.

**The session didn't come back.** Check that RESUME SESSION is ON. If the stick was pulled out within a couple of
seconds of a change, that last change isn't in it. If the top line said SESSION, NOT SAVED, the stick couldn't be
written: it may be full or write-protected.

**No sound.** Turn MASTER up. Check that the deck has a tape (not NO TAPE), that it's playing (an arrow under it,
not a pause sign), that its speed isn't ×0, and that it isn't muted.

**MIDI does nothing.** Look at MIDI MONITOR in the settings while the other machine sends (part 10). NOTHING YET means
nothing arrives: try another TRS cable or adapter, as there are two ways of wiring them. "Not flutter's" means it's on
another channel. If the message shows, check that MIDI IN is on EVERYTHING.

**A cassette's edge flashes red, or the top line has a red mark.** A deck dropped out because the stick was slow
for a moment. A WAV plays as it is on the stick, so a stereo or 24-bit one asks two or three times as much of the
stick as a mono 16-bit one. Dubs are mono 16-bit, and a dub at 7.5 ips asks half as much again. Fewer decks at once
help too. STICK + TEST shows how fast your stick is: four decks of mono 16-bit at 44.1 kHz need about 350 KB/s.

**Reporting a problem.** flutter keeps a log of what happened. With the FM-1 on a computer (USB PORT on COMPUTER),
run `python tools/flutter_log.py` from flutter's source to read it. Switching the FM-1 off loses the log, so read it
first, or type `save` in the log tool, which saves its last part to the FM-1's flash; its `saved` command reads it
back.

**The FM-1 doesn't start after an install.** After two failed starts, it starts in SAFE MODE, with no sound but
with USB working, so the install page can reach it. Install again, or put M-VAVE's firmware back from the same
page. If even safe mode fails twice, the FM-1 drops into the chip's own update mode. For the rescue tools, see
felucca-bsp's `tools/fm1_rescue.sh`.

---

flutter is free software under the GPL-3.0. It's built on fm1-base and felucca-bsp, and its reverb is Mutable
Instruments Clouds' (Emilie Gillet, MIT) as ported in murmur. M-VAVE and FM-1 are trademarks of their owners;
flutter isn't affiliated with M-VAVE.
