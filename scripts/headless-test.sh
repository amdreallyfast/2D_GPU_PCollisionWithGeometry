#!/usr/bin/env bash
# Runs the program with no monitor and no GPU: a virtual X server (Xvfb) and Mesa's software
# OpenGL (llvmpipe, OpenGL 4.5).  Used by CI and by Claude to check findings.
#
#   scripts/headless-test.sh [FRAMES] [TIMEOUT_SECONDS]
#
# Prints progress as it goes and writes test-output/build.log, test-output/run.log and
# test-output/last-frame.ppm.  Fails if the build fails, a shader doesn't compile or link, the
# program crashes, or it doesn't finish in time (a lockup).  Ctrl+C stops it.
# Set USE_REAL_GPU=1 to skip the software renderer and use your own GPU (still headless).
set -uo pipefail
cd "$(dirname "$0")/.."
FRAMES="${1:-60}"
TIMEOUT="${2:-300}"
OUT=test-output
mkdir -p "$OUT"
rm -f "$OUT/run.log" "$OUT/glxinfo.log" "$OUT/last-frame.ppm"

# Runs a command under a time limit in its own process group, so that Ctrl+C (or the time
# limit) stops it and everything it started, including Xvfb.  Returns 124 on timeout and 130
# on Ctrl+C.
exec 3>&1    # keep the terminal, because the trap below can fire while output goes to tee
CHILD_PID=""
stop_child()
{
    if [ -n "$CHILD_PID" ]; then
        kill -TERM -- "-$CHILD_PID" 2>/dev/null
        sleep 1
        kill -KILL -- "-$CHILD_PID" 2>/dev/null
    fi
}
trap 'trap "" PIPE; echo >&3; echo "Stopped by Ctrl+C" >&3; stop_child; exit 130' INT TERM
run_with_limit()
{
    local limit="$1"; shift
    setsid "$@" &
    CHILD_PID=$!
    local waited=0
    while kill -0 "$CHILD_PID" 2>/dev/null; do
        if [ "$waited" -ge "$limit" ]; then
            stop_child
            wait "$CHILD_PID" 2>/dev/null
            CHILD_PID=""
            return 124
        fi
        sleep 1
        waited=$((waited + 1))
    done
    wait "$CHILD_PID"
    local status=$?
    CHILD_PID=""
    return $status
}

echo "[1/3] Building (log: $OUT/build.log; the first build can take a few minutes)"
if ! scripts/build.sh >"$OUT/build.log" 2>&1; then
    tail -50 "$OUT/build.log"; echo "FAIL: build"; exit 1
fi

if [ "${USE_REAL_GPU:-0}" != "1" ]; then
    export LIBGL_ALWAYS_SOFTWARE=1
    export GALLIUM_DRIVER=llvmpipe
fi

echo "[2/3] Checking that a virtual display with OpenGL starts (up to 60 s)"
run_with_limit 60 xvfb-run -a -s "-screen 0 1024x768x24" glxinfo -B >"$OUT/glxinfo.log" 2>&1
STATUS=$?
grep -E "OpenGL renderer|OpenGL core profile version" "$OUT/glxinfo.log"
if [ $STATUS -ne 0 ]; then
    cat "$OUT/glxinfo.log"
    if [ $STATUS -eq 124 ]; then
        echo "FAIL: the virtual display (Xvfb) didn't start within 60 s. This is a problem with"
        echo "      xvfb-run on this machine, not with the program."
    else
        echo "FAIL: glxinfo on the virtual display exited with status $STATUS (is mesa-utils installed?)"
    fi
    exit 1
fi

echo "[3/3] Running $FRAMES frames (log: $OUT/run.log; gives up after ${TIMEOUT} s)"
run_with_limit "$TIMEOUT" \
    xvfb-run -a -s "-screen 0 1024x768x24" \
    ./build/ParticleCollision --frames "$FRAMES" --screenshot "$OUT/last-frame.ppm" \
    > >(tee -i "$OUT/run.log") 2>&1
STATUS=$?
sleep 0.2   # let tee finish writing
echo "----"

FAILED=0
if [ $STATUS -eq 124 ]; then
    echo "FAIL: no exit after ${TIMEOUT}s (lockup?). Last progress: $(grep -E '^(frame |Starting|Compiling|Running)' "$OUT/run.log" | tail -1)"
    FAILED=1
elif [ $STATUS -eq 3 ]; then
    echo "FAIL: the program's watchdog killed it (a frame took over 10 s)"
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
