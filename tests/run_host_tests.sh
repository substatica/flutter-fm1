#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-only
# The firmware's tests in the host simulator (DESIGN.md §8.1), each a script of presses, turns and checks run by
# app/build/host/flutter_host over a stick image made by tests/host/stick_img.c:
#   drive     the USB PORT row, a stick's speed test, pulled out, a stick with no file system (tests/host/drive.txt)
#   library   SAVE's page: masters onto the rack and refused, played off the stick, EDIT's zoom, STICK + TEST
#   rack      the rack filled to 64 from folders, tapes taken off under playing decks, the stick pulled out
#   dub       Make dub at each speed, stopped, the stick pulled out; then the image checked by tests/host/stick_check.c
#             (every dub against its master, no cluster shared or lost, the masters untouched)
# Then the manual's screenshots, with "screens" (a stick of demo loops; app/docs/img).
#
#   sh tests/run_host_tests.sh [--no-build] [SUITE ...]     (all four suites by default)
#   sh tests/run_host_tests.sh [--no-build] screens
#
# Linux or WSL, with the host build's needs (fm1-base's README). The outputs (screens, logs, images) go in
# build/host_tests/SUITE/. A suite passes when every "expect" in it says ok.
set -e
cd "$(dirname "$0")/.."
ROOT=$(pwd)
OUT=build/host_tests
HOST=app/build/host/flutter_host
CC="${CC:-cc}"
BUILD=1
if [ "$1" = "--no-build" ]; then BUILD=0; shift; fi
SUITES="$*"
[ -n "$SUITES" ] || SUITES="drive library rack dub"
mkdir -p $OUT
if [ $BUILD = 1 ]; then
    sh tools/build.sh --host > $OUT/host_build.log 2>&1 || { tail -40 $OUT/host_build.log; exit 1; }
fi
[ -x $HOST ] || { echo "no $HOST: sh tools/build.sh --host"; exit 1; }
FAT="-I platform/fm1-base/lib"
$CC -std=c99 -O1 -w -DFF_USE_MKFS=1 $FAT tests/host/stick_img.c -lm -o $OUT/stick_img
$CC -std=c99 -O2 -w $FAT -I app tests/host/stick_check.c -lm -o $OUT/stick_check

failed=0
run() {   # run SUITE SCRIPT IMAGE [BLANK]: the script with its images put in, its checks counted
    d=$OUT/$1
    rm -rf $d && mkdir -p $d/shots
    sed "s|STICKIMG|$ROOT/$3|; s|BLANKIMG|$ROOT/${4:-none}|" $2 > $d/script.txt
    # (through a pipe: the checks go to stdout a line at a time, the log to stderr a character at a time, and two
    # descriptors on one file under /mnt/c can write over each other)
    { $HOST $d/script.txt $d/shots 2>&1 || true; } | cat > $d/log.txt
    want=$(grep -c '^expect' $d/script.txt || true)
    ok=$(grep -c '^  ok' $d/log.txt || true)
    bad=$(grep -c '^FAIL' $d/log.txt || true)
    if [ "$ok" = "$want" ] && [ "$bad" = 0 ]; then
        echo "$1: $ok of $want checks ok"
    else
        echo "$1: FAILED, $ok of $want checks ok, $bad failed (log: $d/log.txt)"
        grep -E '^FAIL' $d/log.txt | head -20
        failed=1
    fi
}

for s in $SUITES; do
    case $s in
    drive)
        $OUT/stick_img drive $OUT/drive.img > /dev/null
        dd if=/dev/zero of=$OUT/blank.img bs=1M count=8 2> /dev/null
        run drive tests/host/drive.txt $OUT/drive.img $OUT/blank.img ;;
    library)
        $OUT/stick_img masters $OUT/library.img > /dev/null
        run library tests/host/library.txt $OUT/library.img ;;
    rack)
        $OUT/stick_img many $OUT/rack.img > /dev/null
        mkdir -p $OUT/rack
        python3 tests/host/rack_full.py $OUT/rack_full.txt > /dev/null
        run rack $OUT/rack_full.txt $OUT/rack.img ;;
    dub)
        $OUT/stick_img dub $OUT/dub.img > /dev/null
        $OUT/stick_img dub $OUT/dub_fresh.img > /dev/null
        run dub tests/host/dub.txt $OUT/dub.img
        if $OUT/stick_check $OUT/dub.img > $OUT/dub/check.txt && $OUT/stick_check $OUT/dub_fresh.img > $OUT/dub/fresh.txt &&
            grep '^file' $OUT/dub/fresh.txt > $OUT/dub/files0.txt && grep '^file' $OUT/dub/check.txt > $OUT/dub/files1.txt &&
            cmp -s $OUT/dub/files0.txt $OUT/dub/files1.txt; then
            echo "dub: the image after: $(grep -c '^ok' $OUT/dub/check.txt) dubs ok, $(grep '^clusters' $OUT/dub/check.txt)," \
                "$(wc -l < $OUT/dub/files1.txt) files outside /TAPES untouched"
        else
            echo "dub: the image after: FAILED (stick_check's: $OUT/dub/check.txt)"
            grep -E 'BAD' $OUT/dub/check.txt | head -20
            diff $OUT/dub/files0.txt $OUT/dub/files1.txt | head -10
            failed=1
        fi ;;
    screens)
        $OUT/stick_img demo $OUT/demo.img > /dev/null
        run screens tests/host/screens.txt $OUT/demo.img
        python3 tests/host/png_pack.py $OUT/screens/shots/*.png > /dev/null
        mkdir -p app/docs/img
        cp $OUT/screens/shots/*.png app/docs/img/
        echo "screens: $(ls $OUT/screens/shots | wc -l) in app/docs/img" ;;
    *)
        echo "no suite $s (drive, library, rack, dub, screens)"
        exit 2 ;;
    esac
done
exit $failed
