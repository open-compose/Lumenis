#pragma once

#include "lumenis/model/bin.h"
#include "lumenis/model/sequence.h"

#include <QList>
#include <QString>

#include <optional>

// Multichannel audio tracks (Editing Guide p.670-672, p.734-736; docs/spec/multichannel.md): stereo,
// 5.1 and 7.1 tracks that carry several channels in one track.
//
// - A clip's channels are its audio tracks as captured or linked, A1 to An (its Tracks column). Its
//   Track Formats group consecutive channels into multichannel tracks ("Stereo A1A2", p.671). The
//   source tracks a clip offers are these groups and the channels left alone, numbered in order:
//   with "Stereo A1A2", A1 is the stereo pair and A2 the third channel (ours: the guide does not say
//   how the source tracks are numbered).
// - A segment on a multichannel sequence track names its first channel (Segment::sourceTrack, "A1");
//   the track's format says how many channels follow. A clip whose formats change later keeps its
//   segments as they are ("This does not cause a problem with editing, playback, or any other
//   operation", p.671).
// - A multichannel track's channels are in Pro Tools order (L C R Ls Rs Lfe; 7.1: L C R Lss Rss Lsr
//   Rsr Lfe), the default the guide gives for surround (p.685).
namespace lumenis::model {

// Channels in a track of each format: 1, 2, 6 and 8; an Adaptive track 1 ("The track initially appears as a single-channel
// track", 2026.12 guide p.673): its segments' counts are segmentChannels().
int channelCount(AudioFormat format);
// The channels a segment on `track` holds: its own count on an Adaptive track, else the track format's.
int segmentChannels(const Track& track, const Segment& segment);
// The most channels any of the track's segments holds (at least 1): the track's channels for direct outs and inserts.
int trackChannels(const Track& track);
// An Adaptive clip's channel gains (2026.12 guide p.674, Segment::channelGains): channel `channel`'s clip gain (the
// segment's gain when the channels have none of their own); whether they differ, when "the Timeline and Audio Mixer
// display '-- dB' for the clip"; and setting one channel's (out of `channels`), which goes back to a single gain when
// they are all the same again.
double channelGain(const Segment& segment, int channel);
bool hasChannelGains(const Segment& segment);
void setChannelGain(Segment& segment, int channel, int channels, double db);
// "Mono", "Stereo", "5.1", "7.1", "Adaptive": the names the Track Formats column uses.
QString formatName(AudioFormat format);
std::optional<AudioFormat> formatFromName(const QString& name);

// One multichannel group of a clip's channels: its format and first channel (1 for A1).
struct ChannelGroup {
    AudioFormat format = AudioFormat::Stereo;
    int first = 1;
    // An Adaptive group's channels (1 to kMaxAdaptiveChannels); 0 for the other formats, whose format says.
    int count = 0;
    int channels() const { return format == AudioFormat::Adaptive ? count : channelCount(format); }
    bool operator==(const ChannelGroup&) const = default;
};
// The Track Formats column (p.671): "Stereo A1A2", several groups separated by "; " (ours), in
// channel order. Mono channels are not listed.
QString trackFormatsText(const QList<ChannelGroup>& groups);
// Reads it back; nothing for text that is not a list of groups of consecutive channels.
std::optional<QList<ChannelGroup>> parseTrackFormats(const QString& text);
// The clip's groups (its Track Formats field); empty for sequences and clips without one.
QList<ChannelGroup> trackFormatsOf(const BinItem& item);
// How many audio channels a clip has: its Tracks column's audio tracks.
int audioChannelsOf(const BinItem& item);
// Set Multichannel Audio (p.671-672): `groups` as the clip's Track Formats. Groups must not overlap,
// must fit the clip's channels, and stereo groups must start on an odd channel (the Modify dialog's
// format buttons sit under paired tracks, p.671). "You can modify audio formats for master clips
// only" (p.670): master clips and audio clips. False with `error` otherwise, the clip unchanged.
bool setTrackFormats(BinItem& clip, const QList<ChannelGroup>& groups, QString* error = nullptr);

// The Set Multichannel Audio dialog's layout (2026.12 guide p.674-675; What's New 2026.12 p.5-6): every channel 1 to
// `channels` in a group, in order, mono where `groups` (sorted, overlaps and groups past the end left out) has none.
QList<ChannelGroup> channelLayout(QList<ChannelGroup> groups, int channels);
// The layout with a group of `format` (`count` channels for Adaptive) from channel `first`; the groups it overlaps give
// their other channels back as mono. Nothing when it does not fit: past `channels`, an Adaptive count outside 1 to 16,
// or a stereo pair from an even channel.
std::optional<QList<ChannelGroup>> setGroupAt(const QList<ChannelGroup>& layout, int channels, int first, AudioFormat format,
                                              int count = 0);
// A channel's Actions button (What's New p.6's picture): in an Adaptive group, the channel leaves it (mono), the group
// splitting around it; a mono channel just after an Adaptive group joins it. Others are left as they are (ours: the
// guide shows only the button).
QList<ChannelGroup> toggleChannel(const QList<ChannelGroup>& layout, int channels, int channel);
// The layout for a clip of `clipChannels` channels: groups past its end left out, an Adaptive group across its end cut
// to it; nothing when another group crosses the end (the clip does not "support this edit", What's New p.6).
std::optional<QList<ChannelGroup>> layoutForClip(const QList<ChannelGroup>& layout, int clipChannels);

// One source track a clip offers: its name, format and first channel (1 for A1).
struct SourceAudioTrack {
    QString name;
    AudioFormat format = AudioFormat::Mono;
    int first = 1;
    int channels = 1; // how many channels from `first`
};
// A clip's audio source tracks, in order (see above). For a sequence, its audio tracks, each
// standing for itself.
QList<SourceAudioTrack> sourceAudioTracks(const BinItem& item);
// The format of a source track of `item` (a clip's group or a sequence's track); Mono for video, an
// unknown track or a mono channel.
AudioFormat sourceFormat(const BinItem& item, const QString& sourceTrack);
// How many channels a source track of `item` carries (an Adaptive group's count, a format's channels; 1 when unknown).
// A sequence's Adaptive track counts its widest segment.
int sourceChannelCount(const BinItem& item, const QString& sourceTrack);
// Whether a source track of `format` may be edited onto a record track of `record`: the same format, or any format onto
// an Adaptive track ("Adaptive tracks do not require clips to match a fixed track format", 2026.12 guide p.673).
bool formatsFit(AudioFormat source, AudioFormat record);
// What a segment edited from `sourceTrack` of a clip names as its sourceTrack: the first channel
// ("A3"); other tracks, and sequences, keep their name.
QString sourceChannel(const BinItem& item, const QString& sourceTrack);

// Split Track to Mono (p.734-736): the multichannel track `track` becomes a mono track with its first
// channel, and a mono track for each other channel is added below it, the tracks after it
// renumbered. Each new track's segments name their own channel. As the guide lists: the track's
// Audio Track Effects are removed; AudioSuite effects stay but lose their renders; volume
// automation stays; the tracks are panned odd left, even right (their pan automation is dropped,
// ours). Locks are kept. An Adaptive track splits into as many mono tracks as its widest clip has channels, each the
// channel's own segment (channelSegment, lumenis/model/adaptive_channels.h) with its pans, renders and inserts kept
// (ours). False with `error` for a mono track, or when the tracks would pass the limit.
bool splitToMono(Sequence& sequence, const QString& track, QString* error = nullptr);
// Split All Tracks to Mono (p.736): every multichannel track, top to bottom. Returns how many were
// split; on failure nothing changes and `error` says why.
int splitAllToMono(Sequence& sequence, QString* error = nullptr);
// The sequence with every Adaptive track as mono tracks, one for each channel (splitToMono): what AAF, OTIO, FCP 7 XML,
// EDL and bin exports write ("Exports write each channel as a mono track", ROADMAP 15.7d, ours; the guide does not say).
// An Adaptive track the limit leaves no room for stays.
Sequence adaptiveAsMono(Sequence sequence);

} // namespace lumenis::model
