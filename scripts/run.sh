#!/usr/bin/env bash
# Builds, then runs the program in a window on your own GPU.  It loads shaders, the font and
# the Blender meshes by relative paths, so it must run from the repository root; this does that.
# Extra arguments go to the program, e.g.  scripts/run.sh --frames 500
set -euo pipefail
cd "$(dirname "$0")/.."
scripts/build.sh >/dev/null
exec ./build/ParticleCollision "$@"
