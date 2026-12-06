# The GPU path (Phase 13)

Effects and display on the graphics card, as Media Composer does on the cards it supports. The guide names the
options that control it (Editing Guide p.1215-1216, p.1224-1225) but not how the work is split between card and
processor: how that is done here is ours.

## The device (G1)

`src/media/gpu.cpp`, `lumenis/media/gpu.h` (`media::gpu`).

- **Qt's QRhi.** One interface over Metal (macOS), Direct3D 11 (Windows) and Vulkan (Linux), with one set of compute
  shaders in GLSL (`src/media/shaders/*.comp`) that Qt Shader Tools bakes, when the program is built, into the SPIR-V,
  HLSL and Metal Shading Language each backend reads (`qt_add_shaders` in `src/media/CMakeLists.txt`). QRhi is a public
  API from Qt 6.6 (`<rhi/qrhi.h>`); in Qt 6.4, Ubuntu 24.04's, it is QtGui's private part (`qrhi_p.h`), the same
  classes. Nothing from another company is used: no CUDA, no vendor SDK.
- **Its own thread.** QRhi's objects belong to the thread that made them, and frames are composed on whichever thread
  asks. Every operation is handed to the device's thread and waited for (`Thread::run`).
- **Made at start-up** (`media::gpu::start()` in `app/main.cpp`), without holding the start back; the Console then says
  which device it is, or why there is none ("GPU: Vulkan, NVIDIA GeForce RTX 5060 Ti"). Help > About > Hardware >
  System shows the same as Graphics.
- **A self-test** when it is made: the kernels on a small picture against the processor's results, within 1e-5. A
  device whose results differ is not used.
- **Pictures** are 32-bit float RGBA, premultiplied, as the compositor's (`media::Picture`): inputs as sampled textures
  read with `texelFetch`, the result written as a storage image. Textures are kept for the four latest picture sizes, so
  a sequence's frames reuse them.
- **The fallback.** Every operation returns nothing when the GPU is not usable or the operation fails, and the caller
  uses the processor's (`compositor.h`). The processor's path stays in every build and on every machine.

When there is no device: a build without Qt's private GUI headers or Qt Shader Tools (`LUMENIS_GPU_FOUND` false, the
CMake message says so); no graphics driver; on Linux no display (Qt's Vulkan needs its platform plug-in: Qt's offscreen
plug-in has none); or LUMENIS_NO_GPU=1.

## Chains (G2)

`media::gpu::Chain` (gpu.h): a frame's operations recorded as steps, then run on the device in one offscreen frame.
Every input picture is uploaded once, each step writes a texture of the device's pool that later steps read, and only
the result is read back, so a chain pays one round trip however many steps it has (the owner's measurements under
"Checking it": the round trip is most of a single blend's time). Steps after the result are not run. A step that cannot
run (pictures of different sizes, a size the device cannot hold, a correction too big for the parameters) fails the
chain, `run()` returns nothing, and the caller uses the processor's functions, which stay the reference.

- **One layout for every kernel** (`src/media/shaders/common.glsl`, included by each): a block of parameters (an `ivec4`
  size and 255 `vec4`s, 4 KB, one uniform buffer per step so that each keeps its values until the frame runs), two
  pictures, a table texture (curves, LUTs: rows of 4096 RGBA texels) and the result. One compute pass per step, so each
  sees the one before it written.
- **Tables** are uploaded with their step on each run. G3 keeps them on the card while the effect does not change.

| Step | The processor's | Kernel | Within |
|---|---|---|---|
| `mix`, `over`, `faded`, `solid` | compositor.cpp's `mix()`, `over()`, `faded()`, `Picture::solid()` | mix, over, faded, fill | 1e-5 |
| `filmMix` | `filmMix()` (Film Dissolve, Film Fade) | film_mix (log2 and exp2 for log10 and pow) | 1e-4 |
| `dissolveFamily()` | `transitionPicture()`'s Dissolve, Fade to/from Color, Dip to Color, Film Dissolve/Fade | the above | as they are |
| `placed` | `imageEffectPicture()`'s Picture-in-Picture, Resize, Stabilize, from the same `gpu::placementOf()` | place (bilinear sample, Border band) | 1e-3 (coordinates in float) |
| `blurred` | `blurPicture()`: three box blurs across, three down; the Blur Effect mixes it by its Opac. | box_blur | 1e-5 |
| `colorTransformed` | `applyColorTransformations()` (8.5c-d: built-in transformations, CDLs, LUT files, providers' mappings) | transform | one 8-bit step; two after a provider's mapping |
| `colorCorrected` | `colorCorrectedPicture()`: HSL, Channels, Levels, Curves, Secondary (6.10a) | correct, from `CorrectionPlan::gpuParameters()` | 1e-3 |

How the colour transformations run on the card (ours): the curves before the first step that mixes channels are one
table of the 8-bit values, as on the processor; matrices, CDLs (`ColorStep::cdlSop`, `cdlSaturation`) and LUT files
(`ColorStep::lut`: domain, 1D table, cube, trilinear) run as their own formulas; a curve after a matrix is tabulated in
4096 entries spaced evenly in asinh(v / (1/256)) over the values it can meet (worked out by running the 8-bit colours'
corners and a grid through the steps), so the entries crowd about black where log and power curves bend; a provider's
mapping, a `std::function` the card cannot run, is baked into a 33-point cube over the colours it meets. The cube is
the one approximation: a steep curve after it (Rec. 709's slope of 4.5 near black) can make it two 8-bit steps.

The colour correction's parameters are laid out in `color_correction.cpp` above `gpuParameters()` and read by the same
names in `correct.comp`: up to 32 points for each luma range curve (the defaults have 18), 16 for each Curves graph (the
tool's limit, p.662) and the twelve vectors.

## The options

| Option | Where | Here |
|---|---|---|
| Disable GPU effects | Render setting, p.1216 | `media::gpu::setEnabled(false)`: nothing runs on the GPU; the device stays made |
| Open GL Hardware Preview DVE effects with: Open GL board / Software OpenGL | Video Display setting, p.1224 | Software OpenGL asks QRhi for a software renderer (WARP on Windows, a CPU device such as llvmpipe on Linux; macOS has none, so its card is used); the device is made again |
| Use Enhanced Precision in Viewer Calculations | Video Display, p.1224 | G4 (still dimmed) |
| Effects Quality Render Using | Render, p.1215 | G4 (still dimmed) |
| Dual Copy Engine | Video Display, p.1225 | only if G4 shows uploads to be the limit (still dimmed): QRhi has no separate copy queues |

## Checking it

- `tst_gpu` compares each kernel with the processor's at sizes that do not fill the shaders' 16 x 16 groups, at HD, and
  across more sizes than are kept; Disable GPU effects, LUMENIS_NO_GPU and the software renderer. On Linux it runs under
  `xvfb-run` with Qt's xcb plug-in, on Mesa's llvmpipe when there is no card (`tests/media/CMakeLists.txt`). CI sets
  LUMENIS_REQUIRE_GPU_DEVICE=1 on its Linux and Windows jobs, so a missing device fails the test there instead of
  skipping it; macOS runners are virtual machines whose Metal is not relied on.
- `cutthulhu --gpu-info` says which device is used and times a 1080p dissolve on it, with its upload and read-back,
  and on the processor. The owner's machines with 2026.9 (2026-12-05):

  | Machine | Device | GPU, with upload and read-back | Processor |
  |---|---|---|---|
  | Windows PC | Direct3D 11, NVIDIA GeForce RTX 5060 Ti | 21.53 ms | 2.65 ms |
  | Mac mini | Metal, Apple M1 | 15.79 ms | 2.13 ms |
  | CI container (4 cores, no card) | Vulkan, Mesa llvmpipe | 96 ms | 2.7 ms |

  The dissolve itself takes well under a millisecond on either card: the time is moving two 1080p RGBA32F frames up
  (33 MB each) and one back, through a frame that waits for the card. So one operation's round trip costs about eight
  times the processor's blend, and the GPU gains only when a frame's layers stay on the card from upload to display
  (G3, G4). It follows for G2-G4: upload each source frame once, in the smallest form that keeps its precision (8 or
  16-bit, widened in the shader, not RGBA32F from the processor), keep every intermediate on the card, and read back
  only what must leave it (a render, an export) or not at all (the monitors, G4).

- `tst_gpu` (G2) runs each step and the dissolve family against the processor's functions, at the tolerances above:
  every built-in colour transformation, a CDL, a LUT file with a 1D shaper and a cube, a provider's mapping; each
  correction group alone, Invert, Clip, Isolate and Invert Last Vector, and all groups together; Picture-in-Picture with
  a border, level, move and crop, Resize up and to nothing, Stabilize; blurs to a radius of 45; a long chain, run twice
  (the pool's textures reused), and the refusals.
- `cutthulhu --gpu-info` also times a chain of a frame's effects at 1080p: a dissolve, a colour correction, a blur and a
  Picture-in-Picture over a third picture, each picture uploaded once. The owner's machines with 2026.10 (2026-12-06):

  | Machine | One dissolve, GPU / processor | The chain of four, GPU / processor |
  |---|---|---|
  | Windows PC, RTX 5060 Ti (Direct3D 11) | 21.92 / 2.77 ms | 25.81 / 113.30 ms (4.4 times faster) |
  | Mac mini, M1 (Metal) | 17.40 / 2.19 ms | 37.80 / 104.20 ms (2.8 times faster) |
  | CI container, llvmpipe (Vulkan, 4 cores) | 68 / 1.4 ms | 376 / 232 ms (llvmpipe is the processor too) |

  The chain's three uploads and one read-back cost about what one dissolve's did, and the four steps add 4 ms on the
  RTX and 20 ms on the M1: the card pays as soon as a frame has more than one effect. At 25 fps a frame has 40 ms, which
  the chain now fits on both machines and the processor does not; uploading in the frames' own bit depth and keeping the
  result on the card for display (G3, G4) take most of the rest away.

## The steps

G1 the device (done), G2 the core operations as chains (done), G3 frames composed on the GPU, G4 display from the GPU, G5 the heavy
effects: ROADMAP Phase 13.
