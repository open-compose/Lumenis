#pragma once

#include "lumenis/model/bin.h"
#include "lumenis/model/sequence.h"

#include <QList>
#include <QString>

#include <optional>

// AutoSequence (Bin > AutoSequence, Clip > AutoSequence; Editing Guide p.499-500;
// docs/spec/autosequence.md): a sequence built from clips by their source timecode, "with filler
// where gaps in audio or video exist", or without filler in ascending timecode order (Alt). Clips with
// different Camera values go on separate tracks (p.499).
// The AutoSequence dialog's options (2026.12 guide p.499, What's New 2026.12 p.14-15) and Spot to Timecode (2026.12
// guide p.497-498): clips placed at their source timecode in the sequence in the Record monitor.
namespace lumenis::model {

// "Other TC": "Auxiliary TC1 through Auxiliary TC5, Aux TC24, Film TC, and Sound TC" (2026.12 guide p.499), as the bin
// headings that hold them.
const QStringList& otherTimecodeHeadings();
// A clip's frame 0 by a timecode heading ("Start" or one of otherTimecodeHeadings()), read at the clip's edit rate;
// nothing when the clip has no valid timecode there. Start is model::startFrameOf: 00:00:00:00 for a clip without one,
// a sequence's default start for a sequence.
std::optional<std::int64_t> clipTimecode(const BinItem& clip, const QString& heading);

// The AutoSequence dialog (What's New 2026.12 p.14-15). "Sequence Clips Using":
struct AutoSequenceOptions {
    enum class Using {
        StartTimecode, // "Places clips according to their start timecode"
        OtherTimecode, // "according to the timecode you choose from the menu"
        Sequenced,     // "Places clips one after another, in the order you choose from the menu"
    };
    // "Current sort order, Name Ascending, or Name Descending": Current is the order the clips are given in.
    enum class Order { Current, NameAscending, NameDescending };
    Using placeBy = Using::StartTimecode;
    QString otherTimecode = QStringLiteral("Auxiliary TC1");
    Order order = Order::Current;
    // "Select Separate by Camera to place clips from each camera on separate tracks". On by default (ours, as Spot to
    // Timecode's, which the guide gives).
    bool separateByCamera = true;
    // Alt: "a sequence without gaps by placing the clips in ascending timecode order" (p.499 step 7).
    bool noFiller = false;
};

struct AutoSequenceResult {
    Sequence sequence;
    std::int64_t start = 0; // the sequence's starting timecode, in frames: the earliest clip's
    QString name;           // "Synchronized sequences are named from the Tape Name column ... and the
                            // Source File column for file-based media" (p.499), without the number
    QStringList dropped;    // related clips left out (a subclip of another clip chosen)
    QStringList skipped;    // clips without the chosen timecode ("Those clips will be ignored", What's New p.15)
    QString error;          // why there is no sequence
    bool ok() const { return error.isEmpty(); }
};

// The clips are master clips, subclips and audio clips (others are left out). `binId` is where they
// are, for the segments. With `noFiller` the clips of each track follow one another without gaps.
// "If you select two unrelated clips with overlapping timecodes, a message box indicates you cannot do
// this operation. If the clips are related (for example, one clip is a subclip of the other master
// clip), then one of the clips is selected automatically" (p.499): the master, or of two subclips of
// one master the longer.
// Sequenced: "the sequence starts at 00:00:00:00. Otherwise, the sequence starts at the timecode of the first clip"
// (2026.12 guide p.499); overlaps do not matter there, and every clip has a place.
AutoSequenceResult autoSequence(const QList<BinItem>& clips, const QString& binId, const AutoSequenceOptions& options);
// By Start timecode with Separate by Camera, with or without filler.
AutoSequenceResult autoSequence(const QList<BinItem>& clips, const QString& binId, bool noFiller);

// Spot to Timecode (2026.12 guide p.497-498; What's New 2026.12 p.15). "Spot Clips Using": Start Timecode, or Other TC
// (`timecode` is "Start" or one of otherTimecodeHeadings()).
struct SpotOptions {
    QString timecode = QStringLiteral("Start");
    bool separateByCamera = true; // "By default, Start Timecode and Separate by Camera are selected"
    bool newTracks = false;       // "Create New Tracks is not selected"
};
// One clip or sequence to spot: its bin and the frames to take, [in, out) from its first frame. "When using Spot to
// Timecode from the bin, Source In and Out Marks will be ignored, but will be respected when using Spot to Timecode
// from the Source monitor" (p.497): the caller passes the whole clip or the marked frames.
struct SpotSource {
    BinItem item;
    QString binId;
    std::int64_t in = 0;
    std::int64_t out = -1; // exclusive; -1 for the clip's end
};
struct SpotResult {
    int placed = 0;          // clips placed
    QStringList skipped;     // names of clips without the timecode
    QStringList outside;     // names of clips with nothing inside the sequence's range or the record marks
    QStringList tracks;      // record tracks changed
    QString error;
    bool ok() const { return error.isEmpty(); }
};
// Overwrites each clip into `sequence` at its timecode less `sequenceStart` (the sequence's Start, in frames at the
// sequence's rate, which the clips are taken to share). "Spot to Timecode takes track selection into consideration
// when adding clips to the Timeline. If there are not enough tracks, new tracks will be created as necessary" (p.497):
// each kind's tracks are filled from `selectedTracks` (the Track Selector's record tracks, unlocked ones only), then
// with new tracks after the last; with `newTracks` (Create New Tracks, or Alt) only new tracks are used. Camera groups
// (with separateByCamera) and clips that overlap in one group get tracks of their own (ours: the guide only says
// "placing clips with matching Camera values on the same track"). "Marks on the Record side will be taken into
// consideration" (p.497): with `recordIn`/`recordOut` (inclusive) only what falls between them is added (ours); material
// before the sequence's start is left out too.
SpotResult spotToTimecode(Sequence& sequence, std::int64_t sequenceStart, const QList<SpotSource>& sources,
                          const SpotOptions& options, const QStringList& selectedTracks,
                          std::optional<std::int64_t> recordIn = std::nullopt, std::optional<std::int64_t> recordOut = std::nullopt);

} // namespace lumenis::model
