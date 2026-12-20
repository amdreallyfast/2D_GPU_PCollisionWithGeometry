#!/usr/bin/env bash
# Runs the program with no monitor and no GPU: a virtual X server (Xvfb) and Mesa's software
# OpenGL (llvmpipe, OpenGL 4.5).  Used by CI and by Claude to check findings.
#
#   scripts/headless-test.sh [FRAMES] [TIMEOUT_SECONDS]
#
# Writes test-output/run.log and test-output/last-frame.ppm.  Fails if the build fails, a
# shader doesn't compile or link, the program crashes, or it doesn't finish in time (a lockup).
# Set USE_REAL_GPU=1 to skip the software renderer and use your own GPU (still headless).
set -uo pipefail
cd "$(dirname "$0")/.."
FRAMES="${1:-60}"
TIMEOUT="${2:-300}"
OUT=test-output
mkdir -p "$OUT"
rm -f "$OUT/run.log" "$OUT/last-frame.ppm"

scripts/build.sh >"$OUT/build.log" 2>&1 || { tail -50 "$OUT/build.log"; echo "FAIL: build"; exit 1; }

if [ "${USE_REAL_GPU:-0}" != "1" ]; then
    export LIBGL_ALWAYS_SOFTWARE=1
    export GALLIUM_DRIVER=llvmpipe
fi

timeout --kill-after=10 "$TIMEOUT" \
    xvfb-run -a -s "-screen 0 1024x768x24" \
    ./build/ParticleCollision --frames "$FRAMES" --screenshot "$OUT/last-frame.ppm" \
    >"$OUT/run.log" 2>&1
STATUS=$?
cat "$OUT/run.log"
echo "----"

FAILED=0
if [ $STATUS -eq 124 ] || [ $STATUS -eq 137 ]; then
    echo "FAIL: no exit after ${TIMEOUT}s (lockup?). Last progress: $(grep '^frame ' "$OUT/run.log" | tail -1)"
    FAILED=1
elif [ $STATUS -ne 0 ]; then
    echo "FAIL: program exited with status $STATUS (139 = segfault)"
    FAILED=1
fi
if grep -qE "shader failed|didn't link|Problem compiling" "$OUT/run.log"; then
    echo "FAIL: shader compile or link errors (see above)"
    FAILED=1
fi
if ! grep -q "^Completed $FRAMES frames" "$OUT/run.log"; then
    echo "FAIL: did not complete $FRAMES frames"
    FAILED=1
fi
[ $FAILED -eq 0 ] && echo "PASS: $FRAMES frames"
exit $FAILED
