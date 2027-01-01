#pragma once

#include "lumenis/model/video_input.h"

#include <QImage>

// The Video Input tool's levels applied to a frame in software (ROADMAP 16.5c; docs/spec/capture.md "Video Input"): for
// the play decks without a card that applies them (ext::VideoInputProvider).
namespace lumenis::media {

// The frame's luma (Rec. 601) scaled by Gain or Y Gain and raised by Black (IRE, 100 IRE the black-to-white range); its
// chroma scaled by Sat, or Cr by RY Gain and Cb by BY Gain, and turned by Hue. SDI and HD-SDI inputs, and levels all at
// their presets, leave it as it is.
QImage applyVideoInput(const QImage& frame, const model::VideoInputLevels& levels);

} // namespace lumenis::media
