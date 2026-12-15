#include "lumenis/model/auto_sequence.h"

#include "lumenis/model/multichannel.h"

#include <QMap>

#include <algorithm>
#include <limits>

// AutoSequence (auto_sequence.h). Each clip is placed whole at its Start timecode less the earliest
// one's; Camera groups get their own video and audio tracks after the groups before them (ours: the
// guide says only that matching values go "on the same track", p.499).

namespace lumenis::model {

namespace {

struct Placed {
    const BinItem* item = nullptr;
    std::int64_t start = 0;
    std::int64_t end = 0; // exclusive
};

bool usable(const BinItem& item) {
    return item.kind == BinItemKind::MasterClip || item.kind == BinItemKind::Subclip || item.kind == BinItemKind::AudioClip;
}

// The master clip a subclip refers to, if any.
std::optional<MobId> masterOf(const BinItem& item) {
    for (const ClipSource& s : item.sources) {
        if (s.kind == ClipSource::Kind::Clip) return s.mob;
    }
    return std::nullopt;
}

// One of two related clips, or nothing when they are unrelated.
const Placed* related(const Placed& a, const Placed& b) {
    const auto ma = masterOf(*a.item);
    const auto mb = masterOf(*b.item);
    if (ma && *ma == b.item->mobId) return &b;
    if (mb && *mb == a.item->mobId) return &a;
    if (ma && mb && *ma == *mb) return (a.end - a.start) >= (b.end - b.start) ? &a : &b;
    return nullptr;
}

} // namespace

const QStringList& otherTimecodeHeadings() {
    static const QStringList headings = [] {
        QStringList h;
        for (int i = 1; i <= 5; ++i) h << QStringLiteral("Auxiliary TC%1").arg(i);
        h << QStringLiteral("Aux TC 24") << QStringLiteral("Film TC") << QStringLiteral("Sound TC");
        return h;
    }();
    return headings;
}

std::optional<std::int64_t> clipTimecode(const BinItem& clip, const QString& heading) {
    if (heading == QLatin1String("Start")) return startFrameOf(clip);
    const QString text = clip.fields.value(heading).trimmed();
    if (text.isEmpty()) return std::nullopt;
    return timecodeFrames(text, clip.editRate);
}

AutoSequenceResult autoSequence(const QList<BinItem>& clips, const QString& binId, bool noFiller) {
    AutoSequenceOptions options;
    options.noFiller = noFiller;
    return autoSequence(clips, binId, options);
}

AutoSequenceResult autoSequence(const QList<BinItem>& clips, const QString& binId, const AutoSequenceOptions& options) {
    using Using = AutoSequenceOptions::Using;
    AutoSequenceResult out;
    const bool sequenced = options.placeBy == Using::Sequenced;
    QList<Placed> placed;
    for (const BinItem& c : clips) {
        if (!usable(c) || c.durationFrames <= 0) continue;
        std::int64_t start = 0;
        if (options.placeBy == Using::OtherTimecode) {
            const auto tc = clipTimecode(c, options.otherTimecode);
            if (!tc) {
                out.skipped << c.name;
                continue;
            }
            start = *tc;
        } else if (!sequenced) {
            start = timecodeFrames(c.fields.value(QStringLiteral("Start")), c.editRate).value_or(0);
        }
        placed.append({&c, start, start + c.durationFrames});
    }
    if (placed.isEmpty()) {
        out.error = out.skipped.isEmpty()
                        ? QStringLiteral("Select master clips, subclips or audio clips to AutoSequence.")
                        : QStringLiteral("None of the selected clips has a valid %1.").arg(options.otherTimecode);
        return out;
    }
    if (sequenced && options.order != AutoSequenceOptions::Order::Current) {
        const bool ascending = options.order == AutoSequenceOptions::Order::NameAscending;
        std::stable_sort(placed.begin(), placed.end(), [ascending](const Placed& a, const Placed& b) {
            const int c = QString::localeAwareCompare(a.item->name, b.item->name);
            return ascending ? c < 0 : c > 0;
        });
    }
    // Camera groups, in the order of their values; clips without one form the first.
    QMap<QString, QList<Placed>> groups;
    for (const Placed& p : placed) {
        groups[options.separateByCamera ? p.item->fields.value(QStringLiteral("Camera")).trimmed() : QString()] << p;
    }
    for (auto it = groups.begin(); it != groups.end() && !sequenced; ++it) {
        QList<Placed>& g = it.value();
        std::stable_sort(g.begin(), g.end(), [](const Placed& a, const Placed& b) { return a.start < b.start; });
        // Overlaps: related clips keep one; unrelated ones are refused.
        for (int i = 0; i + 1 < g.size();) {
            const Placed& a = g.at(i);
            const Placed& b = g.at(i + 1);
            if (b.start >= a.end) {
                ++i;
                continue;
            }
            const Placed* keep = related(a, b);
            if (!keep) {
                out.error = QStringLiteral("%1 and %2 overlap: AutoSequence cannot place unrelated clips with overlapping timecodes.")
                                .arg(a.item->name, b.item->name);
                return out;
            }
            const int drop = keep == &a ? i + 1 : i;
            out.dropped << g.at(drop).item->name;
            g.removeAt(drop);
        }
    }
    out.start = std::numeric_limits<std::int64_t>::max();
    for (const auto& g : groups) {
        for (const Placed& p : g) out.start = std::min(out.start, p.start);
    }
    const BinItem& first = sequenced ? *placed.first().item : *groups.first().first().item;
    out.name = first.fields.value(QStringLiteral("Tape"));
    if (out.name.isEmpty()) out.name = first.fields.value(QStringLiteral("Source File"));
    if (out.name.isEmpty()) out.name = first.name;
    const bool oneAfterAnother = options.noFiller || sequenced;
    Sequence seq;
    int videoOffset = 0;
    int audioOffset = 0;
    for (const auto& g : groups) {
        int videoCount = 0;
        int audioCount = 0;
        std::int64_t next = 0; // without filler: where the next clip goes
        for (const Placed& p : g) {
            const std::int64_t at = oneAfterAnother ? next : p.start - out.start;
            next = at + (p.end - p.start);
            for (const QString& track : sourceTracksOf(*p.item)) {
                const auto ref = parseTrackName(track);
                if (!ref || ref->kind == TrackKind::Data) continue;
                const bool video = ref->kind == TrackKind::Video;
                const int number = ref->number + (video ? videoOffset : audioOffset);
                (video ? videoCount : audioCount) = std::max(video ? videoCount : audioCount, ref->number);
                const QString to = trackName(ref->kind, number);
                if (!seq.ensureTrack(to, sourceFormat(*p.item, track))) continue;
                Segment s;
                s.binId = binId;
                s.clipId = p.item->id;
                s.sourceMob = p.item->mobId;
                s.name = p.item->name;
                s.sourceTrack = sourceChannel(*p.item, track);
                s.sourceIn = 0;
                s.length = p.end - p.start;
                seq.overwrite(to, at, {s});
            }
        }
        videoOffset += videoCount;
        audioOffset += audioCount;
    }
    // "When you choose Sequenced, the sequence starts at 00:00:00:00" (What's New 2026.12 p.15).
    if (sequenced) out.start = 0;
    out.sequence = seq;
    return out;
}

namespace {

// A clip placed by Spot to Timecode: source frames [in, in + length) at record frame `at`.
struct Spot {
    const SpotSource* source = nullptr;
    std::int64_t in = 0;
    std::int64_t at = 0;
    std::int64_t length = 0;
    int lane = 0; // tracks of its own within its Camera group, for overlaps
};

std::int64_t sourceLength(const BinItem& item) {
    if (item.kind == BinItemKind::Sequence) return Sequence::fromItem(item).duration();
    return item.durationFrames;
}

} // namespace

SpotResult spotToTimecode(Sequence& sequence, std::int64_t sequenceStart, const QList<SpotSource>& sources,
                          const SpotOptions& options, const QStringList& selectedTracks,
                          std::optional<std::int64_t> recordIn, std::optional<std::int64_t> recordOut) {
    SpotResult out;
    // Camera groups (as AutoSequence's), each a list of spots.
    QMap<QString, QList<Spot>> groups;
    for (const SpotSource& src : sources) {
        const BinItem& item = src.item;
        if (!usable(item) && item.kind != BinItemKind::Sequence) continue;
        const auto tc = clipTimecode(item, options.timecode);
        if (!tc) {
            out.skipped << item.name;
            continue;
        }
        const std::int64_t length = sourceLength(item);
        std::int64_t in = std::clamp<std::int64_t>(src.in, 0, length);
        std::int64_t end = src.out < 0 ? length : std::clamp<std::int64_t>(src.out, in, length);
        // Where the frame `in` goes, then what lies before the sequence's start or outside the record marks is cut off.
        std::int64_t at = *tc + in - sequenceStart;
        const std::int64_t low = std::max<std::int64_t>(recordIn.value_or(0), 0);
        if (at < low) {
            in += low - at;
            at = low;
        }
        if (recordOut) end = std::min(end, in + (*recordOut + 1 - at));
        if (end <= in) {
            out.outside << item.name;
            continue;
        }
        const QString camera = options.separateByCamera ? item.fields.value(QStringLiteral("Camera")).trimmed() : QString();
        groups[camera] << Spot{&src, in, at, end - in, 0};
    }
    if (groups.isEmpty()) {
        if (!out.skipped.isEmpty()) {
            out.error = QStringLiteral("None of the selected clips has a valid %1.").arg(options.timecode);
        } else if (!out.outside.isEmpty()) {
            out.error = QStringLiteral("The clips' timecodes fall outside the sequence or its marks.");
        } else {
            out.error = QStringLiteral("Select clips or sequences to spot.");
        }
        return out;
    }
    // The record tracks of each kind, in order: the selected unlocked ones (unless only new tracks are wanted), then new
    // ones after the sequence's last.
    auto targets = [&](TrackKind kind) {
        QStringList list;
        if (!options.newTracks) {
            for (const QString& name : selectedTracks) {
                const auto ref = parseTrackName(name);
                const Track* t = sequence.track(name);
                if (ref && ref->kind == kind && t && !t->locked) list << name;
            }
        }
        return list;
    };
    QStringList videoTargets = targets(TrackKind::Video);
    QStringList audioTargets = targets(TrackKind::Audio);
    int lastVideo = 0;
    int lastAudio = 0;
    for (const QString& name : sequence.trackNames()) {
        if (const auto ref = parseTrackName(name)) {
            if (ref->kind == TrackKind::Video) lastVideo = std::max(lastVideo, ref->number);
            if (ref->kind == TrackKind::Audio) lastAudio = std::max(lastAudio, ref->number);
        }
    }
    // The record track for slot `slot` of a kind, adding new tracks as the list runs out.
    auto target = [&](TrackKind kind, int slot) {
        QStringList& list = kind == TrackKind::Video ? videoTargets : audioTargets;
        int& last = kind == TrackKind::Video ? lastVideo : lastAudio;
        while (list.size() <= slot) list << trackName(kind, ++last);
        return list.at(slot);
    };
    int videoSlot = 0;
    int audioSlot = 0;
    for (auto it = groups.begin(); it != groups.end(); ++it) {
        QList<Spot>& g = it.value();
        std::stable_sort(g.begin(), g.end(), [](const Spot& a, const Spot& b) { return a.at < b.at; });
        // Lanes: each clip in the first lane whose last clip ends before it starts.
        QList<std::int64_t> laneEnds;
        for (Spot& s : g) {
            int lane = 0;
            while (lane < laneEnds.size() && laneEnds.at(lane) > s.at) ++lane;
            if (lane == laneEnds.size()) laneEnds << 0;
            laneEnds[lane] = s.at + s.length;
            s.lane = lane;
        }
        for (int lane = 0; lane < laneEnds.size(); ++lane) {
            // The lane's tracks: as many of each kind as its clips' highest track numbers.
            int videoCount = 0;
            int audioCount = 0;
            for (const Spot& s : g) {
                if (s.lane != lane) continue;
                for (const QString& track : sourceTracksOf(s.source->item)) {
                    const auto ref = parseTrackName(track);
                    if (!ref || ref->kind == TrackKind::Data) continue;
                    int& count = ref->kind == TrackKind::Video ? videoCount : audioCount;
                    count = std::max(count, ref->number);
                }
            }
            for (const Spot& s : g) {
                if (s.lane != lane) continue;
                const BinItem& item = s.source->item;
                TrackPatch patch;
                const QStringList tracks = sourceTracksOf(item);
                patch.setSourceTracks(tracks);
                for (const QString& track : tracks) {
                    const auto ref = parseTrackName(track);
                    if (!ref || ref->kind == TrackKind::Data) {
                        patch.setSourceSelected(track, false);
                        continue;
                    }
                    const bool video = ref->kind == TrackKind::Video;
                    QString to = target(ref->kind, (video ? videoSlot : audioSlot) + ref->number - 1);
                    // A track of another audio format takes a new track instead ("you can only patch multichannel audio
                    // tracks to multichannel audio tracks, or mono tracks to mono tracks", p.629).
                    const AudioFormat format = sourceFormat(item, track);
                    if (const Track* t = sequence.track(to); t && !video && t->format != format) {
                        to = trackName(TrackKind::Audio, ++lastAudio);
                    }
                    sequence.ensureTrack(to, format);
                    patch.patch(track, to);
                }
                EditPlan plan;
                plan.sourceStart = s.in;
                plan.recordStart = s.at;
                plan.length = s.length;
                for (const QString& t : applyEdit(sequence, EditKind::Overwrite, plan, s.source->binId, item, patch)) {
                    if (!out.tracks.contains(t)) out.tracks << t;
                }
                ++out.placed;
            }
            videoSlot += videoCount;
            audioSlot += audioCount;
        }
    }
    return out;
}

} // namespace lumenis::model
