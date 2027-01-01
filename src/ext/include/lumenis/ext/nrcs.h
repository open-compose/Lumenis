// The extension point behind the NRCS tool's other newsroom systems (ROADMAP 16.7; docs/spec/nrcs.md; Editing Guide
// p.1002-1034): a system whose protocol is not public connects through a vendor module that lists its directories and
// stories and gives a story's text. The MOS Protocol, which is published, is built in (interop::mos, MainWindow's MOS
// listener) and needs no module. Header-only, standard types only (docs/EXTENSIONS.md).
#pragma once

#include "lumenis/ext/provider.h"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace lumenis::ext {

struct NrcsEntry {
    std::string id;
    std::string name;
    std::string page;   // the story's page number, if any
    bool story = false; // a story; otherwise a directory with entries of its own
};

// A media item of a story (a MOS item, or a loaded cue).
struct NrcsItem {
    std::string name;
    std::string objectId;      // the clip or tape ID it names
    std::int64_t durationFrames = 0;
};

struct NrcsStory {
    std::string id;
    std::string name;
    std::string text;          // the story's text to read, paragraphs separated by newlines
    std::vector<NrcsItem> items;
    std::int64_t durationFrames = 0; // the story's tape time, 0 when none
    std::string tapeId;              // the video-id
    int wordsPerMinute = 0;          // the presenter's read rate, 0 for the default
};

class NrcsSession {
public:
    virtual ~NrcsSession() = default;
    // The entries of a directory; "" is the top.
    virtual std::vector<NrcsEntry> list(const std::string& directory) = 0;
    virtual bool story(const std::string& id, NrcsStory& out, std::string* error) = 0;
};

class NrcsProvider : public Provider {
public:
    // The NRCS setting's Server menu entry.
    virtual std::string serverType() const = 0;
    virtual std::unique_ptr<NrcsSession> connect(const std::string& server, const std::string& user, const std::string& password,
                                                 std::string* error) = 0;
};

} // namespace lumenis::ext
