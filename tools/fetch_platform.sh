#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-only
# Fetch the platform flutter builds on, at pinned commits, into platform/ (git-ignored):
#   platform/fm1-base        charlesvestal/fm1-base  (MPL-2.0)
#   platform/fm1-base/bsp    hugelton/felucca-bsp    (MPL-2.0), the commit fm1-base itself pins
# then apply our patches (patches/*/*.patch) to them. Re-running starts from clean copies.
# After murmur's tools/fetch_platform.sh. See docs/SOURCES.md for licences and provenance.
set -e
cd "$(dirname "$0")/.."
FM1_BASE_REPO=charlesvestal/fm1-base
FM1_BASE_SHA=4ac1a169be2d95da77b4b82c9fddfcf78f64ac68
BSP_REPO=hugelton/felucca-bsp
BSP_SHA=90fca9db7c30a8c012bed75b9ba5d6451d8c07fb

fetch() {   # REPO SHA DEST
    mkdir -p "$3"
    find "$3" -mindepth 1 -delete 2>/dev/null || true   # emptied, not removed: an editor or shell may hold it open
    curl -fsSL "https://codeload.github.com/$1/tar.gz/$2" | tar -xz -C "$3" --strip-components=1
    echo "$1@$2" > "$3/.pinned"
}

fetch "$FM1_BASE_REPO" "$FM1_BASE_SHA" platform/fm1-base
fetch "$BSP_REPO" "$BSP_SHA" platform/fm1-base/bsp

for p in patches/bsp/*.patch; do
    [ -e "$p" ] || continue
    echo "patch (bsp): $p"
    patch -d platform/fm1-base/bsp -p1 --forward --no-backup-if-mismatch < "$p"
done
for p in patches/fm1-base/*.patch; do
    [ -e "$p" ] || continue
    echo "patch (fm1-base): $p"
    patch -d platform/fm1-base -p1 --forward --no-backup-if-mismatch < "$p"
done
echo "platform ready: $(cat platform/fm1-base/.pinned), $(cat platform/fm1-base/bsp/.pinned)"
