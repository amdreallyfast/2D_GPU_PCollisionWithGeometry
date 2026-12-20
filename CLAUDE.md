# CLAUDE.md

Guidance for working in this repository.

## What this is

A 2D particle simulation written in C++ with OpenGL 4.5 compute shaders (circa 2017). Up to
`MAX_PARTICLE_COUNT` (10,000) particles are emitted, moved, sorted along a Z-order (Morton)
curve with a GPU radix sort, organized into a GPU-built BVH (Karras 2012), and collided with
each other and with static polygon geometry loaded from `Blender3DStuff/airfoil.obj`.

It last ran on the author's 2017 laptop. The current `master` locks up the GPU. See
`docs/TODO.md` for the known causes and `docs/DESIGN.md` for how the pipeline fits together.

The radix sort was first developed as a standalone demo, "GpuRadixSort" (a separate project, not
in this repo). This repo is the one being revived; treat GpuRadixSort only as a reference.

## Build and run (as it stands)

- Windows only. Visual Studio solution `2D_GPU_PCollisionWithGeometry.sln`, project targets the
  VS2015 toolset (`v140`) and Windows SDK 8.1. Retarget in VS when opening with a newer version.
- Only **Debug | Win32** links: the prebuilt `ThirdParty/glload/lib/glloadD.lib`,
  `ThirdParty/freeglut/lib/freeglutD.lib` and
  `ThirdParty/freetype-2.6.1/objs/vc2010/Win32/freetype261d.lib` are 32-bit debug builds.
- Libraries are linked with `#pragma comment(lib, ...)` in `main.cpp`, not in the project file.
- Run with the working directory set to the repo root. Shaders, the OBJ file and
  `ThirdParty/freetype-2.6.1/FreeSans.ttf` are opened with relative paths.
- To get GL debug messages, uncomment `#define DEBUG` in `main.cpp` (requests a debug context;
  callback is `DebugFunc` in `Source/OpenGlErrorHandling.cpp`).

On Linux, `scripts/headless-test.sh [FRAMES]` builds and runs on Mesa's software renderer and
fails on shader errors, crashes or hangs (see `ReadMeLinux.md`). Run it after every shader
change. Prefer it over a real GPU when trying anything risky: a GPU hang can freeze the owner's
whole desktop. The program has a watchdog that kills it after 10 seconds without a frame
(`--watchdog N`, 0 = off).

## Layout

- `main.cpp` – window/context setup (freeglut), `Init()`, per-frame `UpdateAllTheThings()` and
  `Display()`.
- `Source/ShaderControllers/`, `Include/ShaderControllers/` – one class per stage; each owns its
  compute programs and issues the dispatches and `glMemoryBarrier` calls.
- `Source/Buffers/SSBOs/`, `Include/Buffers/` – one class per SSBO. C++ structs in
  `Include/Buffers/*.h` must match the GLSL structs byte for byte (std430).
- `Shaders/Compute/` – compute shaders; `Shaders/Render/` – vertex/fragment shaders.
- `Shaders/ShaderHeaders/` – shared `#define`s: GLSL version, work group size (512), SSBO
  binding points, fixed uniform locations.
- `ThirdParty/` – vendored glload (GL ≤ 4.4 loader), freeglut, GLM 0.9.5.3, FreeType 2.6.1.

## Conventions and gotchas

- **Shader includes:** a line `// REQUIRES path/to/file.comp` is replaced with that file's
  contents by `ShaderStorage::RecursivelyAddFileDependencies` (`Shaders/ShaderStorage.cpp`).
  Paths are relative to the working directory. Only top-level shaders should require
  `Version.comp`, so `#version` appears once.
- Shader compile/link failures are only printed to stderr; the program keeps running with a bad
  program id. Always check the console after a change.
- Every loop in a compute shader must have a hard upper bound. An endless loop on the GPU can
  freeze the whole machine, and no CPU-side code can stop it.
- GLSL must be strict core 4.4 (test on Mesa): NVIDIA accepts things AMD, Intel and Mesa reject.
- Particle-particle and particle-polygon code are near-duplicates (`ParticleParticle/` vs
  `ParticlePolygon/` shader folders). A fix in one usually applies to the other.
- The `.comp` files in `Shaders/ShaderHeaders/` are plain `#define` lists that are `#include`d
  by C++ too, so SSBO binding points, work group size and fixed uniform locations have one
  source of truth. Keep binding points unique.
- Sorting data and particle buffers are double-sized (read half / write half). 32 radix passes
  means the final data ends in the half the later shaders read without an offset; changing the
  bit count breaks that.
- The BVH builder requires sorting keys that are **sorted and unique**. Anything that breaks that
  can make the GPU loop forever (driver timeout / lockup).
- Code style: 4-space indent, Allman braces, `_member` fields, `uUniform` names in GLSL, header
  comment block (Description / Parameters / Returns / Creator) on every function.

## Docs

- `docs/DESIGN.md` – the per-frame pipeline, buffers, and design notes.
- `docs/TODO.md` – findings from the revival effort and the work list. Update it as things are
  fixed or learned.
