#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-only
# The firmware's tests in the host simulator (DESIGN.md §8.1), each a script of presses, turns and checks run by
# app/build/host/flutter_host over a stick image made by tests/host/stick_img.c:
#   drive     the USB PORT row, a stick's speed test, pulled out, a stick with no file system (tests/host/drive.txt)
#   library   SAVE's page: masters onto the rack and refused, played off the stick, EDIT's zoom, STICK + TEST
#   rack      the rack filled to 64 from folders, tapes taken off under playing decks, the stick pulled out
#   dub       Make dub at each speed, stopped, the stick pulled out; then the image checked by tests/host/stick_check.c
#             (every dub against its master, no cluster shared or lost, the masters untouched)
#   sync      SEQ: the lock (three tapes on one transport: PRESET, PLAY, DRAG) and REWIND ALL, held
#   session   the session saved by itself, put back as the stick comes in, saved as the port goes back, RESUME SESSION
#             off (session.txt); then its newest file spoiled and a WAV gone (session2.txt); the image checked after each
#   midi      MIDI from the TRS jack: Start, Stop, Continue, control and program changes, the settings' MIDI rows
# Each on a FAT32 stick, then on an exFAT one (SUITE-exfat). Then the manual's screenshots, with "screens" (a FAT32
# stick of demo loops; app/docs/img).
#
#   sh tests/run_host_tests.sh [--no-build] [--fat32 | --exfat] [SUITE ...]   (all seven suites, on both, by default)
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
FSS="fat32 exfat"
while :; do
    case "$1" in
    --no-build) BUILD=0; shift ;;
    --fat32) FSS=fat32; shift ;;
    --exfat) FSS=exfat; shift ;;
    *) break ;;
    esac
done
SUITES="$*"
[ -n "$SUITES" ] || SUITES="drive library rack dub sync session midi"
mkdir -p $OUT
if [ $BUILD = 1 ]; then
    sh tools/build.sh --host > $OUT/host_build.log 2>&1 || { tail -40 $OUT/host_build.log; exit 1; }
fi
[ -x $HOST ] || { echo "no $HOST: sh tools/build.sh --host"; exit 1; }
FAT="-I platform/fm1-base/lib -DFM1B_SD_EXFAT=1"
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

for fs in $FSS; do
    if [ $fs = exfat ]; then X=-exfat; MK=--exfat; else X=; MK=; fi
    for s in $SUITES; do
        case $s in
        drive)
            $OUT/stick_img $MK drive $OUT/drive$X.img > /dev/null
            dd if=/dev/zero of=$OUT/blank.img bs=1M count=8 2> /dev/null
            run drive$X tests/host/drive.txt $OUT/drive$X.img $OUT/blank.img ;;
        library)
            $OUT/stick_img $MK masters $OUT/library$X.img > /dev/null
            run library$X tests/host/library.txt $OUT/library$X.img ;;
        rack)
            $OUT/stick_img $MK many $OUT/rack$X.img > /dev/null
            python3 tests/host/rack_full.py $OUT/rack_full.txt > /dev/null
            run rack$X $OUT/rack_full.txt $OUT/rack$X.img ;;
        dub)
            $OUT/stick_img $MK dub $OUT/dub$X.img > /dev/null
            $OUT/stick_img $MK dub $OUT/dub_fresh$X.img > /dev/null
            run dub$X tests/host/dub.txt $OUT/dub$X.img
            c=$OUT/dub$X
            if $OUT/stick_check $OUT/dub$X.img > $c/check.txt && $OUT/stick_check $OUT/dub_fresh$X.img > $c/fresh.txt &&
                grep '^file' $c/fresh.txt > $c/files0.txt && grep '^file' $c/check.txt > $c/files1.txt &&
                cmp -s $c/files0.txt $c/files1.txt; then
                echo "dub$X: the image after: $(grep -c '^ok' $c/check.txt) dubs ok," \
                    "$(grep '^clusters' $c/check.txt), $(wc -l < $c/files1.txt) files outside /TAPES untouched"
            else
                echo "dub$X: the image after: FAILED (stick_check's: $c/check.txt)"
                grep -E 'BAD' $c/check.txt | head -20
                diff $c/files0.txt $c/files1.txt | head -10
                failed=1
            fi ;;
        sync)
            $OUT/stick_img $MK masters $OUT/sync$X.img > /dev/null
            run sync$X tests/host/sync.txt $OUT/sync$X.img
            c=$OUT/sync$X/shots
            cmp $c/solo-key.png $c/solo-drawn.png || { echo "sync$X: FAILED, SOLO's dials not the mutes"; failed=1; } ;;
        midi)
            $OUT/stick_img $MK masters $OUT/midi$X.img > /dev/null
            run midi$X tests/host/midi.txt $OUT/midi$X.img ;;
        session)
            $OUT/stick_img $MK masters $OUT/session$X.img > /dev/null
            $OUT/stick_check $OUT/session$X.img > $OUT/session_fresh$X.txt
            for n in "" 2; do
                if [ -n "$n" ]; then
                    cp $OUT/session$X.img $OUT/session2$X.img
                    $OUT/stick_img spoil $OUT/session2$X.img /LOOPS/Bass.wav > /dev/null
                    grep -v '/LOOPS/Bass.wav' $OUT/session_fresh$X.txt > $OUT/session2_fresh$X.txt
                fi
                run session$n$X tests/host/session$n.txt $OUT/session$n$X.img
                c=$OUT/session$n$X
                if $OUT/stick_check $OUT/session$n$X.img > $c/check.txt && [ "$(grep -c '^good' $c/check.txt)" = 2 ] &&
                    grep '^file' $OUT/session${n}_fresh$X.txt > $c/files0.txt && grep '^file' $c/check.txt > $c/files1.txt &&
                    cmp -s $c/files0.txt $c/files1.txt; then
                    echo "session$n$X: the image after: both sessions good, $(wc -l < $c/files1.txt) other files untouched"
                else
                    echo "session$n$X: the image after: FAILED (stick_check's: $c/check.txt)"
                    grep -E 'BAD' $c/check.txt | head -20
                    failed=1
                fi
            done ;;
        screens)
            [ $fs = fat32 ] || continue                 # (the manual's: once)
            $OUT/stick_img demo $OUT/demo.img > /dev/null
            run screens tests/host/screens.txt $OUT/demo.img
            python3 tests/host/png_pack.py $OUT/screens/shots/*.png > /dev/null
            mkdir -p app/docs/img
            cp $OUT/screens/shots/*.png app/docs/img/
            echo "screens: $(ls $OUT/screens/shots | wc -l) in app/docs/img" ;;
        *)
            echo "no suite $s (drive, library, rack, dub, sync, session, midi, screens)"
            exit 2 ;;
        esac
    done
done
exit $failed
