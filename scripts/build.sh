#!/usr/bin/env bash
# Configures (first time only) and builds into ./build.  Pass a build type to change it:
#   scripts/build.sh Debug
set -euo pipefail
cd "$(dirname "$0")/.."
BUILD_TYPE="${1:-RelWithDebInfo}"
cmake -S . -B build -DCMAKE_BUILD_TYPE="$BUILD_TYPE"
cmake --build build -j"$(nproc)"
