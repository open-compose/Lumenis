// The extension point behind capture from tape (Editing Guide ch.7-8, p.131-199; ROADMAP 16.5): a play deck the
// application cues and reads a tape from, frame by frame, at tape timecode. It stands beside the record decks of the
// Digital Cut (deck.h) rather than adding to them, so modules built against deck.h keep working. The built-in provider
// plays the tapes kept in folders (media::FolderTapeCaptureProvider); a deck under RS-422 control with a capture card
// comes from a module (AJA or Blackmagic, 7.3c). Header-only, standard types only (docs/EXTENSIONS.md).
#pragma once

#include "lumenis/ext/deck.h"
#include "lumenis/ext/provider.h"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace lumenis::ext {

// The tape in a play deck: its name ("the name of the source tape", p.147), its rate, the timecode span it holds
// (`first` to `end`, end not included, in timecode frames at the rate), the picture's size and the sound's channels.
struct DeckTape {
    std::string name;
    int rateNum = 25;
    int rateDen = 1;
    std::int64_t first = 0;
    std::int64_t end = 0;
    int width = 0;
    int height = 0;
    int channels = 0;
};

// An open play deck. Not thread-safe; calls come from the user interface thread.
class DeckPlayback {
public:
    virtual ~DeckPlayback() = default;
    // The tape loaded; an empty name when there is none.
    virtual DeckTape tape() const = 0;
    // The frame at tape timecode `frame`: its picture as RGBA, 8 bits a channel, `width` x `height` (rgba resized by
    // the callee), and the sound that goes with it at 48 kHz, interleaved in the tape's channels (`sound` resized to
    // samples x channels). False, with `error`, where the tape holds nothing or cannot be read; a blank part of the
    // tape reads as black and silence.
    virtual bool read(std::int64_t frame, std::vector<unsigned char>& rgba, int& width, int& height, std::vector<float>& sound,
                      std::string* error) = 0;
};

class CaptureDeckProvider : public Provider {
public:
    // The decks connected now (Check Decks lists them again, p.146).
    virtual std::vector<DeckInfo> decks() const = 0;
    virtual std::unique_ptr<DeckPlayback> openPlayback(const std::string& id, std::string* error) = 0;
};

} // namespace lumenis::ext
