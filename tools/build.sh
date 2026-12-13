#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-only
# Build flutter's firmware: app/build/FLUTTER.fwsc (and FLUTTER.bin, loader/ota.bin, firmware.json).
#   tools/build.sh [--release X.Y]          (any of fm1-base's tools/build.py options; a release is a beta: X.Y-beta)
# Needs Linux x86-64 (WSL on Windows), Python 3 with Pillow, JieLi's toolchain and three files of the AC79 SDK:
#   JIELI_TOOLCHAIN   default ~/.jieli/toolchain        (platform/fm1-base/tools/get_toolchain.sh installs it)
#   AC79_SDK          default ~/fw-AC79_AIoT_SDK        (AC79NN_SDK_V1.2.1; only cpu/wl82/tools/{uboot.boot,
#                                                        cfg_tool.bin,cfg/eq_cfg_hw.bin}; build.py checks their hashes)
#   PYTHON            default python3, or the first of ~/.felucca-venv, ~/.venvs/murmur that has Pillow
# No tapes are built in: they come from a stick's library. A developer's build has loops in the firmware if
# local/dev_loops.h is there (tools/make_loops.py, your own audio, not in git). The platform (fm1-base + felucca-bsp
# at pinned commits, with patches/) is fetched first if it is missing.
# After murmur's tools/build.sh.
set -e
cd "$(dirname "$0")/.."
[ -f platform/fm1-base/.pinned ] || sh tools/fetch_platform.sh
export JIELI_TOOLCHAIN="${JIELI_TOOLCHAIN:-$HOME/.jieli/toolchain}"
export AC79_SDK="${AC79_SDK:-$HOME/fw-AC79_AIoT_SDK}"
if [ -z "$PYTHON" ]; then
    PYTHON=python3
    for p in "$HOME/.felucca-venv/bin/python" "$HOME/.venvs/murmur/bin/python"; do
        if ! python3 -c "import PIL" 2>/dev/null && [ -x "$p" ] && "$p" -c "import PIL" 2>/dev/null; then
            PYTHON="$p"
            break
        fi
    done
fi
if [ -f local/dev_loops.h ]; then echo "build: a developer's build, with the loops of local/dev_loops.h built in"; fi
# every release a beta for now (docs/DESIGN.md D7): --release X.Y builds X.Y-beta (flutter-X.Y-beta.fwsc, its version
# X.Y-BETA); -beta2 and so on are kept, and another suffix refused
prev=
for a in "$@"; do
    shift
    v=
    case "$prev" in --release) v=$a ;; esac
    case "$a" in --release=*) v=${a#--release=} ;; esac
    if [ -n "$v" ]; then
        case "$v" in
            *-beta*) ;;
            *-*) echo "build: --release $v: releases are betas for now (docs/DESIGN.md D7): X.Y-beta" >&2; exit 1 ;;
            *) a="$a-beta"; echo "build: a beta release: $v-beta" ;;
        esac
    fi
    set -- "$@" "$a"
    prev=$a
done
exec "$PYTHON" platform/fm1-base/tools/build.py app "$@"
