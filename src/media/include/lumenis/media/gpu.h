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

#include <QString>

#include <optional>

namespace lumenis::media::gpu {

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

// The compositor's blends (compositor.h), on the GPU: the same pictures in and out. Nothing when the GPU is not
// usable or the operation failed; the caller then uses the CPU's.
std::optional<Picture> mix(const Picture& a, const Picture& b, double t);
std::optional<Picture> over(const Picture& top, const Picture& bottom);

// Ends the device's thread (at exit, before Qt goes; also after the last test).
void shutdown();

} // namespace lumenis::media::gpu
