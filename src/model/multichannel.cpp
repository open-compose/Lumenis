#include "lumenis/model/multichannel.h"

#include "lumenis/model/adaptive_channels.h"

#include <QObject>
#include <QRegularExpression>

#include <algorithm>

// Multichannel audio tracks (multichannel.h).
namespace lumenis::model {

int channelCount(AudioFormat format) {
    switch (format) {
    case AudioFormat::Mono: return 1;
    case AudioFormat::Stereo: return 2;
    case AudioFormat::Surround51: return 6;
    case AudioFormat::Surround71: return 8;
    case AudioFormat::Adaptive: return 1;
    }
    return 1;
}

int segmentChannels(const Track& track, const Segment& segment) {
    if (track.format != AudioFormat::Adaptive) return channelCount(track.format);
    return std::clamp(segment.channels, 1, kMaxAdaptiveChannels);
}

int trackChannels(const Track& track) {
    if (track.format != AudioFormat::Adaptive) return channelCount(track.format);
    int n = 1;
    for (const Segment& s : track.segments) {
        if (!s.isFiller()) n = std::max(n, segmentChannels(track, s));
    }
    return n;
}

double channelGain(const Segment& segment, int channel) {
    return segment.channelGains.value(channel, segment.gain);
}

bool hasChannelGains(const Segment& segment) {
    for (double g : segment.channelGains) {
        if (g != segment.channelGains.first()) return true;
    }
    return false;
}

void setChannelGain(Segment& segment, int channel, int channels, double db) {
    if (channel < 0 || channel >= channels) return;
    if (segment.channelGains.isEmpty()) segment.channelGains = QList<double>(channels, segment.gain);
    segment.channelGains.resize(channels, segment.gain);
    segment.channelGains[channel] = clampGain(db);
    // All alike again: one gain for the clip.
    if (!hasChannelGains(segment)) {
        segment.gain = segment.channelGains.first();
        segment.channelGains.clear();
    }
}

QString formatName(AudioFormat format) {
    switch (format) {
    case AudioFormat::Mono: return QStringLiteral("Mono");
    case AudioFormat::Stereo: return QStringLiteral("Stereo");
    case AudioFormat::Surround51: return QStringLiteral("5.1");
    case AudioFormat::Surround71: return QStringLiteral("7.1");
    case AudioFormat::Adaptive: return QStringLiteral("Adaptive");
    }
    return {};
}

std::optional<AudioFormat> formatFromName(const QString& name) {
    for (AudioFormat f : {AudioFormat::Mono, AudioFormat::Stereo, AudioFormat::Surround51, AudioFormat::Surround71, AudioFormat::Adaptive}) {
        if (formatName(f).compare(name.trimmed(), Qt::CaseInsensitive) == 0) return f;
    }
    return std::nullopt;
}

QString trackFormatsText(const QList<ChannelGroup>& groups) {
    QStringList parts;
    for (const ChannelGroup& g : groups) {
        QString channels;
        for (int k = 0; k < g.channels(); ++k) channels += QStringLiteral("A%1").arg(g.first + k);
        parts << formatName(g.format) + QLatin1Char(' ') + channels;
    }
    return parts.join(QStringLiteral("; "));
}

std::optional<QList<ChannelGroup>> parseTrackFormats(const QString& text) {
    QList<ChannelGroup> out;
    static const QRegularExpression group(QStringLiteral(R"(^\s*(Stereo|5\.1|7\.1|Adaptive)\s+((?:A\d+)+)\s*$)"),
                                          QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression channel(QStringLiteral(R"(A(\d+))"), QRegularExpression::CaseInsensitiveOption);
    for (const QString& part : text.split(QLatin1Char(';'), Qt::SkipEmptyParts)) {
        if (part.trimmed().isEmpty()) continue;
        const auto m = group.match(part);
        if (!m.hasMatch()) return std::nullopt;
        ChannelGroup g;
        g.format = *formatFromName(m.captured(1));
        QList<int> numbers;
        for (auto it = channel.globalMatch(m.captured(2)); it.hasNext();) numbers << it.next().captured(1).toInt();
        // An Adaptive group holds 1 to 16 channels (2026.12 guide p.672); the others their format's.
        if (g.format == AudioFormat::Adaptive) {
            if (numbers.isEmpty() || numbers.size() > kMaxAdaptiveChannels) return std::nullopt;
            g.count = static_cast<int>(numbers.size());
        } else if (numbers.size() != channelCount(g.format)) {
            return std::nullopt;
        }
        for (int k = 1; k < numbers.size(); ++k) {
            if (numbers.at(k) != numbers.at(0) + k) return std::nullopt;
        }
        g.first = numbers.first();
        out << g;
    }
    std::sort(out.begin(), out.end(), [](const ChannelGroup& a, const ChannelGroup& b) { return a.first < b.first; });
    return out;
}

QList<ChannelGroup> trackFormatsOf(const BinItem& item) {
    if (item.kind == BinItemKind::Sequence) return {};
    return parseTrackFormats(item.fields.value(QStringLiteral("Track Formats"))).value_or(QList<ChannelGroup>{});
}

int audioChannelsOf(const BinItem& item) {
    int n = 0;
    for (const QString& t : parseTrackList(item.fields.value(QStringLiteral("Tracks")))) {
        if (const auto ref = parseTrackName(t); ref && ref->kind == TrackKind::Audio) n = std::max(n, ref->number);
    }
    if (n == 0 && item.kind == BinItemKind::AudioClip && item.fields.value(QStringLiteral("Tracks")).isEmpty()) n = 2;
    return n;
}

bool setTrackFormats(BinItem& clip, const QList<ChannelGroup>& groups, QString* error) {
    auto failed = [&](const QString& text) {
        if (error) *error = text;
        return false;
    };
    // "You can change the multichannel format of multiple master clips and subclips" (2026.12 guide p.674).
    if (clip.kind != BinItemKind::MasterClip && clip.kind != BinItemKind::AudioClip && clip.kind != BinItemKind::Subclip) {
        return failed(QObject::tr("Track formats can be set on master clips and subclips only."));
    }
    QList<ChannelGroup> sorted;
    for (const ChannelGroup& g : groups) {
        if (g.format != AudioFormat::Mono) sorted << g;
    }
    std::sort(sorted.begin(), sorted.end(), [](const ChannelGroup& a, const ChannelGroup& b) { return a.first < b.first; });
    const int channels = audioChannelsOf(clip);
    int next = 1;
    for (const ChannelGroup& g : sorted) {
        if (g.format == AudioFormat::Adaptive && (g.count < 1 || g.count > kMaxAdaptiveChannels)) {
            return failed(QObject::tr("An Adaptive track holds 1 to %1 channels.").arg(kMaxAdaptiveChannels));
        }
        const int last = g.first + g.channels() - 1;
        if (g.first < next) return failed(QObject::tr("The track formats overlap."));
        if (g.first < 1 || last > channels) {
            return failed(QObject::tr("%1 has no A%2.").arg(clip.name).arg(std::max(last, g.first)));
        }
        if (g.format == AudioFormat::Stereo && g.first % 2 == 0) {
            return failed(QObject::tr("A stereo track pairs an odd track with the next one."));
        }
        next = last + 1;
    }
    if (sorted.isEmpty()) {
        clip.fields.remove(QStringLiteral("Track Formats"));
    } else {
        clip.fields.insert(QStringLiteral("Track Formats"), trackFormatsText(sorted));
    }
    return true;
}

QList<ChannelGroup> channelLayout(QList<ChannelGroup> groups, int channels) {
    std::sort(groups.begin(), groups.end(), [](const ChannelGroup& a, const ChannelGroup& b) { return a.first < b.first; });
    QList<ChannelGroup> out;
    int next = 1;
    for (const ChannelGroup& g : groups) {
        const int last = g.first + g.channels() - 1;
        if (g.first < next || g.first < 1 || last > channels) continue;
        for (; next < g.first; ++next) out << ChannelGroup{AudioFormat::Mono, next, 0};
        out << (g.format == AudioFormat::Mono ? ChannelGroup{AudioFormat::Mono, g.first, 0} : g);
        next = last + 1;
    }
    for (; next <= channels; ++next) out << ChannelGroup{AudioFormat::Mono, next, 0};
    return out;
}

std::optional<QList<ChannelGroup>> setGroupAt(const QList<ChannelGroup>& layout, int channels, int first, AudioFormat format,
                                              int count) {
    ChannelGroup g{format, first, format == AudioFormat::Adaptive ? count : 0};
    const int last = first + g.channels() - 1;
    if (first < 1 || last > channels || (format == AudioFormat::Adaptive && (count < 1 || count > kMaxAdaptiveChannels))) {
        return std::nullopt;
    }
    if (format == AudioFormat::Stereo && first % 2 == 0) return std::nullopt;
    QList<ChannelGroup> out;
    for (const ChannelGroup& o : channelLayout(layout, channels)) {
        const int oLast = o.first + o.channels() - 1;
        if (oLast < first || o.first > last) {
            out << o;
            continue;
        }
        // The group's channels outside the new one become mono.
        for (int c = o.first; c <= oLast; ++c) {
            if (c < first || c > last) out << ChannelGroup{AudioFormat::Mono, c, 0};
        }
    }
    out << g;
    return channelLayout(out, channels);
}

QList<ChannelGroup> toggleChannel(const QList<ChannelGroup>& layout, int channels, int channel) {
    QList<ChannelGroup> groups = channelLayout(layout, channels);
    for (qsizetype i = 0; i < groups.size(); ++i) {
        const ChannelGroup g = groups.at(i);
        const int last = g.first + g.channels() - 1;
        if (channel < g.first || channel > last) continue;
        if (g.format == AudioFormat::Adaptive) {
            // Off: the channel leaves the group, which splits around it.
            groups.removeAt(i);
            if (channel > g.first) groups << ChannelGroup{AudioFormat::Adaptive, g.first, channel - g.first};
            groups << ChannelGroup{AudioFormat::Mono, channel, 0};
            if (channel < last) groups << ChannelGroup{AudioFormat::Adaptive, channel + 1, last - channel};
        } else if (g.format == AudioFormat::Mono && i > 0 && groups.at(i - 1).format == AudioFormat::Adaptive &&
                   groups.at(i - 1).count < kMaxAdaptiveChannels) {
            // On: a mono channel just after an Adaptive group joins it.
            groups[i - 1].count += 1;
            groups.removeAt(i);
        }
        break;
    }
    return channelLayout(groups, channels);
}

std::optional<QList<ChannelGroup>> layoutForClip(const QList<ChannelGroup>& layout, int clipChannels) {
    QList<ChannelGroup> out;
    for (ChannelGroup g : layout) {
        if (g.first > clipChannels) continue;
        const int last = g.first + g.channels() - 1;
        if (last > clipChannels) {
            if (g.format != AudioFormat::Adaptive) return std::nullopt;
            g.count = clipChannels - g.first + 1; // an Adaptive group takes the channels the clip has
        }
        out << g;
    }
    return out;
}

QList<SourceAudioTrack> sourceAudioTracks(const BinItem& item) {
    QList<SourceAudioTrack> out;
    if (item.kind == BinItemKind::Sequence) {
        const Sequence seq = Sequence::fromItem(item);
        for (const Track& t : seq.tracks()) {
            if (t.kind == TrackKind::Audio) out.append({t.name(), t.format, t.number, trackChannels(t)});
        }
        return out;
    }
    QList<ChannelGroup> groups = trackFormatsOf(item);
    int channel = 1;
    int number = 1;
    const int channels = audioChannelsOf(item);
    while (channel <= channels) {
        const auto g = std::find_if(groups.begin(), groups.end(), [&](const ChannelGroup& x) { return x.first == channel; });
        if (g != groups.end() && g->first + g->channels() - 1 <= channels) {
            out.append({trackName(TrackKind::Audio, number), g->format, channel, g->channels()});
            channel += g->channels();
        } else {
            out.append({trackName(TrackKind::Audio, number), AudioFormat::Mono, channel, 1});
            ++channel;
        }
        ++number;
    }
    return out;
}

AudioFormat sourceFormat(const BinItem& item, const QString& sourceTrack) {
    for (const SourceAudioTrack& t : sourceAudioTracks(item)) {
        if (t.name == sourceTrack) return t.format;
    }
    return AudioFormat::Mono;
}

int sourceChannelCount(const BinItem& item, const QString& sourceTrack) {
    for (const SourceAudioTrack& t : sourceAudioTracks(item)) {
        if (t.name == sourceTrack) return std::max(1, t.channels);
    }
    return 1;
}

bool formatsFit(AudioFormat source, AudioFormat record) {
    return source == record || record == AudioFormat::Adaptive;
}

QString sourceChannel(const BinItem& item, const QString& sourceTrack) {
    if (item.kind == BinItemKind::Sequence) return sourceTrack;
    for (const SourceAudioTrack& t : sourceAudioTracks(item)) {
        if (t.name == sourceTrack) return trackName(TrackKind::Audio, t.first);
    }
    return sourceTrack;
}

namespace {

// The channel `k` after a segment's first channel: "A1" and 1 give "A2".
QString nextChannel(const QString& first, int k) {
    const auto ref = parseTrackName(first);
    if (!ref || ref->kind != TrackKind::Audio) return first;
    return trackName(TrackKind::Audio, ref->number + k);
}

} // namespace

bool splitToMono(Sequence& sequence, const QString& name, QString* error) {
    auto failed = [&](const QString& text) {
        if (error) *error = text;
        return false;
    };
    const Track* found = sequence.track(name);
    if (!found || found->kind != TrackKind::Audio) return failed(QObject::tr("%1 is not an audio track.").arg(name));
    // An Adaptive track splits into as many tracks as its widest clip has channels, even one (ours: it becomes a mono
    // track).
    const bool adaptive = found->format == AudioFormat::Adaptive;
    const int n = adaptive ? trackChannels(*found) : channelCount(found->format);
    if (n < 2 && !adaptive) return failed(QObject::tr("%1 is already a mono track.").arg(name));
    const Track original = *found;
    // Room for the new tracks: the audio tracks after it move down.
    int highest = 0;
    for (const Track& t : sequence.tracks()) {
        if (t.kind == TrackKind::Audio) highest = std::max(highest, t.number);
    }
    if (highest + n - 1 > kMaxTracks) return failed(QObject::tr("Splitting %1 would make more than %2 audio tracks.").arg(name).arg(kMaxTracks));
    // Rebuild the audio tracks in order.
    QList<Track> audio;
    for (const Track& t : sequence.tracks()) {
        if (t.kind == TrackKind::Audio) audio << t;
    }
    for (const Track& t : audio) sequence.removeTrack(t.name());
    int number = 1;
    for (const Track& t : audio) {
        if (t.number != original.number) {
            Track moved = t;
            moved.number = number++;
            sequence.restoreTrack(moved);
            continue;
        }
        for (int k = 0; k < n; ++k) {
            Track mono;
            mono.kind = TrackKind::Audio;
            mono.number = number++;
            mono.format = AudioFormat::Mono;
            mono.locked = original.locked;
            mono.syncLocked = original.syncLocked;
            // "Using Split Tracks to Mono on a multichannel audio track also designates the created LFE
            // track as LFE only" (p.710): the last channel of a 5.1 or 7.1 track (Pro Tools order).
            mono.lfeOnly = (original.format == AudioFormat::Surround51 || original.format == AudioFormat::Surround71) && k == n - 1;
            // An Adaptive track's channels are each the mono segment they are (channelSegment: the channel's own clip
            // gain and AudioSuite effect and render), filler where a clip has fewer; its pans stay, and its inserts,
            // mono already, stay on each (ours: the guide's split is for speaker-mapped tracks).
            if (adaptive) {
                for (const Segment& s : original.segments) mono.segments << channelSegment(s, k);
                mono.inserts = original.inserts;
                mono.inactive = original.inactive;
                sequence.restoreTrack(mono);
                continue;
            }
            // "Removes stereo track effects such as Audio Track Effect plug-in effects" (p.735).
            mono.segments = original.segments;
            for (Segment& s : mono.segments) {
                if (s.isFiller()) continue;
                s.sourceTrack = nextChannel(s.sourceTrack, k);
                // "Converts stereo AudioSuite plug-in effects to mono effects ... Clears rendered
                // effects" (p.735).
                if (s.audioSuite) {
                    s.audioSuite->rendered.clear();
                    s.audioSuite->renderedKey.clear();
                }
                // "Panning odd-numbered tracks to the left and even-numbered tracks to the right".
                s.pan = mono.number % 2 == 1 ? -kPanMax : kPanMax;
                s.panKeys.clear();
                s.surround.clear(); // a stereo segment's pans were for both channels
                s.surroundKeys.clear();
            }
            sequence.restoreTrack(mono);
        }
    }
    return true;
}

int splitAllToMono(Sequence& sequence, QString* error) {
    Sequence work = sequence;
    int split = 0;
    // Top to bottom; each split renumbers the tracks below, so look again from the start.
    for (bool again = true; again;) {
        again = false;
        for (const Track& t : work.tracks()) {
            if (t.kind != TrackKind::Audio || (channelCount(t.format) < 2 && t.format != AudioFormat::Adaptive)) continue;
            if (!splitToMono(work, t.name(), error)) return 0;
            ++split;
            again = true;
            break;
        }
    }
    if (split == 0) {
        if (error) *error = QObject::tr("There are no multichannel tracks to split.");
        return 0;
    }
    sequence = work;
    return split;
}

Sequence adaptiveAsMono(Sequence sequence) {
    // Top to bottom; each split moves the tracks below, so look again from the start.
    for (bool again = true; again;) {
        again = false;
        for (const Track& t : sequence.tracks()) {
            if (t.kind != TrackKind::Audio || t.format != AudioFormat::Adaptive) continue;
            again = splitToMono(sequence, t.name());
            break;
        }
    }
    return sequence;
}

} // namespace lumenis::model
