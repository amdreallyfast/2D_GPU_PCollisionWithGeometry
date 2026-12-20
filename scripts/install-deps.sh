#!/usr/bin/env bash
# Installs what the Linux build needs (Ubuntu/Debian).  xvfb and mesa-utils are only needed for
# the headless test (scripts/headless-test.sh).
set -euo pipefail
sudo apt-get update
sudo apt-get install -y build-essential cmake gdb \
    libglew-dev freeglut3-dev libfreetype-dev \
    xvfb mesa-utils libgl1-mesa-dri
