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

## The steps

G1 the device (done), G2 the core operations, G3 frames composed on the GPU, G4 display from the GPU, G5 the heavy
effects: ROADMAP Phase 13.
