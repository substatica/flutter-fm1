# flutter

flutter is an experimental tape machine for the M-VAVE FM-1. Four tape decks play loops from WAV files on a USB
stick, each at its own speed and length, so they drift against each other, as Eno's tape loops did. Each deck has a
motor you can drag, push, stop and reverse, tape character (wow, flutter, age, saturation and damage), and sends to a
tape echo, a reverb, a chorus and a flanger. Choose your WAVs in its library, put any of them on any deck, and make
dubs of them at 15, 7½ or 3¾ ips. A sequencer can start and stop it over MIDI. Your files are only read, never changed. Recording onto the loops comes next.

![Four decks playing: PAD, BELLS, BEAT 90 and DRONE as cassettes at their own speeds, the dials of the HOME page under them](manual/img/screen-playing.png "flutter on the FM-1's screen")

This is version {{VERSION}}, a beta: expect changes and rough edges. You install it at your own risk, and the
installer can put M-VAVE's own firmware back.

## What you need

You need **a USB thumb drive**, formatted FAT32 or exFAT, with your loops on it as WAV files:
[Amazon](https://referrals.substatica.com/?sku=usb-thumb-drive),
[AliExpress](https://referrals.substatica.com/?sku=ali-express-usb-thumb-drive).

You also need a way to power it. **The FM-1 doesn't power its USB port**, so a drive plugged straight into it isn't
found. Connect the drive through one of these:

- **A USB-C OTG charge splitter cable**, with a charger plugged into its charging input: [Amazon](https://referrals.substatica.com/?sku=usb-charge-splitter),
  [AliExpress](https://referrals.substatica.com/?sku=ali-express-usb-charge-splitter).
- **A USB hub with its own power supply.** Not every hub works.

The Amazon and AliExpress links are referral links: buying through them supports flutter.

## Get it

- [Try it in your browser](emu/): the same firmware in a web page, with demo loops or your own WAVs. No FM-1 needed.
- [Install](install/) it from Chrome or Edge, with the FM-1 connected by USB.
- The [Manual](manual/) explains how to set it up, the library, the decks, the pages and the keys.
- [Download {{PKG}}](firmware/{{PKG}}) to use the command-line installer: `python3 tools/fm1_install.py {{PKG}}`.
- The [Source](https://github.com/substatica/flutter-fm1) is under GPL-3.0. It's built on fm1-base and felucca-bsp,
  which come from Felucca by Leo Kuroshita, Hügelton Instruments, and its reverb is Mutable Instruments Clouds'
  (Emilie Gillet, MIT) as ported in murmur.

M-VAVE and FM-1 are trademarks of their owners. flutter is not affiliated with M-VAVE.
