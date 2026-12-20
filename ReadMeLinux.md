# Building and running on Linux

The Visual Studio solution still works on Windows. On Linux, use CMake with Ubuntu's packages.
The Windows-only prebuilt libraries in `ThirdParty/` (glload, freeglut, FreeType) are replaced by
the system's GLEW, freeglut and FreeType. GLM is still used from `ThirdParty/glm`.

## One-time setup (Ubuntu 22.04 or 24.04)

    scripts/install-deps.sh

That installs `build-essential cmake gdb libglew-dev freeglut3-dev libfreetype-dev`, plus `xvfb`
and Mesa for the headless test. Your GPU needs OpenGL 4.5. Check with `glxinfo -B`.

## Run it

    scripts/run.sh

This builds into `build/` and runs from the repository root, because the program loads shaders,
the font and the Blender meshes by relative paths. Press Esc to quit.

Options:

- `--frames N` quits after N frames.
- `--screenshot out.ppm` saves the last frame when used with `--frames`.
- `--watchdog N` kills the program if no frame finishes for N seconds. It's on by default at 10
  seconds; `--watchdog 0` turns it off. This is the kill switch for GPU hangs.
- `--seconds N` quits normally after N seconds.
- `--check-sort` checks the GPU sort once a second and prints `sort check ... OK` or `BROKEN`.

If the desktop freezes even so, see "Safety while testing on a real GPU" in `docs/TODO.md`.

## Debug it in VS Code (the F5 experience)

Open the repository folder in VS Code and install the **C/C++** extension (ms-vscode.cpptools).
Press **F5**. It makes a Debug build and starts the program under gdb, with breakpoints, the
call stack and watches, like Visual Studio. Ctrl+Shift+B builds without running.

## Headless test (no monitor, no GPU)

    scripts/headless-test.sh [FRAMES] [TIMEOUT_SECONDS]

It prints each step as it goes (build, a quick check that the virtual display starts, then the
program's own output), and Ctrl+C stops it along with everything it started. It runs the program
on a virtual display with Mesa's software OpenGL (llvmpipe), then writes
`test-output/run.log` and `test-output/last-frame.ppm`. It fails on a build error, a shader
compile or link error, a crash, or a timeout. A timeout usually means a GPU lockup, and the last
`frame N` line in the log shows how far it got. Set `USE_REAL_GPU=1` to run on your own GPU
instead of the software renderer.

GitHub Actions runs the same test on every pull request (`.github/workflows/linux-build.yml`).
It attaches the log and the last frame to the run as the `headless-run` artifact.
