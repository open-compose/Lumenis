// The extension point behind control surfaces (ROADMAP 16.6; docs/spec/control-surfaces.md; Editing Guide p.723-724,
// p.757-766): a hardware controller's faders, pan knobs, solo and mute buttons, transport and function buttons and jog
// wheel driving the Audio Mixer and the commands, and the application moving its motorised faders, lighting its buttons
// and writing its scribble strips. The guide's own controllers (the 002 and Command|8) and Avid Artist series (EUCON) use
// protocols that are not published, so they can come only as vendor modules; an open protocol (Mackie Control over MIDI)
// can be a provider of ours. Header-only, standard types only (docs/EXTENSIONS.md).
#pragma once

#include "lumenis/ext/provider.h"

#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace lumenis::ext {

struct ControlSurfaceInfo {
    std::string id;
    std::string name;  // the Controller menu's entry
    std::vector<std::string> ports; // the Port menu (MIDI or serial ports the surface can be on)
    int strips = 8;    // channel strips (faders) it has
    // The function buttons it has, by the names the Controller Settings map to commands ("F1" ... "F8", "Foot Switch").
    std::vector<std::string> buttons;
};

// What the surface does, sent to the application. Strip numbers are 0 to strips - 1 of the current bank.
struct ControlSurfaceEvent {
    enum class Kind {
        Fader,      // value: dB, -inf (below -90) to +12
        FaderTouch, // pressed: touched or released (touch-sensitive faders, p.757)
        Pan,        // value: -100 (left) to +100 (right)
        Solo,       // pressed
        Mute,       // pressed
        Select,     // pressed: the strip's select button
        Transport,  // name: "play", "stop", "rewind", "fastForward", "record"
        Button,     // name: a function button, pressed or released
        Jog,        // value: frames, negative backward
        Bank,       // value: strips to move the bank by (+8, -8, +1, -1)
    };
    Kind kind = Kind::Button;
    int strip = -1;
    double value = 0;
    bool pressed = false;
    std::string name;
};

// An open surface. Calls from the user interface thread; events may come from any thread, and the application queues
// them to its own.
class ControlSurfaceSession {
public:
    virtual ~ControlSurfaceSession() = default;
    virtual void setEventHandler(std::function<void(const ControlSurfaceEvent&)> handler) = 0;
    // A motorised fader to dB; a pan ring; a button's light ("solo", "mute", "select" by strip, "play", "record" ...);
    // the strip's text (the track's name, up to 7 characters shown) and its meter (dBFS).
    virtual void setFader(int strip, double db) = 0;
    virtual void setPan(int strip, double pan) = 0;
    virtual void setLight(const std::string& name, int strip, bool on) = 0;
    virtual void setText(int strip, const std::string& text) = 0;
    virtual void setMeter(int strip, double dbfs) = 0;
};

class ControlSurfaceProvider : public Provider {
public:
    virtual std::vector<ControlSurfaceInfo> surfaces() const = 0;
    virtual std::unique_ptr<ControlSurfaceSession> open(const std::string& id, const std::string& port, std::string* error) = 0;
};

} // namespace lumenis::ext
