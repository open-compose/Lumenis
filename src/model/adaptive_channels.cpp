// The channels of an Adaptive track's clips as tracks of their own (2026.12 guide p.673; ROADMAP 15.7b): expanding a
// clip or a whole track into mono channel tracks under it, and taking the expansion apart again. The Timeline shows
// the expanded sequence (Timeline::expandChannels, stepIn) and collapses every change before it goes to the bin.
#include "lumenis/model/adaptive_channels.h"

#include "lumenis/model/multichannel.h"

#include <algorithm>
#include <functional>

namespace lumenis::model {

Segment channelSegment(const Segment& segment, int channel) {
    const auto ref = parseTrackName(segment.sourceTrack);
    if (segment.isFiller() || !ref || channel < 0 || channel >= std::max(segment.channels, 1)) {
        return Segment::filler(segment.length);
    }
    Segment out = segment;
    out.sourceTrack = trackName(TrackKind::Audio, ref->number + channel);
    out.channels = 0;
    out.gain = channelGain(segment, channel);
    out.channelGains.clear();
    // Its AudioSuite effect: its own (with its render), else the clip's without a render (a render is one channel's).
    out.channelAudioSuites.clear();
    if (const auto own = segment.channelAudioSuites.value(channel)) {
        out.audioSuite = own;
        if (own->effect.isEmpty()) out.audioSuite.reset();
        if (!out.audioSuite) out.nestedAudioSuites.clear();
    } else if (out.audioSuite) {
        out.audioSuite->rendered.clear();
        out.audioSuite->renderedStream = 0;
        out.audioSuite->renderedChannel = 0;
        out.audioSuite->renderedKey.clear();
    }
    return out;
}

QString ChannelExpansion::channelTrack(int k) const {
    const auto ref = parseTrackName(track);
    return ref ? trackName(TrackKind::Audio, ref->number + k) : QString();
}

bool ChannelExpansion::isChannel(const QString& name) const {
    for (int k = 1; k <= channels; ++k) {
        if (channelTrack(k) == name) return true;
    }
    return false;
}

namespace {

// Moves the audio tracks numbered above `above` by `by` (down the Timeline when positive), keeping their order.
void shiftAudioTracks(Sequence& sequence, int above, int by) {
    QList<Track> moved;
    for (const Track& t : sequence.tracks()) {
        if (t.kind == TrackKind::Audio && t.number > above) moved << t;
    }
    for (const Track& t : moved) sequence.removeTrack(t.name());
    for (Track t : moved) {
        t.number += by;
        sequence.restoreTrack(t);
    }
}

// The expanded sequence: `e.channels` mono tracks under e.track, channel k holding `rows(k)`.
std::optional<std::pair<Sequence, ChannelExpansion>> expand(const Sequence& sequence, ChannelExpansion e,
                                                            const std::function<QList<Segment>(int)>& rows) {
    const auto ref = parseTrackName(e.track);
    const Track* t = sequence.track(e.track);
    if (!ref || !t) return std::nullopt;
    int top = 0;
    for (const Track& o : sequence.tracks()) {
        if (o.kind == TrackKind::Audio) top = std::max(top, o.number);
    }
    if (std::max(top, ref->number) + e.channels > kMaxTracks) return std::nullopt;
    Sequence out = sequence;
    shiftAudioTracks(out, ref->number, e.channels);
    for (const Track& o : out.tracks()) {
        if (o.kind == TrackKind::Audio && o.number > ref->number + e.channels && o.customName.isEmpty()) e.named << o.name();
    }
    for (const QString& name : e.named) {
        Track* o = out.track(name);
        o->customName = trackName(TrackKind::Audio, o->number - e.channels);
    }
    for (int k = 1; k <= e.channels; ++k) {
        Track n;
        n.kind = TrackKind::Audio;
        n.number = ref->number + k;
        n.format = AudioFormat::Mono;
        n.locked = t->locked;
        n.heightStep = t->heightStep;
        n.color = t->color;
        // The Adaptive track's waveform and clip gain display (ours: the channel tracks show what it shows).
        n.showWaveform = t->showWaveform;
        n.showClipVolume = t->showClipVolume;
        // "A1.1", "A1.2" ...: the track and the channel (ours, as nested tracks are "2.1", FX Guide p.221).
        n.customName = QStringLiteral("%1.%2").arg(t->name()).arg(k);
        n.segments = rows(k - 1);
        out.restoreTrack(n);
    }
    // Through JSON, as stored sequences are, so the tracks are tidied.
    out = Sequence::fromJson(out.toJson());
    return std::pair{out, e};
}

// The clip `e` expanded, found again on `track`: at its place, else the first one like it (the same clip and source
// frames, as after a move); -1 when it is gone.
int findClip(const Track& track, const ChannelExpansion& e, std::int64_t* at) {
    std::int64_t pos = 0;
    int found = -1;
    for (int i = 0; i < track.segments.size(); ++i) {
        const Segment& g = track.segments.at(i);
        const bool like = g.clipId == e.segment.clipId && g.sourceTrack == e.segment.sourceTrack && g.sourceIn == e.segment.sourceIn;
        if (!g.isFiller() && (pos == e.start || (found < 0 && like))) {
            found = i;
            *at = pos;
            if (pos == e.start) break;
        }
        pos += g.length;
    }
    return found;
}

// A channel's own AudioSuite effect that says no more than the clip's does (the clip's effect, unrendered; none where the
// clip has none) goes back to following the clip, and an empty list stays empty: one sequence, however it was made.
void tidyChannelAudioSuites(Segment& g) {
    for (qsizetype k = 0; k < g.channelAudioSuites.size(); ++k) {
        auto& own = g.channelAudioSuites[k];
        if (!own) continue;
        std::optional<AudioSuiteEffect> clip = g.audioSuite;
        if (clip) {
            clip->rendered.clear();
            clip->renderedStream = 0;
            clip->renderedChannel = 0;
            clip->renderedKey.clear();
        }
        if ((own->effect.isEmpty() && !g.audioSuite) || (clip && *own == *clip)) own.reset();
    }
    if (std::all_of(g.channelAudioSuites.cbegin(), g.channelAudioSuites.cend(), [](const auto& e) { return !e; })) {
        g.channelAudioSuites.clear();
    }
}

// A channel's own clip gain or AudioSuite effect set on its channel track (2026.12 guide p.674: "Double-click the clip
// or step into the Adaptive track, and adjust the gain on the desired channel"; What's New 2026.12 p.4) goes into the
// clip's channelGains and channelAudioSuites: each clip shown, still in its place and length, takes what its channel
// tracks changed from what they showed. A gain or effect set on the clip itself in the meantime stays for the channels
// left alone.
void takeChannelSettings(Sequence& expanded, const ChannelExpansion& e) {
    Track* t = expanded.track(e.track);
    if (!t) return;
    // What was shown for the clip at `pos`.
    auto shownAt = [&](std::int64_t pos) -> const Segment* {
        if (!e.whole) return pos == e.start ? &e.segment : nullptr;
        std::int64_t at = 0;
        for (const Segment& c : e.clips) {
            if (at == pos) return &c;
            at += c.length;
        }
        return nullptr;
    };
    std::int64_t pos = 0;
    for (Segment& g : t->segments) {
        const std::int64_t start = pos;
        pos += g.length;
        const Segment* shown = g.isFiller() ? nullptr : shownAt(start);
        if (!shown || shown->length != g.length || shown->clipId != g.clipId) continue;
        const int channels = segmentChannels(*t, g);
        for (int k = 0; k < channels && k < e.channels; ++k) {
            const Track* row = expanded.track(e.channelTrack(k + 1));
            std::int64_t at = 0;
            const int i = row ? row->segmentAt(start, &at) : -1;
            if (i < 0 || at != start) continue;
            const Segment& r = row->segments.at(i);
            if (r.isFiller() || r.length != g.length || r.clipId != g.clipId) continue;
            if (r.gain != channelGain(*shown, k)) setChannelGain(g, k, channels, r.gain);
            // An AudioSuite effect set, changed, removed or rendered on the channel's track is the channel's own (What's
            // New 2026.12 p.4: "added to individual channels inside an Adaptive clip by expanding or stepping-in").
            if (r.audioSuite != channelSegment(*shown, k).audioSuite) {
                g.channelAudioSuites.resize(channels);
                AudioSuiteEffect none;
                g.channelAudioSuites[k] = r.audioSuite ? *r.audioSuite : none;
                tidyChannelAudioSuites(g);
            }
        }
    }
}

QList<QList<Segment>> channelRows(const Sequence& sequence, const ChannelExpansion& e, int channels) {
    QList<QList<Segment>> rows;
    for (int k = 1; k <= channels; ++k) {
        const Track* t = sequence.track(e.channelTrack(k));
        rows << (t ? t->segments : QList<Segment>());
    }
    return rows;
}

} // namespace

std::optional<std::pair<Sequence, ChannelExpansion>> expandChannels(const Sequence& sequence, const QString& track,
                                                                    std::int64_t frame) {
    const Track* t = sequence.track(track);
    if (!t || t->kind != TrackKind::Audio || t->format != AudioFormat::Adaptive) return std::nullopt;
    std::int64_t start = 0;
    const int i = t->segmentAt(frame, &start);
    if (i < 0 || t->segments.at(i).isFiller()) return std::nullopt;
    const Segment& segment = t->segments.at(i);
    ChannelExpansion e;
    e.track = track;
    e.start = start;
    e.length = segment.length;
    e.channels = segmentChannels(*t, segment);
    e.segment = segment;
    return expand(sequence, e, [&](int k) {
        QList<Segment> row;
        if (start > 0) row << Segment::filler(start);
        row << channelSegment(segment, k);
        return row;
    });
}

std::optional<std::pair<Sequence, ChannelExpansion>> expandTrackChannels(const Sequence& sequence, const QString& track) {
    const Track* t = sequence.track(track);
    if (!t || t->kind != TrackKind::Audio || t->format != AudioFormat::Adaptive) return std::nullopt;
    ChannelExpansion e;
    e.track = track;
    e.whole = true;
    e.length = t->length();
    e.clips = t->segments;
    // "The track initially appears as a single-channel track" (p.673): at least one channel track.
    e.channels = trackChannels(*t);
    return expand(sequence, e, [&](int k) {
        QList<Segment> row;
        for (const Segment& g : t->segments) row << channelSegment(g, k);
        return row;
    });
}

Sequence collapseChannels(const Sequence& expanded, std::optional<ChannelExpansion>& expansion) {
    if (!expansion) return expanded;
    const ChannelExpansion e = *expansion;
    const auto ref = parseTrackName(e.track);
    if (!ref) {
        expansion.reset();
        return expanded;
    }
    Sequence out = expanded;
    takeChannelSettings(out, e);
    for (int k = 1; k <= e.channels; ++k) out.removeTrack(e.channelTrack(k));
    for (const QString& name : e.named) {
        if (Track* o = out.track(name)) o->customName.clear();
    }
    shiftAudioTracks(out, ref->number + e.channels, -e.channels);
    // The clip again.
    const Track* t = out.track(e.track);
    if (!t || t->format != AudioFormat::Adaptive) {
        expansion.reset();
        return out;
    }
    ChannelExpansion next = e;
    next.named.clear();
    if (e.whole) {
        next.length = t->length();
        next.clips = t->segments;
    } else {
        std::int64_t at = 0;
        const int i = findClip(*t, e, &at);
        if (i < 0) {
            expansion.reset();
            return out;
        }
        next.start = at;
        next.length = t->segments.at(i).length;
        next.segment = t->segments.at(i);
    }
    expansion = next;
    return out;
}

std::optional<std::pair<Sequence, ChannelExpansion>> expandAgain(const Sequence& sequence, const ChannelExpansion& expansion) {
    if (expansion.whole) return expandTrackChannels(sequence, expansion.track);
    const Track* t = sequence.track(expansion.track);
    if (!t) return std::nullopt;
    std::int64_t at = 0;
    if (findClip(*t, expansion, &at) < 0) return std::nullopt;
    return expandChannels(sequence, expansion.track, at);
}

bool keepsChannels(const Sequence& before, const Sequence& after, const ChannelExpansion& expansion) {
    const Sequence tidy = Sequence::fromJson(after.toJson());
    const QList<QList<Segment>> now = channelRows(tidy, expansion, expansion.channels);
    if (now == channelRows(Sequence::fromJson(before.toJson()), expansion, expansion.channels)) return true;
    // Changed: they must be what the changed clips' channels are.
    std::optional<ChannelExpansion> e = expansion;
    const Sequence collapsed = collapseChannels(tidy, e);
    if (!e) return false;
    const auto again = expandAgain(collapsed, *e);
    if (!again || again->second.channels != expansion.channels) return false;
    return channelRows(again->first, again->second, expansion.channels) == now;
}

} // namespace lumenis::model
