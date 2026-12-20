# TODO and findings

Revival effort started December 2026. The goal is to get this program running again on a
modern Windows PC. Findings so far come from reading the code. Nothing has been compiled or run
yet.

## Status

- Last known good: 2017, on the author's laptop.
- July 2018 (`859852c`) and September 2018 (`ada2b08`) commits edited the sorting/uniqueness
  shaders. The September commit message says it "locks up on my desktop."
- December 2026: the Linux build (`scripts/run.sh`) froze the author's whole desktop on a real
  GPU, so badly the machine had to be restarted.
- After the December 20 fixes (F1, F2, F4, F8, the Mesa compile errors, and the watchdog), the
  headless test on Mesa's software renderer runs 600 frames with no shader errors and the
  particles and airfoil drawn correctly. Not yet re-run on a real GPU.
- Could not reproduce the hang on the software renderer, even with the F1 bug put back, so
  the exact trigger on real GPUs is still unconfirmed. A CPU simulation of the tree build shows
  the F1 keys leave every leaf without a valid path to the root, and that with parent links left
  over from earlier frames those paths turn into cycles within about 10 frames. With F4's caps,
  no loop in the BVH shaders can run forever any more, whatever the cause.

- December 20, on the author's NVIDIA GeForce GTX 980 Ti (driver 580.196.07, Linux): no more
  hang, ~60 fps, but the particles collapse into a single dot and the airfoil draws as a short
  line (see F10).

## Safety while testing on a real GPU

- The program now has a **watchdog** (on by default): if no frame finishes for 10 seconds it
  prints a message and kills itself (`--watchdog N` changes the time, `0` turns it off).
  `--seconds N` quits normally after N seconds. Tested by planting an endless loop in a shader:
  the program exited after 10 seconds.
- A program can't stop a GPU job that's already stuck. Killing the process makes the driver
  throw the job away, but whether the screen comes back depends on the driver (AMD and Intel
  reset the GPU on their own; NVIDIA's Linux driver is the most likely to stay frozen). That's
  why the shader loop caps (F4) matter more than the watchdog.
- If the desktop freezes anyway: try Ctrl+Alt+F3 for a text console and run
  `pkill -9 ParticleCollision`, or SSH in from another device. As a last resort, the SysRq
  "REISUB" keys reboot more safely than holding the power button (if SysRq is enabled).
- Test changes with `scripts/headless-test.sh` first. On the software renderer a hang only
  ties up a CPU process, which the script's timeout kills.

## Findings

Ranked by how likely each is to stop the program from running.

### F1. Uniqueness shader is half-reverted, so the keys are unsorted (fixed Dec 20)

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

### F2. Invalid GLSL array initializer (fails on non-NVIDIA drivers) (fixed Dec 20)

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

### F4. Unbounded loops turn any bad tree into a hang (fixed Dec 20)

Even after F1, a bug anywhere upstream will hang the GPU instead of showing wrong output.

**Fix:** cap `MergeBoundingVolumes` at e.g. 64 iterations and the detection traversal at a
fixed number of steps. Optionally write an error flag to a buffer when a cap is hit.

Done: `MergeBoundingVolumes` stops after 128 levels, the detection traversals stop after as many
steps as there are BVH nodes, and the range search in `GenerateBinaryRadixTree` stops before its
doubling can overflow. Both the particle and polygon versions were changed.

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

### F8. Morton code only uses the X coordinate (fixed Dec 20)

`Shaders/Compute/Collisions/PositionToMortonCode.comp` normalized `pos.x` three times instead of
x, y and z, so Y was never scaled to [0, 1] (everything below y = 0 clamped to 0). The sort still
worked but grouped particles badly, which makes the BVH less useful. Now normalizes each axis.

### F9. Other shader errors on Mesa (AMD, Intel, software) (fixed Dec 20)

- `unsigned int` is not a GLSL type (`PositionToMortonCode.comp`), now `uint`.
- `texture2D` was removed from core GLSL (`Shaders/Render/FreeType.frag`), now `texture`.

### F10. Missing barrier in the prefix scan (likely the "one dot" picture on NVIDIA)

`PrefixScanStage1.comp` (particle and polygon versions) wrote its results right after the
up-sweep loop without a final `barrier()`. The last pass of that loop is where thread 0 writes the
work group's total, and thread 511 reads it immediately after, so on a real GPU it can read the
value before it's written. Wrong totals make the radix sort write some items twice and drop
others; after 32 passes the particles become copies of a few particles, and the airfoil's faces
get duplicated the same way. Mesa's software renderer runs threads in order, so it never showed
there. Fixed by adding the barrier. Not yet confirmed on the NVIDIA card.

`--check-sort` now reads the sorted keys back once a second and prints whether they are sorted,
unique and a full permutation. A deliberately broken scan is caught on the first check.

### Checked and fine

- std430 layouts match the C++ structs (`Particle` is 64 bytes, `BvhNode` uses scalars only).
- Work group size 512 is within the GL minimum of 1024 invocations; prefix scan shared memory is
  4 KB.
- 32 radix passes end with the sorted data in the first half of the sorting buffer, which is
  where the BVH shaders read it.
- `#version` appears once per assembled shader.

## Work list

- [x] F1: remove the extra `+= threadIndex` in `GuaranteeSortingDataUniqueness.comp`
- [x] Watchdog kill switch (`--watchdog`, `--seconds`)
- [x] Run on the real GPU again: no hang on GTX 980 Ti, but particles collapse (F10)
- [ ] Confirm F10 on the GTX 980 Ti with `scripts/run.sh --check-sort`
- [ ] Build and run on a current Windows PC (Debug | Win32) with `#define DEBUG` enabled; note GPU
      vendor and driver here
- [x] F2: fix the array initializers
- [x] F8, F9: Morton code axes, Mesa shader errors
- [ ] F5: make shader compile/link errors fatal
- [x] F4: add iteration caps to the BVH merge and traversal loops
- [ ] F3: add `coherent` and `memoryBarrierBuffer()` to the merge shaders
- [ ] F6: retarget to a current VS toolset; decide whether to move to vcpkg + x64
- [ ] F7: set the debugger working directory or make paths independent of it
- [ ] Optional: internal BVH nodes whose leaves are all inactive are not marked null and keep
      stale boxes; consider fixing for performance
- [ ] Make the app look good instead of a bare render window: e.g. an immediate-mode UI panel
      (Dear ImGui) with live controls (particle count, emitter rate and velocity, collision
      radius, toggles for BVH boxes / velocity vectors / normals), frame time and per-stage GPU
      timings, nicer particle rendering (point sprites with soft edges, color by speed or
      pressure, additive glow), resizable window with correct aspect ratio, and a dark theme
- [ ] Decide the platform and language going forward (see "Platform options" below); write the
      decision and reasons here before starting a port

## Platform options

Starting notes for the decision above. The current code is about 2017 C++ with OpenGL 4.5,
glload and freeglut, all of which still work on Windows but are dated. The GPU algorithms
(radix sort, Karras BVH, traversal) are portable to any API with compute shaders.

### A. Stay on C++ and OpenGL, modernize

- Pros: smallest change; the code and shaders mostly carry over once the bugs are fixed.
  Swapping freeglut/glload for GLFW + glad and adding Dear ImGui gives a good-looking app
  quickly. C++ itself is not the limit on looks; the UI library is.
- Cons: OpenGL is frozen at 4.6 and no longer gets new features. macOS stopped at 4.1 (no
  compute shaders), so it is Windows/Linux only. Driver quality for GL compute varies by vendor
  (this repo already hit NVIDIA-only GLSL).

### B. C++ and Vulkan

- Pros: actively developed, cross-vendor, explicit control over memory and synchronization,
  better tooling (validation layers catch bugs like missing barriers), subgroup operations
  make the prefix scan much faster. Runs on macOS through MoltenVK.
- Cons: a lot more code for setup (devices, pipelines, descriptor sets, explicit barriers).
  Steepest learning curve. For 10,000 to 100,000 particles OpenGL is probably fast enough, so
  the speed gain may not be worth the effort.

### C. Rust (or C++) with wgpu / Dawn (WebGPU API, native)

- Pros: one modern API that maps to Vulkan, DirectX 12 and Metal, so it runs on Windows, Linux
  and macOS, and the same code can also target the browser. Simpler than Vulkan. Rust adds
  memory safety and a good package manager (cargo); egui gives an easy UI.
- Cons: a full rewrite, including the shaders (WGSL instead of GLSL). Some limits are tighter
  than desktop GL (e.g. storage buffers per stage, no 64-bit atomics by default). Learning
  Rust if not already familiar.

### D. Web app (TypeScript + WebGPU)

- Note: a web app does not mean giving up GPU compute. WebGPU has compute shaders and is
  supported in the current versions of Chrome, Edge, Firefox and Safari.
- Pros: easiest way to make it look good (HTML/CSS UI, or a framework) and to share it (just a
  link, no install). Fast iteration with hot reload.
- Cons: full rewrite to TypeScript and WGSL. Browser limits on buffer sizes and dispatch
  timeouts, and somewhat less performance than native. Older browsers or some Linux setups may
  lack WebGPU. Debugging GPU code in a browser is harder than with native tools.

### Questions to settle

- Is the goal mainly to see the original work run again (favors A), to learn a modern API
  (B or C), or to have something polished and easy to share (C or D)?
- Which platforms matter: Windows only, or also macOS/Linux/browser?
- How many particles should it handle? Above roughly 100,000 the API choice starts to matter
  more.
