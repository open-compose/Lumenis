// Multichannel audio tracks (model/multichannel.h; Editing Guide p.629, p.670-672, p.734-736;
// docs/spec/multichannel.md): track formats on clips, the source tracks they make, editing them onto
// tracks of their format, and Split Track to Mono. Adaptive tracks (2026.12 guide p.672-675): Adaptive groups on clips,
// any source track edited onto an Adaptive track with its channel count, inserting tracks, the composition; the channels
// as tracks of their own under a clip or the whole track (adaptiveChannels, 15.7b).
#include "lumenis/model/adaptive_channels.h"
#include "lumenis/model/audio_suite.h"
#include "lumenis/model/bin.h"
#include "lumenis/model/multichannel.h"
#include "lumenis/model/sequence.h"

#include <QJsonArray>
#include <QJsonObject>
#include <QtTest>

using namespace lumenis;
using namespace lumenis::model;

namespace {

BinItem clip(const char* tracks, const char* formats = "") {
    BinItem c;
    c.id = QStringLiteral("c1");
    c.name = QStringLiteral("Band");
    c.kind = BinItemKind::MasterClip;
    c.editRate = Rational(25);
    c.durationFrames = 100;
    c.fields.insert(QStringLiteral("Tracks"), QString::fromLatin1(tracks));
    if (*formats) c.fields.insert(QStringLiteral("Track Formats"), QString::fromLatin1(formats));
    return c;
}

Segment material(const char* track, std::int64_t length = 10) {
    Segment s;
    s.clipId = QStringLiteral("c1");
    s.name = QStringLiteral("Band");
    s.sourceTrack = QString::fromLatin1(track);
    s.length = length;
    return s;
}

} // namespace

class TestMultichannel : public QObject {
    Q_OBJECT

private slots:
    void formats() {
        QCOMPARE(channelCount(AudioFormat::Mono), 1);
        QCOMPARE(channelCount(AudioFormat::Stereo), 2);
        QCOMPARE(channelCount(AudioFormat::Surround51), 6);
        QCOMPARE(channelCount(AudioFormat::Surround71), 8);
        // "Stereo A1A2" (p.671).
        const QList<ChannelGroup> groups{{AudioFormat::Stereo, 1}, {AudioFormat::Surround51, 3}};
        const QString text = trackFormatsText(groups);
        QCOMPARE(text, QStringLiteral("Stereo A1A2; 5.1 A3A4A5A6A7A8"));
        QCOMPARE(parseTrackFormats(text), std::optional(groups));
        QCOMPARE(parseTrackFormats(QStringLiteral("stereo a3a4")), std::optional(QList<ChannelGroup>{{AudioFormat::Stereo, 3}}));
        QVERIFY(!parseTrackFormats(QStringLiteral("Stereo A1A3")));
        QVERIFY(!parseTrackFormats(QStringLiteral("5.1 A1A2")));
        QVERIFY(!parseTrackFormats(QStringLiteral("Quad A1A2A3A4")));
        QCOMPARE(parseTrackFormats(QString()), std::optional(QList<ChannelGroup>{}));
    }

    void setFormats() {
        BinItem c = clip("V1 A1-8");
        QCOMPARE(audioChannelsOf(c), 8);
        QString error;
        QVERIFY(setTrackFormats(c, {{AudioFormat::Surround51, 3}, {AudioFormat::Stereo, 1}}, &error));
        QCOMPARE(c.fields.value(QStringLiteral("Track Formats")), QStringLiteral("Stereo A1A2; 5.1 A3A4A5A6A7A8"));
        // Overlaps, groups past the clip's tracks and stereo pairs off the pairs are refused.
        BinItem before = c;
        QVERIFY(!setTrackFormats(c, {{AudioFormat::Stereo, 1}, {AudioFormat::Stereo, 2}}, &error));
        QVERIFY(!setTrackFormats(c, {{AudioFormat::Surround71, 3}}, &error));
        QVERIFY(!setTrackFormats(c, {{AudioFormat::Stereo, 2}}, &error));
        QCOMPARE(c.fields, before.fields);
        // All mono: the column goes.
        QVERIFY(setTrackFormats(c, {}, &error));
        QVERIFY(!c.fields.contains(QStringLiteral("Track Formats")));
        // "Track formats for sequences, group clips, or subclips cannot be modified" (p.672); 2026.12's Set Multichannel
        // takes "master clips and subclips" (2026.12 guide p.674).
        BinItem sub = clip("A1-2");
        sub.kind = BinItemKind::Subclip;
        QVERIFY(setTrackFormats(sub, {{AudioFormat::Stereo, 1}}, &error));
        BinItem seqItem = clip("A1-2");
        seqItem.kind = BinItemKind::Sequence;
        QVERIFY(!setTrackFormats(seqItem, {{AudioFormat::Stereo, 1}}, &error));
    }

    void sourceTracks() {
        // With "Stereo A1A2", A1 is the pair and A2 the third channel.
        const BinItem c = clip("V1 A1-3", "Stereo A1A2");
        QCOMPARE(sourceTracksOf(c), (QStringList{"V1", "A1", "A2"}));
        const QList<SourceAudioTrack> a = sourceAudioTracks(c);
        QCOMPARE(a.size(), 2);
        QCOMPARE(a.at(0).format, AudioFormat::Stereo);
        QCOMPARE(a.at(1).first, 3);
        QCOMPARE(sourceFormat(c, QStringLiteral("A1")), AudioFormat::Stereo);
        QCOMPARE(sourceFormat(c, QStringLiteral("A2")), AudioFormat::Mono);
        QCOMPARE(sourceChannel(c, QStringLiteral("A2")), QStringLiteral("A3"));
        QCOMPARE(sourceChannel(c, QStringLiteral("V1")), QStringLiteral("V1"));
        // Without formats nothing changes.
        QCOMPARE(sourceTracksOf(clip("V1 A1-3")), (QStringList{"V1", "A1", "A2", "A3"}));
    }

    // Editing a stereo source track (p.629): onto a new track of its format, not onto a mono track.
    void edit() {
        const BinItem c = clip("A1-3", "Stereo A1A2");
        Sequence seq = Sequence::withDefaultTracks(); // V1, A1, A2 (mono)
        TrackPatch patch;
        patch.setSourceTracks(sourceTracksOf(c));
        // A1 (stereo) to A1 (mono) does not fit.
        QVERIFY(editFormatMismatch(seq, c, patch).contains(QLatin1String("stereo")));
        EditPlan plan;
        plan.length = 10;
        // The mismatched pair is left out; A2 (the third channel, mono) goes to A2.
        QCOMPARE(applyEdit(seq, EditKind::Overwrite, plan, QStringLiteral("bin"), c, patch), QStringList{QStringLiteral("A2")});
        QCOMPARE(seq.track(QStringLiteral("A2"))->segments.first().sourceTrack, QStringLiteral("A3"));
        // Patched to a new track A3, the pair makes it a stereo track holding channel A1 on.
        QVERIFY(patch.patch(QStringLiteral("A1"), QStringLiteral("A3")));
        patch.setSourceSelected(QStringLiteral("A2"), false);
        QCOMPARE(applyEdit(seq, EditKind::Overwrite, plan, QStringLiteral("bin"), c, patch), QStringList{QStringLiteral("A3")});
        const Track* a3 = seq.track(QStringLiteral("A3"));
        QCOMPARE(a3->format, AudioFormat::Stereo);
        QCOMPARE(a3->segments.first().sourceTrack, QStringLiteral("A1"));
        QVERIFY(editFormatMismatch(seq, c, patch).isEmpty());
    }

    // Adaptive tracks (2026.12 guide p.672-675; What's New 2026.12 p.2-6).
    void adaptive() {
        // A clip's Adaptive group: 1 to 16 channels.
        const auto groups = parseTrackFormats(QStringLiteral("Adaptive A1A2A3A4A5A6A7A8"));
        QVERIFY(groups);
        QCOMPARE(groups->first().format, AudioFormat::Adaptive);
        QCOMPARE(groups->first().channels(), 8);
        QCOMPARE(trackFormatsText(*groups), QStringLiteral("Adaptive A1A2A3A4A5A6A7A8"));
        QVERIFY(!parseTrackFormats(QStringLiteral("Adaptive A1A2A3A4A5A6A7A8A9A10A11A12A13A14A15A16A17")));
        BinItem poly = clip("A1-10");
        QVERIFY(setTrackFormats(poly, {ChannelGroup{AudioFormat::Adaptive, 1, 8}}));
        QString error;
        BinItem tooMany = clip("A1-4");
        QVERIFY(!setTrackFormats(tooMany, {ChannelGroup{AudioFormat::Adaptive, 1, 8}}, &error));
        // Its source tracks: the eight channels as A1, then A9 and A10 alone.
        const QList<SourceAudioTrack> tracks = sourceAudioTracks(poly);
        QCOMPARE(tracks.size(), 3);
        QCOMPARE(tracks.at(0).format, AudioFormat::Adaptive);
        QCOMPARE(tracks.at(0).channels, 8);
        QCOMPARE(sourceChannelCount(poly, QStringLiteral("A1")), 8);
        QCOMPARE(sourceChannel(poly, QStringLiteral("A2")), QStringLiteral("A9"));

        // "Adaptive tracks do not require clips to match a fixed track format": any source onto an Adaptive track, an
        // Adaptive source only onto one.
        QVERIFY(formatsFit(AudioFormat::Stereo, AudioFormat::Adaptive));
        QVERIFY(formatsFit(AudioFormat::Adaptive, AudioFormat::Adaptive));
        QVERIFY(!formatsFit(AudioFormat::Adaptive, AudioFormat::Mono));
        QCOMPARE(channelCount(AudioFormat::Adaptive), 1); // "initially appears as a single-channel track"
        Sequence seq = Sequence::withDefaultTracks();
        QVERIFY(seq.addTrack(TrackKind::Audio, AudioFormat::Adaptive));
        QCOMPARE(seq.track(QStringLiteral("A3"))->format, AudioFormat::Adaptive);
        EditPlan plan;
        plan.length = 10;
        TrackPatch patch;
        patch.setSourceTracks(sourceTracksOf(poly));
        for (const QString& t : sourceTracksOf(poly)) patch.setSourceSelected(t, t == QLatin1String("A1"));
        // The Adaptive source onto mono A1 does not fit.
        QVERIFY(!editFormatMismatch(seq, poly, patch).isEmpty());
        QVERIFY(patch.patch(QStringLiteral("A1"), QStringLiteral("A3")));
        QVERIFY(editFormatMismatch(seq, poly, patch).isEmpty());
        QCOMPARE(applyEdit(seq, EditKind::Overwrite, plan, QStringLiteral("bin"), poly, patch), QStringList{QStringLiteral("A3")});
        const Segment eight = seq.track(QStringLiteral("A3"))->segments.first();
        QCOMPARE(eight.sourceTrack, QStringLiteral("A1"));
        QCOMPARE(eight.channels, 8);
        QCOMPARE(segmentChannels(*seq.track(QStringLiteral("A3")), eight), 8);
        // A stereo clip after it on the same track: two channels.
        const BinItem pair = clip("A1-2", "Stereo A1A2");
        TrackPatch stereoPatch;
        stereoPatch.setSourceTracks(sourceTracksOf(pair));
        QVERIFY(stereoPatch.patch(QStringLiteral("A1"), QStringLiteral("A3")));
        plan.recordStart = 10;
        QCOMPARE(applyEdit(seq, EditKind::Overwrite, plan, QStringLiteral("bin"), pair, stereoPatch), QStringList{QStringLiteral("A3")});
        QCOMPARE(seq.track(QStringLiteral("A3"))->segments.at(1).channels, 2);
        QCOMPARE(trackChannels(*seq.track(QStringLiteral("A3"))), 8);
        // Kept in the composition; a mono track's segments write no count.
        const Sequence back = Sequence::fromJson(seq.toJson());
        QCOMPARE(back.track(QStringLiteral("A3"))->format, AudioFormat::Adaptive);
        QCOMPARE(back.track(QStringLiteral("A3"))->segments.at(0).channels, 8);
        QVERIFY(!seq.toJson().value(QStringLiteral("tracks")).toArray().at(1).toObject().contains(QStringLiteral("channels")));
        // A new Adaptive track's material from no Adaptive source made it Adaptive only when the record track is.
        Sequence fresh = Sequence::withDefaultTracks();
        TrackPatch toNew;
        toNew.setSourceTracks(sourceTracksOf(poly));
        for (const QString& t : sourceTracksOf(poly)) toNew.setSourceSelected(t, t == QLatin1String("A1"));
        QVERIFY(toNew.patch(QStringLiteral("A1"), QStringLiteral("A5")));
        applyEdit(fresh, EditKind::Overwrite, plan, QStringLiteral("bin"), poly, toNew);
        QCOMPARE(fresh.track(QStringLiteral("A5"))->format, AudioFormat::Adaptive);

        // Timeline > New > Insert Track: at A2, A2 and on move down.
        Sequence ins = Sequence::withDefaultTracks(); // V1, A1, A2
        ins.overwrite(QStringLiteral("A2"), 0, {material("A2")});
        QVERIFY(ins.insertTrack(TrackKind::Audio, 2, AudioFormat::Adaptive));
        QCOMPARE(ins.track(QStringLiteral("A2"))->format, AudioFormat::Adaptive);
        QVERIFY(ins.track(QStringLiteral("A2"))->segments.isEmpty());
        QCOMPARE(ins.track(QStringLiteral("A3"))->segments.first().sourceTrack, QStringLiteral("A2"));
        QVERIFY(!ins.insertTrack(TrackKind::Audio, 5));     // past the next free number
        QVERIFY(ins.insertTrack(TrackKind::Video, 1));      // V1 becomes V2
        QVERIFY(ins.track(QStringLiteral("V2")));
        QVERIFY(ins.insertTrack(TrackKind::Data, 1));
        QVERIFY(!ins.insertTrack(TrackKind::Data, 1));      // one data track
    }

    // "You can expand an Adaptive clip to view and edit its individual channels, or step into the track" (2026.12 guide
    // p.673): channel tracks under the Adaptive track, taken apart again.
    void adaptiveChannels() {
        Sequence seq;
        seq.ensureTrack(QStringLiteral("V1"));
        Track* adaptive = seq.ensureTrack(QStringLiteral("A1"), AudioFormat::Adaptive);
        Segment four = material("A3", 10);
        four.channels = 4;
        four.gain = -3;
        Segment two = material("A1", 6);
        two.channels = 2;
        adaptive->segments = {Segment::filler(5), four, two};
        seq.ensureTrack(QStringLiteral("A2"))->segments = {material("A9", 20)};
        seq.ensureTrack(QStringLiteral("A3"))->customName = QStringLiteral("Music");

        // A channel as a mono segment of its own source channel.
        const Segment third = channelSegment(four, 2);
        QCOMPARE(third.sourceTrack, QStringLiteral("A5"));
        QCOMPARE(third.channels, 0);
        QCOMPARE(third.gain, -3.0);
        QVERIFY(channelSegment(two, 2).isFiller());
        QCOMPARE(channelSegment(two, 2).length, 6);

        // The clip at frame 7: four channel tracks under A1, A2 and A3 moved down to A6 and A7.
        QVERIFY(!expandChannels(seq, QStringLiteral("A1"), 2));  // filler
        QVERIFY(!expandChannels(seq, QStringLiteral("A2"), 7));  // not Adaptive
        auto one = expandChannels(seq, QStringLiteral("A1"), 7);
        QVERIFY(one);
        const Sequence& x = one->first;
        const ChannelExpansion& e = one->second;
        QCOMPARE(e.channels, 4);
        QCOMPARE(e.start, 5);
        QCOMPARE(e.length, 10);
        QCOMPARE(x.trackNames(), (QStringList{"V1", "A1", "A2", "A3", "A4", "A5", "A6", "A7"}));
        QVERIFY(e.isChannel(QStringLiteral("A2")) && e.isChannel(QStringLiteral("A5")) && !e.isChannel(QStringLiteral("A6")));
        QCOMPARE(x.track(QStringLiteral("A2"))->customName, QStringLiteral("A1.1"));
        QCOMPARE(x.track(QStringLiteral("A4"))->segments.last().sourceTrack, QStringLiteral("A5"));
        QCOMPARE(x.track(QStringLiteral("A4"))->segments.first(), Segment::filler(5));
        QCOMPARE(x.track(QStringLiteral("A4"))->length(), 15); // only under the clip
        QCOMPARE(x.track(QStringLiteral("A6"))->customName, QStringLiteral("A2"));
        QCOMPARE(x.track(QStringLiteral("A7"))->customName, QStringLiteral("Music")); // its own name kept
        std::optional<ChannelExpansion> follow = e;
        QCOMPARE(collapseChannels(x, follow).toJson(), seq.toJson());
        QVERIFY(follow);

        // Step In: every clip's channels, as many tracks as the widest clip holds.
        auto whole = expandTrackChannels(seq, QStringLiteral("A1"));
        QVERIFY(whole);
        QCOMPARE(whole->second.channels, 4);
        QVERIFY(whole->second.whole);
        const Track* first = whole->first.track(QStringLiteral("A2"));
        QCOMPARE(first->segments.size(), 3);
        QCOMPARE(first->segments.at(2).sourceTrack, QStringLiteral("A1"));
        const Track* fourth = whole->first.track(QStringLiteral("A5"));
        QVERIFY(fourth->segments.size() < 3 || fourth->segments.at(2).isFiller()); // the stereo clip has no fourth channel
        std::optional<ChannelExpansion> wholeFollow = whole->second;
        QCOMPARE(collapseChannels(whole->first, wholeFollow).toJson(), seq.toJson());

        // A change to the clip and its channels together is kept; to the channels alone, refused; elsewhere, kept.
        Sequence moved = x;
        moved.track(QStringLiteral("A6"))->segments.first().gain = -6; // another track
        QVERIFY(keepsChannels(x, moved, e));
        Sequence alone = x;
        alone.track(QStringLiteral("A3"))->segments.last().pan = 40;  // a channel only (a gain is kept: channelGains())
        QVERIFY(!keepsChannels(x, alone, e));
        Sequence together = x;
        together.track(QStringLiteral("A1"))->segments[1].gain = 2; // the expanded clip, and each of its channels
        for (const QString& t : {QStringLiteral("A2"), QStringLiteral("A3"), QStringLiteral("A4"), QStringLiteral("A5")}) {
            together.track(t)->segments.last().gain = 2;
        }
        QVERIFY(keepsChannels(x, together, e));
        // The clip followed when an edit moves it; gone when it is removed.
        Sequence shifted = x;
        shifted.track(QStringLiteral("A1"))->segments.first().length = 8;
        std::optional<ChannelExpansion> f2 = e;
        const Sequence back = collapseChannels(shifted, f2);
        QVERIFY(f2);
        QCOMPARE(f2->start, 8);
        const auto again = expandAgain(back, *f2);
        QVERIFY(again);
        QCOMPARE(again->first.track(QStringLiteral("A2"))->segments.first(), Segment::filler(8));
        Sequence removed = x;
        removed.track(QStringLiteral("A1"))->segments = {Segment::filler(21)};
        std::optional<ChannelExpansion> f3 = e;
        collapseChannels(removed, f3);
        QVERIFY(!f3);
        // Past the track limit: nothing.
        Sequence full;
        for (int k = 1; k <= kMaxTracks; ++k) full.ensureTrack(trackName(TrackKind::Audio, k), k == 1 ? AudioFormat::Adaptive : AudioFormat::Mono);
        full.track(QStringLiteral("A1"))->segments = {four};
        QVERIFY(!expandChannels(full, QStringLiteral("A1"), 0));
    }

    // "Clip gain applied to an Adaptive clip affects all channels in the clip. To adjust clip gain for an individual
    // channel: Double-click the clip or step into the Adaptive track, and adjust the gain on the desired channel"
    // (2026.12 guide p.674).
    void channelGains() {
        Segment clip = material("A1", 10);
        clip.channels = 3;
        clip.gain = -2;
        QCOMPARE(channelGain(clip, 2), -2.0);
        QVERIFY(!hasChannelGains(clip));
        setChannelGain(clip, 1, 3, -9);
        QVERIFY(hasChannelGains(clip));
        QCOMPARE(clip.channelGains, (QList<double>{-2, -9, -2}));
        QCOMPARE(channelSegment(clip, 1).gain, -9.0);
        QVERIFY(channelSegment(clip, 1).channelGains.isEmpty());
        // All alike again: one gain.
        setChannelGain(clip, 1, 3, -2);
        QVERIFY(clip.channelGains.isEmpty());
        setChannelGain(clip, 0, 3, 4);
        // Kept in the composition.
        Sequence seq;
        seq.ensureTrack(QStringLiteral("A1"), AudioFormat::Adaptive)->segments = {clip};
        QCOMPARE(Sequence::fromJson(seq.toJson()).track(QStringLiteral("A1"))->segments.first().channelGains,
                 (QList<double>{4, -2, -2}));
        // Adjusting the clip moves every channel; setting it sets them all.
        QCOMPARE(adjustClipAudio(seq, QStringLiteral("A1"), 0, 10, 1, 0, 0), 1);
        QCOMPARE(seq.track(QStringLiteral("A1"))->segments.first().channelGains, (QList<double>{5, -1, -1}));
        QCOMPARE(setClipAudio(seq, QStringLiteral("A1"), 0, 10, -6.0, std::nullopt), 1);
        QVERIFY(seq.track(QStringLiteral("A1"))->segments.first().channelGains.isEmpty());
        QCOMPARE(seq.track(QStringLiteral("A1"))->segments.first().gain, -6.0);

        // A gain set on a channel track goes into the clip's channel gains; the clip's own gain set meanwhile stays for
        // the others.
        auto x = expandChannels(seq, QStringLiteral("A1"), 0);
        QVERIFY(x);
        Sequence edited = x->first;
        QCOMPARE(setClipAudio(edited, QStringLiteral("A3"), 0, 10, -20.0, std::nullopt), 1); // channel 2
        QVERIFY(keepsChannels(x->first, edited, x->second));
        std::optional<ChannelExpansion> e = x->second;
        Sequence back = collapseChannels(edited, e);
        QCOMPARE(back.track(QStringLiteral("A1"))->segments.first().channelGains, (QList<double>{-6, -20, -6}));
        const auto again = expandAgain(back, *e);
        QCOMPARE(again->first.track(QStringLiteral("A3"))->segments.first().gain, -20.0);
        // Stepped in, too.
        auto whole = expandTrackChannels(seq, QStringLiteral("A1"));
        Sequence wholeEdited = whole->first;
        setClipAudio(wholeEdited, QStringLiteral("A4"), 0, 10, 3.0, std::nullopt); // channel 3
        std::optional<ChannelExpansion> we = whole->second;
        QCOMPARE(collapseChannels(wholeEdited, we).track(QStringLiteral("A1"))->segments.first().channelGains,
                 (QList<double>{-6, -6, 3}));
        // A pan on a channel track alone is still refused.
        Sequence panned = x->first;
        setClipAudio(panned, QStringLiteral("A2"), 0, 10, std::nullopt, 50);
        QVERIFY(!keepsChannels(x->first, panned, x->second));
    }

    // "You can apply AudioSuite plug-ins to an Adaptive clip ... applied to the channels inside the Adaptive clip.
    // AudioSuite effects can also be added to individual channels" (What's New 2026.12 p.4).
    void channelAudioSuites() {
        Sequence seq;
        Segment clip = material("A1", 10);
        clip.channels = 2;
        seq.ensureTrack(QStringLiteral("A1"), AudioFormat::Adaptive)->segments = {clip};
        AudioSuiteEffect gain{QStringLiteral("builtin.gain"), QStringLiteral("Gain"), {}, {}, 0, 0, {}};
        QCOMPARE(setAudioSuite(seq, QStringLiteral("A1"), 0, 10, gain), 1);
        Segment& s = seq.track(QStringLiteral("A1"))->segments[0];
        // Each channel needs its own render.
        QVERIFY(needsRender(s));
        QCOMPARE(channelSegment(s, 1).audioSuite->effect, QStringLiteral("builtin.gain"));
        QCOMPARE(channelSegment(s, 1).sourceTrack, QStringLiteral("A2"));
        for (int k = 0; k < 2; ++k) {
            AudioSuiteEffect done = *channelSegment(s, k).audioSuite;
            done.rendered = QStringLiteral("/media/ch%1.wav").arg(k);
            done.renderedKey = audioSuiteKey(channelSegment(s, k));
            setChannelRender(s, k, done);
            QCOMPARE(needsRender(s), k == 0);
        }
        QVERIFY(isRendered(s));
        QCOMPARE(channelSegment(s, 1).audioSuite->rendered, QStringLiteral("/media/ch1.wav"));
        // A channel's gain changed: its render is out of date.
        setChannelGain(s, 1, 2, -6);
        QVERIFY(needsRender(s));
        QVERIFY(!needsRender(channelSegment(s, 0)));
        // Kept in the composition.
        QCOMPARE(Sequence::fromJson(seq.toJson()).track(QStringLiteral("A1"))->segments.first().channelAudioSuites,
                 s.channelAudioSuites);
        // Setting the clip's effect again is every channel's: their own are gone.
        AudioSuiteEffect other{QStringLiteral("builtin.invert"), QStringLiteral("Invert"), {}, {}, 0, 0, {}};
        QCOMPARE(setAudioSuite(seq, QStringLiteral("A1"), 0, 10, other), 1);
        QVERIFY(seq.track(QStringLiteral("A1"))->segments[0].channelAudioSuites.isEmpty());

        // A channel's own effect from its channel track; one removed there is none for that channel only.
        auto x = expandChannels(seq, QStringLiteral("A1"), 0);
        QVERIFY(x);
        Sequence edited = x->first;
        QCOMPARE(setAudioSuite(edited, QStringLiteral("A3"), 0, 10, std::nullopt), 1); // channel 2
        QVERIFY(keepsChannels(x->first, edited, x->second));
        std::optional<ChannelExpansion> e = x->second;
        const Segment back = collapseChannels(edited, e).track(QStringLiteral("A1"))->segments.first();
        QVERIFY(channelSegment(back, 0).audioSuite);
        QVERIFY(!channelSegment(back, 1).audioSuite);
    }

    // The Set Multichannel Audio dialog's layouts (2026.12 guide p.674-675; What's New 2026.12 p.5-6).
    void multichannelLayouts() {
        // Every channel in a group, mono where none is given.
        QList<ChannelGroup> layout = channelLayout({ChannelGroup{AudioFormat::Stereo, 3, 0}}, 5);
        QCOMPARE(layout.size(), 4);
        QCOMPARE(layout.at(2).format, AudioFormat::Stereo);
        QCOMPARE(layout.at(3).first, 5);
        // An Adaptive group of 4 from A2: the stereo pair it overlaps gives back A5 as mono... it has none left here.
        auto eight = setGroupAt(layout, 5, 2, AudioFormat::Adaptive, 4);
        QVERIFY(eight);
        QCOMPARE(*eight, (QList<ChannelGroup>{{AudioFormat::Mono, 1, 0}, {AudioFormat::Adaptive, 2, 4}}));
        QVERIFY(!setGroupAt(layout, 5, 2, AudioFormat::Adaptive, 5)); // past the end
        QVERIFY(!setGroupAt(layout, 5, 2, AudioFormat::Stereo));      // an even channel
        const auto stereo = setGroupAt(*eight, 5, 3, AudioFormat::Stereo);
        QCOMPARE(*stereo, (QList<ChannelGroup>{{AudioFormat::Mono, 1, 0}, {AudioFormat::Mono, 2, 0}, {AudioFormat::Stereo, 3, 0},
                                               {AudioFormat::Mono, 5, 0}}));
        // The Actions button: a channel leaves its Adaptive group, splitting it; a mono channel after one joins it.
        const QList<ChannelGroup> split = toggleChannel({ChannelGroup{AudioFormat::Adaptive, 1, 5}}, 5, 3);
        QCOMPARE(split, (QList<ChannelGroup>{{AudioFormat::Adaptive, 1, 2}, {AudioFormat::Mono, 3, 0}, {AudioFormat::Adaptive, 4, 2}}));
        QCOMPARE(toggleChannel(split, 5, 3), (QList<ChannelGroup>{{AudioFormat::Adaptive, 1, 3}, {AudioFormat::Adaptive, 4, 2}}));
        // For a clip with fewer channels: an Adaptive group is cut to it, another format across the end does not fit.
        QCOMPARE(*layoutForClip({ChannelGroup{AudioFormat::Adaptive, 1, 8}}, 4), (QList<ChannelGroup>{{AudioFormat::Adaptive, 1, 4}}));
        QVERIFY(!layoutForClip({ChannelGroup{AudioFormat::Surround51, 1, 0}}, 4));
        // "master clips and subclips" (2026.12 guide p.674).
        BinItem sub = clip("A1-4");
        sub.kind = BinItemKind::Subclip;
        QVERIFY(setTrackFormats(sub, {ChannelGroup{AudioFormat::Adaptive, 1, 4}}));
    }

    // Exports write each Adaptive channel as a mono track (ROADMAP 15.7d): Split Track to Mono on an Adaptive track.
    void adaptiveToMono() {
        Sequence seq;
        Track* t = seq.ensureTrack(QStringLiteral("A1"), AudioFormat::Adaptive);
        Segment three = material("A2", 10);
        three.channels = 3;
        three.pan = 30;
        setChannelGain(three, 2, 3, -9);
        Segment one = material("A1", 5);
        one.channels = 1;
        t->segments = {three, one};
        t->inserts[0] = TrackInsert{QStringLiteral("builtin.trim"), QStringLiteral("Trim"), {}, false};
        seq.ensureTrack(QStringLiteral("A2"))->segments = {material("A9")};
        const Sequence mono = adaptiveAsMono(seq);
        QCOMPARE(mono.trackNames(), (QStringList{"A1", "A2", "A3", "A4"}));
        for (const QString& n : {QStringLiteral("A1"), QStringLiteral("A2"), QStringLiteral("A3")}) {
            QCOMPARE(mono.track(n)->format, AudioFormat::Mono);
            QVERIFY(mono.track(n)->inserts[0].has_value());
        }
        QCOMPARE(mono.track(QStringLiteral("A3"))->segments.first().sourceTrack, QStringLiteral("A4"));
        QCOMPARE(mono.track(QStringLiteral("A3"))->segments.first().gain, -9.0);
        QCOMPARE(mono.track(QStringLiteral("A3"))->segments.first().pan, 30);
        QVERIFY(mono.track(QStringLiteral("A3"))->segments.at(1).isFiller()); // the one-channel clip has no third
        QCOMPARE(mono.track(QStringLiteral("A4"))->segments.first().sourceTrack, QStringLiteral("A9"));
        QCOMPARE(adaptiveAsMono(mono).toJson(), mono.toJson()); // nothing Adaptive left
    }

    // Split Track to Mono (p.734-736).
    void split() {
        Sequence seq;
        seq.ensureTrack(QStringLiteral("V1"));
        seq.ensureTrack(QStringLiteral("A1"));
        Track* stereo = seq.ensureTrack(QStringLiteral("A2"), AudioFormat::Stereo);
        stereo->segments = {Segment::filler(5), material("A3")};
        stereo->segments[1].volumeKeys = {{1, -6}};
        stereo->segments[1].panKeys = {{1, 20}};
        stereo->inserts[0] = TrackInsert{QStringLiteral("builtin.reverb"), QStringLiteral("Reverb"), {}, false};
        stereo->syncLocked = true;
        seq.ensureTrack(QStringLiteral("A3"))->segments = {material("A1", 20)};
        QString error;
        QVERIFY(!splitToMono(seq, QStringLiteral("A1"), &error)); // already mono
        QVERIFY(!error.isEmpty());
        QVERIFY(splitToMono(seq, QStringLiteral("A2"), &error));
        // A2 keeps the first channel, A3 the second, the old A3 moves to A4.
        QCOMPARE(seq.trackNames(), (QStringList{"V1", "A1", "A2", "A3", "A4"}));
        const Track* left = seq.track(QStringLiteral("A2"));
        const Track* right = seq.track(QStringLiteral("A3"));
        QCOMPARE(left->format, AudioFormat::Mono);
        QCOMPARE(right->format, AudioFormat::Mono);
        QCOMPARE(left->segments.at(1).sourceTrack, QStringLiteral("A3"));
        QCOMPARE(right->segments.at(1).sourceTrack, QStringLiteral("A4"));
        // Track effects go, volume automation stays, odd tracks pan left and even right.
        QVERIFY(!left->hasInserts());
        QCOMPARE(left->segments.at(1).volumeKeys.size(), 1);
        QVERIFY(left->segments.at(1).panKeys.isEmpty());
        QCOMPARE(left->segments.at(1).pan, kPanMax);   // A2: even
        QCOMPARE(right->segments.at(1).pan, -kPanMax); // A3: odd
        QVERIFY(left->syncLocked && right->syncLocked);
        QCOMPARE(seq.track(QStringLiteral("A4"))->segments.first().sourceTrack, QStringLiteral("A1"));

        // Split All: every multichannel track; none left is an error, with nothing changed.
        Sequence all;
        all.ensureTrack(QStringLiteral("A1"), AudioFormat::Surround51)->segments = {material("A1")};
        all.ensureTrack(QStringLiteral("A2"), AudioFormat::Stereo)->segments = {material("A7")};
        QCOMPARE(splitAllToMono(all, &error), 2);
        QCOMPARE(all.trackNames().size(), 8);
        QCOMPARE(all.track(QStringLiteral("A6"))->segments.first().sourceTrack, QStringLiteral("A6"));
        QCOMPARE(all.track(QStringLiteral("A8"))->segments.first().sourceTrack, QStringLiteral("A8"));
        const Sequence before = all;
        QCOMPARE(splitAllToMono(all, &error), 0);
        QVERIFY(!error.isEmpty());
        QCOMPARE(all.toJson(), before.toJson());
        // Segments move only between tracks of the same format (p.610-611).
        Sequence moves;
        moves.ensureTrack(QStringLiteral("A1"))->segments = {material("A1")};
        moves.ensureTrack(QStringLiteral("A2"), AudioFormat::Stereo)->segments = {material("A1")};
        moves.ensureTrack(QStringLiteral("A3"), AudioFormat::Stereo);
        QVERIFY(moveSegments(moves, {{QStringLiteral("A1"), 0}}, 0, 1, EditKind::Overwrite, false, &error).isEmpty());
        QVERIFY(error.contains(QLatin1String("formats")));
        QCOMPARE(moveSegments(moves, {{QStringLiteral("A2"), 0}}, 0, 1, EditKind::Overwrite, true, &error).size(), 1);
        // Tracks in sequences keep their format.
        Sequence back = Sequence::fromJson(seq.toJson());
        QCOMPARE(back.toJson(), seq.toJson());
    }
};

QTEST_GUILESS_MAIN(TestMultichannel)
#include "tst_multichannel.moc"
