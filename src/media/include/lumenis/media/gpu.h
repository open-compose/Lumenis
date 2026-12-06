#pragma once

// The GPU path's device (docs/spec/gpu.md, ROADMAP Phase 13, G1): pictures processed on the graphics card through
// Qt's rendering hardware interface (QRhi), with one set of compute shaders (src/media/shaders/, compiled by Qt's
// shader baker when the program is built) for Metal on macOS, Direct3D 11 on Windows and Vulkan on Linux.
//
// The device lives on a thread of its own: QRhi objects belong to the thread that made them, and the compositor runs
// on whichever thread asks for a frame. Each call here hands its work to that thread and waits for it. The CPU path
// (compositor.h) stays the reference: every operation here gives the same result, within the rounding of 32-bit
// floating point, and a caller falls back to the CPU whenever an operation returns nothing.
//
// The device is built in when Qt's private GUI headers (QRhi) and Qt Shader Tools are found (LUMENIS_HAVE_GPU);
// without them status().built is false and every operation returns nothing.

#include "lumenis/media/compositor.h"
#include "lumenis/model/color_correction.h"

#include <QColor>
#include <QImage>
#include <QSize>
#include <QString>
#include <QStringList>

#include <array>
#include <cstdint>
#include <memory>
#include <optional>

namespace lumenis::media {
struct FlowField; // optical_flow.h
}

namespace lumenis::media::gpu {

// Whether frames and heavy effects go to the card (LUMENIS_GPU_COMPOSE): 0 never, 1 whenever the card can take them
// (tests, measuring), unset when worth it (never on a software renderer, which is the processor again).
enum class Use { Never, Auto, Always };
Use use();

// What the device is, as Help > About's Hardware tab and the Console show it.
struct Status {
    bool built = false;      // this build has the GPU path
    bool started = false;    // the device was tried (start() or any call below)
    bool available = false;  // a device was made, it computes, and its self-test matched the CPU
    bool enabled = true;     // not turned off by the Render setting's Disable GPU effects (setEnabled)
    bool software = false;   // a software renderer (WARP, llvmpipe), asked for or the only one there is
    QString backend;         // "Metal", "Direct3D 11", "Vulkan"
    QString device;          // the adapter's name, as its driver gives it
    QString reason;          // why it is not available, when it is not
};

// Makes the device on its thread if that was not done yet, and waits for it (with its self-test). Cheap after that.
Status status();
// The status as it is now, without making the device or waiting for it (started is false until it is made).
Status currentStatus();
// One line for the Console and Help > About: "Vulkan, NVIDIA GeForce ..." or why there is none.
QString describe(const Status& status);
// Starts making the device without waiting (at start-up, so the first effect does not pay for it).
void start();
// The Render setting's "Disable GPU effects" (Editing Guide p.1216): off, every operation returns nothing and the
// CPU path does the work. The device stays made.
void setEnabled(bool on);
// The Video Display setting's "Open GL Hardware Preview DVE effects with" (p.1224) as "Software OpenGL": a software
// renderer in place of the graphics card (QRhi::PreferSoftwareRenderer). The device is made again when it changes.
void setPreferSoftware(bool on);
// Whether operations run on the GPU now: built, available and enabled.
bool usable();
// LUMENIS_NO_GPU=1 turns the GPU path off for this run, as Disable GPU effects does (tests, a driver that hangs).
bool disabledByEnvironment();

// Picture-in-Picture, Resize and Stabilize placing a layer (FX Guide p.458, p.470, p.276): the cropped layer scaled about
// the frame's centre and moved, a Border band round it, and outside it the tracks below (Picture-in-Picture) or the
// Background Color. image_effects.cpp draws it on the processor from the same values, and Chain::placed on the GPU.
struct Placement {
    int width = 0, height = 0;             // the result's, the layer's own
    double sx = 1, sy = 1, dx = 0, dy = 0; // Scaling and Position, in pixels
    double x0 = 0, y0 = 0, x1 = 0, y1 = 0; // the cropped picture where it lands
    bool empty = false;                    // nothing of the layer shows (no scaling or all cropped)
    bool transparent = false;              // Picture-in-Picture: transparent outside, over the tracks below
    std::array<float, 4> background{};     // otherwise this premultiplied colour
    float level = 1.0f;                    // the Foreground Level
    double borderWidth = 0, borderEdge = 1;
    std::array<double, 3> borderColour{1, 1, 1}, borderBlend{1, 1, 1};
};
// The placement of a Picture-in-Picture, Resize or Stabilize effect at `time` on a layer of width x height, or nothing
// for another effect.
std::optional<Placement> placementOf(const model::Effect& effect, double time, const model::EffectSpan& span, int width, int height);

// G5: the 3D Warp effect's flat plane (warp3d.cpp; FX Guide ch.11) as warp3dPicture() draws it: each pixel a point of
// the foreground seen through the placement (a ray met with the plane, or the Corner Pin's homography), cropped, with its
// Border (3D) and Highlight, at its Opac. The values from warp3d.cpp's own, worked out once for the frame.
struct Warp3d {
    int width = 0, height = 0;
    bool swap = false; // Swap Sources (and Reverse Animation): the tracks below are the foreground, the segment behind
    std::optional<QColor> background;               // Background Color (3D), in place of what is behind
    bool none = false;                               // nothing is seen (Target's size 0)
    std::array<float, 9> map{};                      // screen -> plane: x's and y's numerators and the denominator
    float threshold = 0, t = 0;                      // a smaller denominator shows nothing; t's numerator
    bool inFront = false;                            // whether t's sign must agree with the denominator's
    std::array<float, 4> crop{};                     // left, right, bottom, top (centred, Y up)
    float border = 0, borderSoft = 0;
    std::array<float, 3> borderColour{};
    int borderType = 0;                              // Plain, Metal, Bevel 1, Bevel 2, 3D Frame, Round, Video
    bool highlight = false;
    float hx = 0, hy = 0, hr = 1, hsoft = 0.5f, hintensity = 0.5f, hcos = 1, hsin = 0, haspect = 0;
    std::array<float, 3> highlightColour{1, 1, 1};
    float opacity = 1;
};
// The flat 3D Warp of `effect` at `time` on a picture width x height, or nothing for what the card does not take: another
// effect, a shape (Page Fold, Ball, Slats), a key type, Spill Suppression, Defocus, Erode/Expand, Shadow, Trail, Stamp,
// Corner Tracking.
std::optional<Warp3d> warp3dOf(const model::Effect& effect, double time, const model::EffectSpan& span, int width, int height);

// A chain of operations on the GPU (G2): pictures uploaded once, every step's result kept on the card for the next,
// and only the last read back, one round trip for the whole chain (docs/spec/gpu.md "Chains"). Each step gives the
// processor's result for the same pictures within 32-bit floating point (gpu.md gives each step's tolerance); a step
// that cannot run on the GPU (pictures of different sizes, a size the device cannot hold) makes run() return nothing,
// and the caller works on the processor.
//
//     gpu::Chain chain;
//     const auto out = chain.input(outgoing), in = chain.input(incoming);
//     if (auto picture = chain.run(chain.mix(out, in, 0.25))) ...  // else the processor's mix()
//
// A chain is built on any thread and run once; run() hands it to the device's thread and waits.
class Chain {
public:
    // A picture of the chain: an input, or a step's result.
    using Image = int;

    Chain();
    ~Chain();
    Chain(const Chain&) = delete;
    Chain& operator=(const Chain&) = delete;

    // A picture uploaded when the chain runs. The first is kept by reference, not copied: it must outlive run().
    Image input(const Picture& picture);
    Image input(Picture&& picture);
    // G3. An 8-bit image uploaded as it is (a quarter of a float picture's bytes) and read on the card as
    // Picture::fromImage() makes it at the image's own size: premultiplied, each byte / 255.
    Image input(const QImage& image);
    // G3. The picture rounded to a precision as Picture::quantize() does (nothing to do for 32-bit).
    Image quantized(Image picture, EffectPrecision precision);
    // A picture of one colour (straight RGBA 0-1, premultiplied on the card), as Picture::solid().
    Image solid(int width, int height, const QColor& colour);

    // The compositor's blends (compositor.h): mix(), over(), faded(), filmMix(). Pictures of one size.
    Image mix(Image a, Image b, double t);
    Image over(Image top, Image bottom);
    Image faded(Image picture, double level);
    Image filmMix(Image a, Image b, double t);

    // G2b. The layer placed (Picture-in-Picture, Resize, Stabilize: placementOf()), as imageEffectPicture() draws it;
    // a picture of the placement's size.
    Image placed(Image layer, const Placement& placement);
    // The near-Gaussian blur of blurPicture() (three box blurs across, then three down), radius rx and ry pixels; the
    // Blur Effect is this mixed with the layer by its Opac. (detailEffectPicture()).
    Image blurred(Image picture, int rx, int ry);

    // G2c. The Color Encoding tab's transformations (color_transform.h: applyColorTransformations(), top to bottom) on the
    // picture's straight colour. Their curves before the first step that mixes channels are one table of the 8-bit
    // values, as on the processor; matrices, CDLs and LUT files run as they do there; a curve after a matrix is
    // tabulated over the values it can meet, and a provider's mapping baked into a cube (docs/spec/gpu.md). Within one
    // 8-bit step of the processor's image.
    Image colorTransformed(Image picture, const QStringList& names);

    // G2d. A colour correction (color_correction.h's colorCorrectedPicture(): the HSL, Channels, Levels, Curves and
    // Secondary groups) on the premultiplied picture, from CorrectionPlan::gpuParameters(). Refused (the chain fails)
    // for a correction whose curves have more points than the parameters hold.
    Image colorCorrected(Image picture, const model::ColorCorrection& correction);

    // G5. FluidMotion's in-between frame (optical_flow.h's interpolateFrames()) at `t` (0-1) from `a` to `b`, along
    // `flow` (estimateFlow() of the two). Pictures of the same size; best from 8-bit inputs, which it reads as bytes.
    Image flowed(Image a, Image b, const FlowField& flow, double t);

    // G5. The layer as the flat 3D Warp places it (warp3dOf()), transparent where it is not seen: warp3dPicture()
    // draws this over what is behind.
    Image warped3d(Image layer, const Warp3d& warp);

    // An input's picture as it was given (an 8-bit one as Picture::fromImage() makes it at its size); nothing for a step.
    // For a chain whose result turns out to be one of its inputs, which needs no card.
    std::optional<Picture> inputPicture(Image image) const;

    // The picture's width and height (0 for an image this chain does not have).
    QSize size(Image image) const;
    // Whether a step was refused (sizes); run() then returns nothing.
    bool failed() const;
    // Runs the chain on the GPU and reads `result` back. Nothing when the GPU is not usable, a step was refused, or the
    // device failed: the caller then uses the processor's.
    std::optional<Picture> run(Image result);
    // As run(), for the display (G4, docs/spec/gpu.md "Display"): `result` read back as Picture::toImage() makes it,
    // rounded to bytes on the card (a quarter of the floats' read-back, and no conversion here). Equal to
    // run(result)->toImage() within the GPU steps' tolerances.
    std::optional<QImage> runImage(Image result);

    struct Data; // the steps (gpu.cpp)
    const Data& data() const { return *d_; }

private:
    std::unique_ptr<Data> d_;
};

// One blend as a chain of its own (G1's operations): the same pictures in and out as compositor.h's. Nothing when the
// GPU is not usable or the operation failed; the caller then uses the processor's.
std::optional<Picture> mix(const Picture& a, const Picture& b, double t);
std::optional<Picture> over(const Picture& top, const Picture& bottom);

// The dissolve family of transitions (FX Guide ch.4; compositor.cpp's transitionPicture): Dissolve, Fade to Color, Fade
// from Color, Dip to Color, Film Dissolve and Film Fade at `progress` (0-1), as a step of `chain`; nothing for another
// transition.
std::optional<Chain::Image> dissolveFamily(Chain& chain, const QString& name, Chain::Image outgoing, Chain::Image incoming,
                                           double progress, const QColor& colour);

// G5: interpolateFrames()'s frame on the card (`a` and `b` RGB32 of one size, `flow` from a to b), when use() and the
// device allow; nothing otherwise, and the caller makes it on the processor. The same frame within a step, but where a
// tie between two motions falls the other way.
std::optional<QImage> flowFrame(const QImage& a, const QImage& b, const FlowField& flow, double t);

// warp3dPicture() as steps of `chain`: the segment's picture placed by the flat 3D Warp `warp` over what is `behind` it
// (-1: nothing, transparent), or the other way round with Swap Sources, or over the Background Color. Nothing when the
// card cannot draw it (Swap Sources with nothing behind).
std::optional<Chain::Image> warp3dOver(Chain& chain, Chain::Image segment, Chain::Image behind, const Warp3d& warp);

// How many chains have run on the card since the program started (tests, and --gpu-info: whether frames went there).
std::uint64_t chainsRun();

// Ends the device's thread (at exit, before Qt goes; also after the last test).
void shutdown();

} // namespace lumenis::media::gpu
