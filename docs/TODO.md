# TODO and findings

Revival effort started December 2026. The goal is to get this program running again on a
modern Windows PC. Findings so far come from reading the code. Nothing has been compiled or run
yet.

## Status

- Last known good: 2017, on the author's laptop.
- July 2018 (`859852c`) and September 2018 (`ada2b08`) commits edited the sorting/uniqueness
  shaders. The September commit message says it "locks up on my desktop."
- Current `master`: expected to hang the GPU within the first frame (see F1).

## Findings

Ranked by how likely each is to stop the program from running.

### F1. Uniqueness shader is half-reverted, so the keys are unsorted (very likely the lockup)

`Shaders/Compute/Collisions/ParticleParticle/BvhGeneration/GuaranteeSortingDataUniqueness.comp`

`ada2b08` restored the 2017 if/else but left the July 2018 unconditional
`_sortingData += threadIndex;` above it, so both run:

- active: `key + 2i`, still sorted and unique
- inactive: `0xFFFFFFFF + i − (N − i)` = `0xFFFFFFFF − N + 2i`, which wraps around to small
  numbers for every i > N/2

Inactive particles sit at the back of the sorted array, so from the first frame (40 active, 9,960
inactive) the keys stop being in order at index N/2 = 5000. A quick simulation confirmed this, and
confirmed that the 2017 version (if/else only) gives sorted, unique keys.

Unsorted keys break the Karras tree build. The resulting parent/child links can contain cycles,
and two loops have no iteration cap:

- `MergeBoundingVolumes.comp` – `while (nodeIndex != -1)`; once every node on a cycle has been
  visited, a thread keeps going around it forever.
- `DetectParticleParticleCollisions.comp` – the do/while traversal stops only on a −1 node or a
  full stack. A cycle that never pushes runs forever.

On Windows that trips the driver timeout (TDR), which looks like a lockup.

**Fix:** delete the unconditional `+= threadIndex` line (back to the 2017 logic).

### F2. Invalid GLSL array initializer (fails on non-NVIDIA drivers)

`int[MAX_NUM_POTENTIAL_COLLISIONS](-1)` in
`Shaders/Compute/Collisions/ParticleParticle/DetectParticleParticleCollisions.comp:92` and
`Shaders/Compute/Collisions/ParticlePolygon/DetectParticlePolygonCollisions.comp:84`.
GLSL array constructors need one value per element. NVIDIA accepts this; AMD, Intel and Mesa
reject it. Combined with F5 the program would keep running with a broken program.

**Fix:** spell out all 8 values, or declare the array and fill it with a loop.

### F3. No memory coherence in MergeBoundingVolumes

`MergeBoundingVolumes.comp` (both the particle and polygon versions) reads child boxes written
by threads in other work groups. The buffer is not declared `coherent` and there is no
`memoryBarrierBuffer()` between writing a box and the `atomicAdd` that hands off to the next
thread. Some GPUs can read stale data. Causes wrong boxes and missed collisions, not a hang.

**Fix:** mark the BVH node buffer `coherent` in this shader and add `memoryBarrierBuffer()`
before the `atomicAdd`.

### F4. Unbounded loops turn any bad tree into a hang

Even after F1, a bug anywhere upstream will hang the GPU instead of showing wrong output.

**Fix:** cap `MergeBoundingVolumes` at e.g. 64 iterations and the detection traversal at a
fixed number of steps. Optionally write an error flag to a buffer when a cap is hit.

### F5. Shader errors are not fatal

`Shaders/ShaderStorage.cpp` prints compile/link errors and keeps going. Missing `REQUIRES`
files are only reported with `cout`.

**Fix:** stop (or at least assert) on compile/link failure while reviving the project.

### F6. Build setup is from 2015

- Toolset `v140` (VS2015), Windows SDK 8.1 in the `.vcxproj`.
- Prebuilt `glloadD.lib`, `freeglutD.lib`, `freetype261d.lib` are 32-bit Debug only, so x64 and
  Release will not link.
- glload is generated only up to GL 4.4 although a 4.5 context is requested (fine as long as
  no 4.5-only functions are called; none are today).

**Options:** retarget the project and keep the Win32 libs for now, or replace glload/freeglut
with vcpkg packages (e.g. glad or GLEW, GLFW or freeglut, freetype, glm) and add CMake.

### F7. Relative paths

Shaders, `Blender3DStuff/airfoil.obj` and `FreeSans.ttf` load relative to the working
directory. Running the .exe from `Debug/` fails. Set the VS debugger working directory to the
repo root, or resolve paths from the executable location.

### Checked and fine

- std430 layouts match the C++ structs (`Particle` is 64 bytes, `BvhNode` uses scalars only).
- Work group size 512 is within the GL minimum of 1024 invocations; prefix scan shared memory is
  4 KB.
- 32 radix passes end with the sorted data in the first half of the sorting buffer, which is
  where the BVH shaders read it.
- `#version` appears once per assembled shader.

## Work list

- [ ] F1: remove the extra `+= threadIndex` in `GuaranteeSortingDataUniqueness.comp`
- [ ] Build and run on a current Windows PC (Debug | Win32) with `#define DEBUG` enabled; note GPU
      vendor and driver here
- [ ] F2: fix the array initializers
- [ ] F5: make shader compile/link errors fatal
- [ ] F4: add iteration caps to the BVH merge and traversal loops
- [ ] F3: add `coherent` and `memoryBarrierBuffer()` to the merge shaders
- [ ] F6: retarget to a current VS toolset; decide whether to move to vcpkg + x64
- [ ] F7: set the debugger working directory or make paths independent of it
- [ ] Optional: internal BVH nodes whose leaves are all inactive are not marked null and keep
      stale boxes; consider fixing for performance
