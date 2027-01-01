// The extension point behind the Video Input tool (Editing Guide p.161-167, p.1225; ROADMAP 16.5c): a capture card's
// inputs and the levels it applies as it digitises. Without a provider the levels are applied to the captured frames in
// software (media::applyVideoInput), which is how the folder tapes of 7.3a are calibrated. AJA and Blackmagic modules
// (7.3c) come with their SDKs. Header-only, standard types only (docs/EXTENSIONS.md).
#pragma once

#include "lumenis/ext/provider.h"

#include <map>
#include <string>
#include <vector>

namespace lumenis::ext {

// The tool's settings: the input ("Composite", "Component", "S-Video", "SDI", "HD-SDI"), each slider's value by key
// ("black" in IRE, "gain", "saturation", "yGain", "ryGain", "byGain" in percent, "hue" in degrees), 100% Bars and
// SignalLock Consumer.
struct VideoInputLevels {
    std::string input;
    std::map<std::string, double> values;
    bool bars100 = false;
    bool consumer = false;
};

class VideoInputProvider : public Provider {
public:
    // The inputs the card has, for the Input menu; empty takes the guide's list.
    virtual std::vector<std::string> inputs() const = 0;
    // Applies the levels to the card's input. When it returns true the frames come adjusted and the software pass is
    // skipped.
    virtual bool setLevels(const VideoInputLevels& levels) = 0;
};

} // namespace lumenis::ext
