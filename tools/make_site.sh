#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-only
# Make flutter's site (for GitHub Pages: substatica.github.io/flutter-fm1) from a release build:
#   tools/make_site.sh [--no-emu] X.Y [OUT_DIR [PACKAGE]]   (default OUT_DIR: app/build/site; PACKAGE: the release
#                                           already made, for new words on the site of the same version: no firmware built)
# builds the release (tools/build.sh --release X.Y: flutter-X.Y-beta.fwsc) and the browser emulator of the same source
# (--web: app/build/emu, docs/DESIGN.md §8.3; it needs Emscripten), then runs fm1-base's tools/make_site.py: the front
# page (app/site/landing.md), the web installer (install/, with app/site/install.html's words on it:
# patches/fm1-base/0004-site-install-words.patch), the manual (app/docs/MANUAL.md and its screenshots), the emulator
# (emu/) and the firmware's download. --no-emu: no emulator, as when the source has gone on since PACKAGE was made
# (patches/fm1-base/0003-site-without-emu.patch). Linux x86-64 (WSL on Windows), as tools/build.sh. Nothing is
# published.
set -e
cd "$(dirname "$0")/.."
emu=1
if [ "$1" = --no-emu ]; then emu=0; shift; fi
[ -n "$1" ] || { echo "usage: tools/make_site.sh [--no-emu] X.Y [OUT_DIR [PACKAGE]]" >&2; exit 1; }
v=$1
case "$v" in *-beta*) ;; *) v="$v-beta" ;; esac   # (every release a beta for now: tools/build.sh)
out=${2:-app/build/site}
pkg=${3:-app/build/flutter-$v.fwsc}
[ -n "$3" ] || sh tools/build.sh --release "$1"
if [ $emu = 1 ]; then
    sh tools/build.sh --release "$1" --web
    python3 platform/fm1-base/tools/make_site.py app "$pkg" "$v" "$out"
else
    python3 platform/fm1-base/tools/make_site.py app "$pkg" "$v" "$out" --no-emu
fi
