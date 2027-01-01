#pragma once

#include "lumenis/core/rational.h"
#include "lumenis/model/bin.h"

#include <QList>
#include <QString>

#include <cstdint>
#include <functional>
#include <optional>

// Logged clips and Decompose (Editing Guide p.131, p.168-188; ROADMAP 16.5): the clips Capture's Log mode makes, offline
// until captured, and what a clip says about the tape it came from, which Batch Capture captures it from. Decompose
// makes such clips for the material a sequence uses, so it can be captured again.
namespace lumenis::model {

// Where a clip's material is on its tape: the tape's name, its first frame as tape timecode frames at the clip's rate,
// and its length.
struct TapeRange {
    QString tape;
    std::int64_t start = 0;
    std::int64_t length = 0;
    bool drop = false;
};

// The clip's tape (its Tape column, else a tape source) and its Start timecode; nothing for a clip without a tape.
std::optional<TapeRange> tapeRangeOf(const BinItem& clip);

// A logged clip ("Logging clips", p.131; the Capture tool in Log mode, p.168): an offline master clip (an audio clip
// without video) `name` of `length` frames from tape timecode `start` on `tape`, with V1 when `video` and A1 to
// A<audio>, its Start, End, Tracks, Tape and Comments columns and a tape source.
BinItem loggedClip(const QString& name, const QString& tape, std::int64_t start, std::int64_t length, const Rational& rate,
                   bool drop, bool video, int audio, const QString& comment = {});

// Clip > Decompose (p.185-186).
struct DecomposeOptions {
    bool offlineOnly = false; // "Offline media only": clips with media stay as they are
    enum class Sources { Captured, Imported, Both };
    Sources sources = Sources::Both; // captured only, imported only, captured and imported
    int handles = 60;          // Handle Length, frames at heads and tails
    bool extend = false;       // "Extend handles beyond master clip edges"
};

struct DecomposeResult {
    QList<BinItem> clips;      // the new offline master clips, named "<clip>.new.<nn>"
    int segments = 0;          // segments moved onto them
};

// Decomposes `sequence` in place: for each clip it uses that came from a tape (Captured) or a file (Imported), one new
// offline master clip covering what the sequence uses of it plus `handles` (kept inside the clip unless `extend`), and
// the segments moved onto it. `lookup` finds a segment's clip; `online` says whether a clip has media (for Offline media
// only). `names` are the names already in the bin, for the .new.<nn> numbers.
using DecomposeLookup = std::function<std::optional<BinItem>(const QString& binId, const QString& clipId)>;
DecomposeResult decompose(BinItem& sequence, const DecomposeLookup& lookup, const std::function<bool(const BinItem&)>& online,
                          const DecomposeOptions& options, const QStringList& names);

// Clip > Modify > Modify Pulldown Phase (p.127): the pulldown phase of an NTSC film transfer's video frame, A, B, X, C or
// D, from its 30 fps timecode (in frames) and `zero`, the phase of timecodes ending in 0 or 5 ("The A-frame pulldown
// coincides with timecode ending in 0 and 5", p.126): the phases run A B X C D over five video frames.
QChar pulldownPhaseAt(std::int64_t frame30, QChar zero);  // frame30: a 30 fps timecode's frames field is enough
// The clip's Pullin from its start ("TC 30" when the bin has it, else Start for a clip at 29.97 or 30 fps). False, the
// clip unchanged, for a clip without a 30 fps timecode or starting on an X frame ("If the pullin for the clip is the X
// frame, you need to modify the timecode", p.210).
bool setPulldownPhase(BinItem& clip, QChar zero);

} // namespace lumenis::model
