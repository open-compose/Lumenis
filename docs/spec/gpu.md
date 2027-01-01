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
plug-in has none); a program without Qt's GUI application (a command-line run, a test made with `QTEST_GUILESS_MAIN`: Qt's Vulkan instance crashes without one, so the device is not tried); or LUMENIS_NO_GPU=1.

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

## Frames on the GPU (G3)

`composeFrame()` (compositor.cpp) first hands the frame to `detail::gpuComposeFrame()` (`src/media/compositor_gpu.cpp`).
It walks the frame's tracks as `composeFrame()` does, branch for branch for what it takes, twice: first without
decoding anything, to see whether the card can take the frame and whether it is worth it, then building one chain:

- each decoded frame uploaded once as it comes, 8-bit (`Chain::input(QImage)`: a quarter of a float picture's bytes,
  read on the card as bytes / 255, which is `Picture::fromImage()`'s picture); a frame of another size is fitted on the
  processor first, as `fromImage()` fits it;
- the rounding to the project's precision after each layer as its own step (`Chain::quantized`, `Picture::quantize()`'s
  rounding);
- tables (curves, LUTs) kept on the card by their contents, so a segment's correction is uploaded once for its frames;
- only the composed picture read back.

What it takes: plain layers and filler, renders, Timewarps without fields (the blended types as a mix of two frames),
the dissolve family of transitions (and transitions as cuts with Render On-the-Fly off), Color Correction mode's
corrections, the Color Correction effect without shapes (on filler too), Picture-in-Picture and Resize, Superimpose, the
Safe Color Limiter when it is off, offline media, and Maximum Real Time Streams. Anything else at the frame (nests,
titles, keys, stamps, 3D, wipes, Intraframe effects, Pan and Scan, FluidMotion, Effect Apertures' DV25, ...) leaves the
whole frame to the processor. The Blur Effect is an Intraframe effect on segments (it blurs within drawn objects; with
none it leaves the segment as it is), so `Chain::blurred` waits for those.

When (ours): `LUMENIS_GPU_COMPOSE` unset, a frame goes to the card when the card is real (not a software renderer, which
is the processor again) and the planning walk's estimate of the processor's work (rough 1080p milliseconds: a
correction 40, Picture-in-Picture 10, Film Dissolve 15, a blend 2.5-3, a rounding 1) is at least the card's round trip
(12): a plain picture or a dissolve alone stays on the processor. `LUMENIS_GPU_COMPOSE=1` sends every frame the card can
take (tests, measuring), `=0` none. `gpu::chainsRun()` counts the chains run.

`tst_gpu composedFrames` composes five scenes both ways at every frame, at 8, 16 and 32-bit: a dissolve under a
Superimpose; a corrected clip under a bordered Picture-in-Picture and a partly transparent Superimpose; Film Dissolve
under a Color Correction effect on filler; Fade to Color and Dip to Color under a Resize of a smaller picture; and what
the card does not take (Flip, the Blur Effect, offline media), which must still give the same picture. Within a rounding
step and a thousandth. `--gpu-info` times a composed 1080p frame (a corrected clip under a Picture-in-Picture) both ways.
The owner's machines with 2026.11 (2026-12-06):

| Machine | Composed frame, GPU / processor | The chain of four, GPU / processor |
|---|---|---|
| Windows PC, RTX 5060 Ti (Direct3D 11) | 22.38 / 66.94 ms (3.0 times faster) | 25.38 / 86.10 ms |
| Mac mini, M1 (Metal) | 17.72 / 90.44 ms (5.1 times faster) | 41.46 / 105.71 ms |
| CI container, llvmpipe (Vulkan, 4 cores) | 148 / 195 ms | |

The composed frame on the card costs about one dissolve's round trip: its sources go up in 8 bits and the work itself
is lost in the transfer. Both machines now compose such a frame within a 25 fps frame's 40 ms, the processor on
neither; the read-back that is left is what G4 takes away.

## Display (G4)

The plan was for the monitors and Full Screen Playback to draw the composed texture without reading it back. That
cannot be done in this design, so G4 makes the read-back as small as the display needs instead:

- **Why not draw the texture.** The device is a QRhi of its own on its own thread (G1), because frames are composed on
  whichever thread asks (the monitors, prefetching, renders, exports). QRhi's textures belong to the QRhi that made them
  and cannot be drawn by another, such as a window's. The monitors are QPainter widgets with overlays drawn over the
  picture (marks, the Effect Preview's handles, the Target Mask, captions, the Color Correction mode's split); drawing
  them from a texture means a QRhiWidget (Qt 6.7 on; the Linux system Qt is 6.4), every overlay redrawn through QRhi,
  and the window turned into one QRhi composites, on every platform. And the monitors' picture already goes on through
  the processor after composition: the Display Color Space conversion (`Composer::displayed`), the stereoscopic views.
- **What the monitors read back.** `composeImage()`, which the monitors, Full Screen Playback, renders and exports use,
  takes a frame that goes to the card through `detail::gpuComposeImage()`: the chain ends with a pack step
  (`pack.comp`) that rounds each value to a byte as `Picture::toImage()` does and stores blue, green, red, alpha into an
  8-bit texture, and `Chain::runImage()` reads that back as a `QImage::Format_RGB32` that keeps the read-back's bytes
  without a copy. A quarter of the floats' read-back, and no conversion on the processor. A monitor composes at its own
  size (`MonitorPicture`'s decode size, smaller in Draft Quality), so its read-back is smaller again than 1080p.
- `composeFrame()` (a picture of floats, for what goes on to other effects) still reads back floats.

`tst_gpu displayImages` compares `runImage()` with `run()` and `toImage()` byte for byte (values outside 0-1, on half
steps, sizes that do not fill the shaders' groups, HD); `composedFrames` compares `composeImage()` both ways, within a
byte. `--gpu-info` adds the composed frame as the monitors take it, and the card's fixed cost of a chain (one step on a
16-pixel picture), which tells the transfers from the rest of the round trip. On llvmpipe (2026-12-06): the frame for
the monitors 174 ms against the floats' 194 ms; the fixed cost 0.18 ms.

The owner's machines with 2026.12 (2026-12-06), 1080p:

| | Windows PC, RTX 5060 Ti (Direct3D 11) | Mac mini, M1 (Metal) |
|---|---|---|
| Composed frame read back as floats, GPU / processor | 22.77 / 61.77 ms | 17.30 / 91.37 ms |
| The same frame for the monitors, in bytes, GPU / processor | **8.67** / 63.68 ms (7.3 times faster) | **13.54** / 93.84 ms (6.9 times) |
| A frame with a 3D Warp for the monitors, GPU / processor | **8.39** / 61.97 ms (7.4 times) | **12.20** / 82.35 ms (6.8 times) |
| A FluidMotion in-between frame, GPU / processor | **15.56** / 40.66 ms (2.6 times) | **15.34** / 57.33 ms (3.7 times) |
| A one-step chain on 16 pixels (the fixed cost) | 0.13 ms | 0.34 ms |
| One dissolve, two float uploads and a float read-back | 21.60 / 2.74 ms | 15.54 / 2.12 ms |

The fixed cost of a round trip is a fraction of a millisecond: the card's time was the data. Reading back a 1080p frame
in floats (33 MB) costs about 14 ms on the RTX and 4 ms on the M1; in bytes (8 MB) a fraction of that, so a frame for
the monitors now takes 8.7 and 13.5 ms, within a 60 fps frame's 16.7 ms on both. What is left is
the uploads, already in bytes, and the frames' own decoding; a single dissolve still goes to the processor (auto mode).

## The heavy effects (G5)

Taken as far as each pays: the effects that cost the processor most a frame, each as a step mirroring the processor's
function and tested against it.

- **FluidMotion (G5a).** `interpolateFrames()` (optical_flow.cpp) finds the motion on the processor (a 480-pixel-wide
  working copy: 16 ms at 1080p) and makes the in-between frame pixel by pixel at full size, which was 440 ms at 1080p on
  one thread. That pass now runs on the processor's threads (`detail::parallelRange`) and, when the card is used
  (`gpu::use()`, as for whole frames: never on a software renderer unless LUMENIS_GPU_COMPOSE=1), on the card:
  `gpu::flowFrame()` uploads the two frames as bytes and the motion field as a table (a texel a block), `flow.comp`
  makes the frame as the processor does (no motion and the four blocks' motions tried, the one whose ends look most alike
  taken, the ends' pixels rounded to bytes) and the frame comes back as bytes (G4). FluidMotion timewarps, FluidMotion
  field rendering (fields.cpp) and FluidMorph's feature matching use it. `tst_gpu flowFrames`: within a byte but where
  a tie between two motions falls the other way (float against double), at most a pixel in a thousand.
- **3D Warp (G5b).** The flat plane (warp3d.cpp's `placedLayer()` without a shape): `gpu::warp3dOf()` takes the
  renderer's own values for the frame (the screen-to-plane map, scaled to suit 32-bit floats, the crop, `lookOf()`'s
  border, highlight and opacity), `warp3d.comp` draws the layer as `lookAt()` does, every Border (3D) type, and
  `gpu::warp3dOver()` lays it over what is behind, Swap Sources, Reverse Animation and Background Color (3D) as
  `warp3dComposite()` does. G3's walk takes 3D Warp segments and transitions. The rest stays on the processor: the
  shapes (Page Fold, Ball, Slats, drawn as meshes), the key types, Spill Suppression, Defocus, Erode/Expand, Shadow,
  Trail, Stamp and Corner Tracking. `tst_gpu warp3dLayers` (rotations in perspective, Corner Pin, crops, each border
  type, the highlight, opacity, Target, Swap Sources, Reverse Animation, Background Color): within a hundredth but for the
  pixels on the plane's cropped edges, which one side may draw and the other not; `composedFrames` scene 5.
- **Illusion FX (G5c).** Not moved in G5: some forty effects (illusion_fx.cpp, illusion_transitions.cpp), each a kernel
  to mirror and keep mirrored, and none yet measured or reported slow. Taken up one at a time when one is, with a
  benchmark first.

`--gpu-info` adds a 1080p frame with a 3D Warp and a FluidMotion in-between frame, each on the card and the processor.
On llvmpipe (2026-12-06, the processor busy with a build): the 3D Warp frame 207 ms against 414 ms, the FluidMotion
frame 159 ms against 206 ms. `lumenis_bench` has `optical_flow_1080p` and `fluidmotion_frame_1080p`.

## The options

| Option | Where | Here |
|---|---|---|
| Disable GPU effects | Render setting, p.1216 | `media::gpu::setEnabled(false)`: nothing runs on the GPU; the device stays made |
| Open GL Hardware Preview DVE effects with: Open GL board / Software OpenGL | Video Display setting, p.1224 | Software OpenGL asks QRhi for a software renderer (WARP on Windows, a CPU device such as llvmpipe on Linux; macOS has none, so its card is used); the device is made again |
| Use Enhanced Precision in Viewer Calculations | Video Display, p.1224 | still dimmed: "only in effect when the Timeline quality is set to 10-bits", and Full Quality 10-bit is offered only with input/output hardware (p.404; Phase 16) |
| Effects Quality Render Using | Render, FX Guide p.153-154 | the HQ of 3D effects (16.1a, docs/spec/rendering.md): an HQ 3D Warp is drawn on the processor at twice the size |
| Dual Copy Engine | Video Display, p.1225 | still dimmed: "loading data to GPU from multiple threads" (p.1225); QRhi has one thread to a device and no separate copy queues |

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
  only what must leave it, in the smallest form that is needed (the monitors' bytes, G4).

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

G1 the device (done), G2 the core operations as chains (done), G3 frames composed on the GPU (done), G4 the display's read-back (done), G5 the heavy
effects (FluidMotion and the 3D Warp done; the Illusion FX when one is reported slow): ROADMAP Phase 13.
