#pragma once

#include "lumenis/ext/control_surface.h"

#include <cstdint>

// Mackie Control over MIDI as a control surface (ROADMAP 16.6b; docs/spec/control-surfaces.md "Mackie Control"): the
// protocol as the Logic Control owner's manual publishes it (Appendix B "MIDI Implementation" and Appendix C "Control
// Surface Layout and IDs"; Logic Control and Mackie Control share it). Faders are pitch bend messages, switches and LEDs
// note messages by ID, V-Pots and the jog wheel relative controllers, the scribble strip and the handshake System
// Exclusive messages with Mackie's manufacturer ID.
namespace lumenis::media {

// A fader's 10-bit position (0-1023) and dB, along the fader's scale (ours: the silk screen's marks, +6 dB to -60 dB and
// -inf, evenly spaced, linear between them; the manual gives the marks, not the law).
double mackieFaderDb(int position);
int mackieFaderPosition(double db);
// The Host Connection Reply's response code for a Host Connection Query's challenge (the manual's algorithm, p.170).
void mackieResponse(const unsigned char challenge[4], unsigned char response[4]);

class MackieControlProvider : public ext::ControlSurfaceProvider {
public:
    ext::ProviderInfo info() const override;
    // One surface, "Mackie Control", on any MIDI port (media::midiPorts()).
    std::vector<ext::ControlSurfaceInfo> surfaces() const override;
    std::unique_ptr<ext::ControlSurfaceSession> open(const std::string& id, const std::string& port, std::string* error) override;
};

} // namespace lumenis::media
