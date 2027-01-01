#pragma once

#include "lumenis/ext/capture_deck.h"
#include "lumenis/media/managed.h"
#include "lumenis/model/bin.h"

#include <QList>
#include <QString>

#include <cstdint>
#include <functional>
#include <optional>

// Capture from tape (Editing Guide ch.8, p.168-199; ROADMAP 16.5): the frames of a tape between two timecodes, read from a
// play deck (ext::DeckPlayback), made into a master clip with managed media in the Media Creation setting's Capture
// resolution and drives. The clip knows its tape and timecode (its Tape and Start columns, and a tape source), so Batch
// Capture can capture it again.
namespace lumenis::media {

struct CaptureRequest {
    QString name;            // the clip's name ("Name the clip in the Capture tool", p.169)
    QString comment;         // its Comments column
    std::int64_t in = 0;     // tape timecode frames, at the tape's rate
    std::int64_t out = 0;    // the last frame captured, included (the Capture tool's OUT, p.170)
    bool video = true;       // the Capture tool's track buttons (p.148): V, and the tape's audio channels from 1
    QList<int> audio;
    // 0 to 1 as frames are read; false cancels ("Click the Capture button or press the Escape key to stop", p.172), keeping
    // what was read when `keepOnCancel` (capturing on the fly: the clip ends where it was stopped).
    std::function<bool(double)> progress;
    bool keepOnCancel = false;
    // Batch Capture (p.179-181): the logged clip's MobID, so the media made is that clip's (MediaCreation::master).
    MobId master;
    // Each frame as it is captured (the Video Input tool's levels in software, media::applyVideoInput).
    std::function<QImage(const QImage&)> adjust;
};

// Reads [in, out] from the deck and makes the clip. Nothing, with the reason in `error`, when the deck fails, the range is
// empty or the media cannot be made.
std::optional<model::BinItem> captureClip(ext::DeckPlayback& deck, const CaptureRequest& request, const MediaCreation& creation,
                                          QString* error = nullptr);

} // namespace lumenis::media
