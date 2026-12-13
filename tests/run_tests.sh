#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-only
# Build and run the engine's PC tests (app/dsp over a simulated drive), and the render tool.
#   tests/run_tests.sh            (CC overrides the compiler)
set -e
cd "$(dirname "$0")/.."
CC="${CC:-cc}"
mkdir -p build/tests
FLAGS="-std=c11 -O2 -Wall -Wextra -Wno-unused-function -Iapp/dsp"
SRC="app/dsp/tape.c app/dsp/fx.c"
$CC $FLAGS -fsanitize=address,undefined,float-cast-overflow -fno-sanitize-recover=all tests/tape_test.c $SRC \
    -lm -o build/tests/tape_test 2>/dev/null ||
    $CC $FLAGS tests/tape_test.c $SRC -lm -o build/tests/tape_test   # (no sanitizers on this compiler)
$CC $FLAGS tests/render.c $SRC -lm -o build/tests/render
$CC $FLAGS -fsanitize=address,undefined -fno-sanitize-recover=all tests/wav_test.c -lm -o build/tests/wav_test \
    2>/dev/null || $CC $FLAGS tests/wav_test.c -lm -o build/tests/wav_test
build/tests/tape_test
build/tests/wav_test
echo "render tool: build/tests/render IN.wav OUT.wav [name=value ...]"
