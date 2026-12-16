#pragma once

#include "lumenis/model/sequence.h"

#include <QString>
#include <QStringList>

#include <cstdint>
#include <optional>
#include <utility>

// The channels of an Adaptive track's clips (2026.12 guide p.673, What's New 2026.12 p.3; ROADMAP 15.7b;
// docs/spec/multichannel.md "Adaptive tracks"): "An Adaptive track appears as a single track in the Timeline. You can
// expand an Adaptive clip to view and edit its individual channels, or step into the track for channel-level
// editing ... The channels are displayed as separate tracks." The Timeline shows them as nested tracks are shown
// (lumenis/model/nest.h, expandNest): a sequence with mono tracks under the Adaptive track, one for each channel,
// holding that channel of the clip (a double-click, "beneath the clip") or of every clip on the track (Step In). The
// tracks after them move down to make room. ChannelExpansion says how to take it apart again.
namespace lumenis::model {

// Channel `channel` (0 for the first) of a segment on an Adaptive track as a mono segment: its own source channel
// ("A3" for the second channel of a segment from A2), everything else the segment's. Filler for filler and for a
// channel the segment does not hold.
Segment channelSegment(const Segment& segment, int channel);

struct ChannelExpansion {
    QString track;              // the Adaptive track ("A1")
    bool whole = false;         // Step In: every clip's channels; else the clip at `start`
    std::int64_t start = 0;     // the clip's first frame and length (whole: 0 and the track's length)
    std::int64_t length = 0;
    int channels = 0;           // the channel tracks shown
    Segment segment;            // the clip as expanded, which finds it again after an edit (not whole)
    QList<Segment> clips;       // the track's segments as expanded (whole), whose channels' gains were shown
    QStringList named;          // moved tracks given their old name as customName (they had none)
    bool operator==(const ChannelExpansion&) const = default;
    // The expanded sequence's name for channel `k` (1 for the first), and whether `name` is one.
    QString channelTrack(int k) const;
    bool isChannel(const QString& name) const;
};

// The sequence with the channels of the clip under `frame` on the Adaptive track `track` under it, and how. Nothing
// for another track, filler, or when the tracks would pass kMaxTracks.
std::optional<std::pair<Sequence, ChannelExpansion>> expandChannels(const Sequence& sequence, const QString& track,
                                                                    std::int64_t frame);
// Step In: the channels of every clip on the Adaptive track `track`, as many tracks as its widest clip holds. Nothing
// for another track or when the tracks would pass kMaxTracks.
std::optional<std::pair<Sequence, ChannelExpansion>> expandTrackChannels(const Sequence& sequence, const QString& track);
// The sequence again from an expanded one, perhaps edited: a clip gain set on a channel track goes into its clip's
// channel gains (Segment::channelGains, 15.7c), then the channel tracks go and the moved tracks go back.
// `expansion` follows the clip if an edit moved or trimmed it, and becomes empty when it is gone (or the track is).
Sequence collapseChannels(const Sequence& expanded, std::optional<ChannelExpansion>& expansion);
// The expansion `expansion` made again on `sequence` (the clip followed as collapseChannels does): what the
// Timeline shows after a change.
std::optional<std::pair<Sequence, ChannelExpansion>> expandAgain(const Sequence& sequence, const ChannelExpansion& expansion);

// Whether a change from `before` to `after` (both expanded by `expansion`) may be kept. The channel tracks show the
// clips' channels; they are not material of their own. A change that leaves them as they were, or as the changed clips'
// channels are (a change made to the clip and its channels together, or a channel's own clip gain, which
// collapseChannels keeps), is kept; any other change to them alone is refused.
bool keepsChannels(const Sequence& before, const Sequence& after, const ChannelExpansion& expansion);

} // namespace lumenis::model
