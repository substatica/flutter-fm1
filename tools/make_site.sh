#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-only
# Make flutter's site (for GitHub Pages: substatica.github.io/flutter-fm1) from a release build:
#   tools/make_site.sh X.Y [OUT_DIR [PACKAGE]]   (default OUT_DIR: app/build/site; PACKAGE: the release already made, for
#                                           new words on the site of the same version: nothing is built)
# builds the release (tools/build.sh --release X.Y: flutter-X.Y-beta.fwsc), then fm1-base's tools/make_site.py with
# --no-emu (patches/fm1-base/0003-site-without-emu.patch): the front page (app/site/landing.md), the web installer
# (install/, with app/site/install.html's words on it: patches/fm1-base/0004-site-install-words.patch), the manual (app/docs/MANUAL.md and its screenshots) and the firmware's download, with no browser emulator
# (flutter has none yet: DESIGN §9, M5). Linux x86-64 (WSL on Windows), as tools/build.sh. Nothing is published.
set -e
cd "$(dirname "$0")/.."
[ -n "$1" ] || { echo "usage: tools/make_site.sh X.Y [OUT_DIR [PACKAGE]]" >&2; exit 1; }
v=$1
case "$v" in *-beta*) ;; *) v="$v-beta" ;; esac   # (every release a beta for now: tools/build.sh)
out=${2:-app/build/site}
pkg=${3:-app/build/flutter-$v.fwsc}
[ -n "$3" ] || sh tools/build.sh --release "$1"
python3 platform/fm1-base/tools/make_site.py app "$pkg" "$v" "$out" --no-emu
