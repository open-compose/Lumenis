#pragma once

#include "lumenis/model/bin.h"
#include "lumenis/model/color_adapter.h"
#include "lumenis/model/color_correction.h"
#include "lumenis/model/effect.h"
#include "lumenis/model/frame_flex.h"

#include <QHash>
#include <QJsonObject>
#include <QList>
#include <QMap>
#include <QSet>
#include <QString>
#include <QStringList>

#include <algorithm>
#include <array>
#include <cstdint>
#include <functional>
#include <limits>
#include <optional>

namespace lumenis::model {

// Track types of a sequence (guide p.459, p.624-626). The timecode track
// TC1 has no segments; a sequence just shows it or not.
enum class TrackKind { Video, Audio, Data };
// Audio track formats: Timeline > New > Audio Track (p.625). Adaptive (2026.12 guide p.672-675; docs/spec/multichannel.md
// "Adaptive tracks"): "Adaptive tracks allow a single Timeline audio track to contain clips with channel counts ranging
// from mono through 16 channels", "containers of discrete mono channels" with no speaker layout; each segment says how
// many channels it holds (Segment::channels).
enum class AudioFormat { Mono, Stereo, Surround51, Surround71, Adaptive };
// The most channels an Adaptive track's clip holds: "from mono through 16 channels" (2026.12 guide p.672).
inline constexpr int kMaxAdaptiveChannels = 16;

// "V1", "A2", "D1".
// No range check: trackName(Video, 0) gives "V0".
QString trackName(TrackKind kind, int number);
// A parsed track name: its kind and number (1 and up).
struct TrackRef {
    TrackKind kind = TrackKind::Video;
    int number = 1;
};
// "V1", "a2", " D1 " (case and surrounding spaces do not matter), numbers 1 to 99; nullopt for
// anything else, including "TC1".
std::optional<TrackRef> parseTrackName(const QString& name);
// A Tracks column ("V1 A1-2", "V1-2 A1 A2 TC1") as track names; timecode
// tracks are left out.
QStringList parseTrackList(const QString& text);

// Up to 99 video and 99 audio tracks and one data track (p.459, p.634;
// p.624 says 64).
inline constexpr int kMaxTracks = 99;

// model::Effect, an effect in a sequence, is in lumenis/model/effect.h.

// A speed change on a segment: the imports' speed changes (an EDL's M2 line, an OTIO
// LinearTimeWarp or FreezeFrame) and Fit to Fill's Variable Speed effect. An effect of category
// "EDL" named "Motion Effect", with the speed as a multiple of normal (0 for a freeze frame,
// negative for reverse), which the EDL export writes back as M2. The segment's length is its
// length in the sequence; it uses about length × speed frames of its clip from sourceIn.
Effect motionEffect(double speed);
// The speed of a motionEffect(), or nothing for another effect.
std::optional<double> motionSpeed(const Effect& e);
// The frame of its clip a segment shows `offset` frames into it: sourceIn + offset, or with a
// motionEffect() sourceIn + offset × speed toward sourceIn ("slow-motion effects by duplicating
// frames ... fast-motion effects by eliminating frames", FX Guide p.168).
std::int64_t segmentSourceFrame(const struct Segment& segment, std::int64_t offset);
// The same with a fraction: a Timewarp effect (lumenis/model/timewarp.h) can fall between source
// frames; segmentSourceFrame() is its whole frame.
double segmentSourcePosition(const struct Segment& segment, std::int64_t offset);

// A rendered video effect (FX Guide p.57-61; docs/spec/rendering.md): the precompute master clips the
// render made ("Media Composer stores a rendered effect and its media file as a precomputed master
// clip", p.57), as binItemToJson() gives them, and what it was rendered from (model::renderKey in
// lumenis/model/effect_render.h). The clips lie end to end from the effect's first frame; together
// shorter than the effect, the render is partial ("Media Composer then renders only the part of the
// effect that has not rendered previously and saves that part as a separate precompute", p.150). The precompute shows what the effect's track and every track below
// it composite to over the effect's frames ("Media Composer renders the composite result of all tracks
// into the top track", p.57). A render whose key no longer matches is out of date: the effect plays
// unrendered.
//
// Proxy modes (Editing Guide p.527, p.550; 8.5e2): a render is made at the proxy mode of its time (`proxy`, 0 for none,
// part of its key); "If you change the proxy mode, any previously rendered media at that proxy mode will not be available
// for playback until you return to that proxy mode", so the renders made at other proxy modes are kept in `kept` (as
// {clips, key, proxy}, the latest of each mode) and play again when their key matches (model::renderOf).
struct EffectRender {
    QList<QJsonObject> clips;
    QString key;
    int proxy = 0;
    QList<QJsonObject> kept;
    bool operator==(const EffectRender&) const = default;
};

// Where a transition effect lies relative to its cut (Transition Effect
// Alignment, FX guide p.500).
enum class TransitionAlignment { EndingAtCut, CenteredOnCut, StartingAtCut, CustomStart };

// A transition effect at a cut (FX guide p.44, p.500): `duration` frames,
// `start` of them before the cut (Custom Start; the other alignments work
// it out).
struct Transition {
    Effect effect;
    // Length in frames, and how it lies on the cut; `start` is used only with CustomStart.
    std::int64_t duration = 0;
    TransitionAlignment alignment = TransitionAlignment::CenteredOnCut;
    std::int64_t start = 0;

    // Frames before and after the cut.
    // before() is clamped to 0..duration for CustomStart.
    std::int64_t before() const;
    std::int64_t after() const { return duration - before(); }
    bool operator==(const Transition&) const = default;
};

// One volume or pan automation keyframe (p.714-723; docs/spec/automation.md):
// where it is, in frames of the source clip from its start (a fraction is a
// sub-frame keyframe, p.720-721), and its value: dB added to the clip gain
// (kGainOff for -∞), or a pan from -kPanMax to kPanMax. Keyframes count in
// the clip's frames so they move with its material: a trim shows or hides
// them (p.723, "hidden keyframes"), and both halves of an Add Edit keep
// them.
struct AudioKey {
    double frame = 0;
    double value = 0;
    bool operator==(const AudioKey&) const = default;
};

// An Audio EQ effect (Editing Guide p.736-745; lumenis/model/audio_eq.h): three bands, each
// from -20 to +15 dB (p.739). The low shelf turns over at 50, 80, 120 or 240 Hz, the high shelf
// at 6, 8, 12 or 15 kHz; the parametric midrange is 1/4 octave or 2 octaves wide (p.738), centred
// between 50 Hz and 15 kHz (the EQ Range slider, picture on p.737). `in`: the In button (p.737);
// an EQ that is not In does not play. The defaults are the picture's: 50 Hz, 2 octaves, 15 kHz,
// centred at 500 Hz.
struct AudioEq {
    double low = 0;
    double mid = 0;
    double high = 0;
    int lowTurnover = 50;
    int highTurnover = 15000;
    double midFrequency = 500;
    bool wideMid = true; // 2 octaves; false: 1/4 octave
    bool in = true;
    // A predefined template's (p.743-744): its name, and the midrange's width in octaves when it is
    // neither 2 nor 1/4 (0: wideMid). A template keeps turnovers and widths the tool's own controls
    // do not offer, and the tool does not change them ("you cannot change the parameters of a
    // predefined EQ template", p.744).
    QString preset;
    double midOctaves = 0;
    // The midrange's width in octaves.
    double octaves() const { return midOctaves > 0 ? midOctaves : wideMid ? 2.0 : 0.25; }
    bool operator==(const AudioEq&) const = default;
};

// An AudioSuite plug-in effect on an audio segment (Editing Guide p.796-800;
// docs/spec/audiosuite.md): the process's id (media::audioSuitePlugins()), its name when it was
// applied (so one that is not installed can still be named), and its parameter values. "You need to
// render all AudioSuite plug-ins before you can play back the effect" (p.800): `rendered` is the
// processed sound's media file (managed media) with its stream and channel, and `renderedKey` what it
// was made from (model::audioSuiteKey); a segment whose key no longer matches plays unprocessed until
// it is rendered again.
struct AudioSuiteEffect {
    QString effect;
    QString name;
    QMap<QString, double> params;
    QString rendered;
    int renderedStream = 0;
    int renderedChannel = 0;
    QString renderedKey;
    bool operator==(const AudioSuiteEffect&) const = default;
};

// A surround pan of one channel of a mono or stereo audio segment in a 5.1 or 7.1 sequence (Editing
// Guide p.704-710; lumenis/model/surround_pan.h; docs/spec/surround.md): the Advanced Panner's
// controls. The Pan Location cursor runs along a trajectory from the Front Position (left/right,
// -100 to 100, at the front edge) to the Rear Position (at the rear edge); the F/R Position (-100
// rear to 100 front) places it on that line. Center percentage (0-100) sends the front of the pan to
// a discrete centre channel or, lower, to a phantom centre between L and R; Side percentage (7.1)
// does the same for the side surrounds; LFE (0-100) is the share sent to the LFE channel. The
// defaults put the cursor at the front centre.
// Surround pan automation (p.679-680, p.715-716; docs/spec/automation.md, "Surround pans"): keyframes on one channel's
// surround pan, one list for each of the Timeline's speaker layouts, "Front speaker position", "Rear speaker position",
// "Front and rear speaker positions" and "Center speaker position, displayed as a percentage" (p.679). They count in the
// clip's frames as AudioKey does; each overrides its member of the channel's SurroundPan where it has keyframes.
struct SurroundKeys {
    QList<AudioKey> front;     // SurroundPan::front, -100 to 100
    QList<AudioKey> rear;      // SurroundPan::rear, -100 to 100
    QList<AudioKey> frontRear; // SurroundPan::frontRear, 100 (front) to -100 (rear)
    QList<AudioKey> center;    // SurroundPan::center, 0 to 100 percent
    bool isEmpty() const { return front.isEmpty() && rear.isEmpty() && frontRear.isEmpty() && center.isEmpty(); }
    bool operator==(const SurroundKeys&) const = default;
};

struct SurroundPan {
    int front = 0;
    int rear = 0;
    int frontRear = 100;
    int center = 100;
    int side = 100;
    int lfe = 0;
    // The cursor's left/right position on the trajectory at frontRear.
    double x() const;
    // A pan with the cursor at (x, y) in the X/Y grid: front and rear both at x; the percentages
    // are kept from `from`.
    static SurroundPan at(double x, double y, const SurroundPan& from);
    static SurroundPan at(double x, double y);
    bool operator==(const SurroundPan&) const = default;
};

// One piece of a track: material from a source clip, or filler (black,
// silence) where `clipId` is empty.
// A Motion Adapter (Editing Guide p.469-473; lumenis/model/motion_adapter.h): what lets a segment from
// a mixed rate clip, one whose own frames are at another rate, play at the sequence's rate. Such a
// segment counts the clip's time in frames of `sequenceRate` (its sourceIn, length and keyframes), as
// the monitors show the clip; `clipRate` is the rate of the clip's own frames (its media's, for a clip
// linked at the project's rate). "Media Composer applies Motion Adapter effects and sets their
// parameter values automatically" (p.469): the Field Motion the clip had when it was edited in ("The
// Field Motion attribute sets the default Source parameter value", p.472) and the render Type, a
// timewarpTypeName().
struct MotionAdapter {
    Rational clipRate;
    Rational sequenceRate;
    QString fieldMotion;
    QString type;
    // The sequence's scan: an interlaced project's adapter makes interlaced frames (6.5d3a).
    bool interlaced = false;
    bool operator==(const MotionAdapter&) const = default;
};

// A Timeline Clip Note's fields together (2026.12 guide p.482-484; What's New 2026.12 p.16; docs/spec/clip-notes.md), as
// the Edit Timeline Clip Note dialog edits them. Segment keeps them as note, noteId, noteType and noteColor.
struct ClipNote {
    QString id;
    QString type;
    QString color; // "#rrggbb", empty for none
    QString text;
    bool isEmpty() const { return id.isEmpty() && type.isEmpty() && color.isEmpty() && text.isEmpty(); }
    // "The Timeline displays the note as "Note ID - Note Type - Timeline Note". Empty fields are omitted."
    QString label() const;
    bool operator==(const ClipNote&) const = default;
};

struct Segment {
    // The source clip's BinItem::id (empty for filler) and the bin it was in when edited in (may be
    // empty, e.g. for material from AAF).
    QString clipId;
    QString binId;
    // The source clip's MobID (AAF's SourceClip SourceID). Null: the one
    // derived from clipId, as for clips without a MobID of their own
    // (derivedMobId in lumenis/model/bin.h).
    MobId sourceMob;
    QString name;        // the clip's name when it was edited in
    QString sourceTrack; // the clip's track this came from, e.g. "A2"
    // On an Adaptive track: how many of the clip's channels, from sourceTrack's on, the segment holds (1 to
    // kMaxAdaptiveChannels); 0 elsewhere (the track's format says).
    int channels = 0;
    std::int64_t sourceIn = 0; // first frame used, counted from the clip's start
    // Frames this segment lasts in the sequence (> 0 once a track is tidied).
    std::int64_t length = 0;
    // Filler that starts with an Add Edit (p.640); filler is otherwise
    // joined to the filler before it.
    bool addEdit = false;
    // A BXF schedule event on filler (16.8; docs/spec/bxf.md): the event's data as interop::bxf keeps it ({type, id, title,
    // houseNumber, name, nonPrimaryName, primaryEventId}); such filler stands alone and is never joined to its neighbours.
    QJsonObject bxf;
    // A segment effect (FX guide p.44); filler can have one too.
    std::optional<Effect> effect;
    // The segment effect's render (FX Guide p.57-61), if it has been rendered.
    std::optional<EffectRender> render;
    // The transition effect at the cut where this segment starts, and its render, if it has been
    // rendered.
    std::optional<Transition> transition;
    std::optional<EffectRender> transitionRender;
    // Clip Volume and Pan (p.702): the segment's clip gain in dB and its
    // pan, -100 (left) to 100 (right).
    double gain = 0.0;
    // On an Adaptive track, each channel's own clip gain when they differ (2026.12 guide p.674: "To adjust clip gain for
    // an individual channel ... adjust the gain on the desired channel"); empty when every channel plays at `gain`.
    // model::channelGain reads it; setting the clip's gain clears it ("Clip gain applied to an Adaptive clip affects
    // all channels in the clip").
    QList<double> channelGains;
    int pan = 0;
    // Whether the segment has a pan of its own (ownPan()). Without one it plays at its track's
    // default pan (the Audio setting's Default Pan, p.1147), and follows that setting when it
    // changes (Remove/Commit Default Clip Pan on Track, p.711). A pan other than 0 always counts
    // as one, so a centred pan of its own needs this flag.
    bool hasPan = false;
    bool ownPan() const { return hasPan || pan != 0; }
    // The pan it plays at on a track whose default pan is `side` (model::sidePan).
    int panOr(int side) const { return ownPan() ? pan : side; }
    // Volume and pan automation (lumenis/model/automation.h), each sorted by
    // frame, at most one keyframe a frame position. Empty: none.
    QList<AudioKey> volumeKeys;
    QList<AudioKey> panKeys;
    // The segment's Audio EQ effect (p.736-745), on audio segments only.
    std::optional<AudioEq> eq;
    // The segment's AudioSuite plug-in effect (p.797-800), on audio segments only: the Nested Level Selection menu's
    // level 1, which keeps the render of every level (p.800).
    std::optional<AudioSuiteEffect> audioSuite;
    // The effects at levels 2 and up, run in turn after audioSuite's ("To add another effect, select the Nested level
    // selection menu", p.800); empty without audioSuite. Their own render fields are unused.
    QList<AudioSuiteEffect> nestedAudioSuites;
    // On an Adaptive track, each channel's own AudioSuite effect at level 1 with its own render ("AudioSuite effects can
    // also be added to individual channels inside an Adaptive clip", What's New 2026.12 p.4; lumenis/model/
    // adaptive_channels.h, channelSegment): empty, or one a channel, where nothing means the clip's audioSuite and an
    // effect without an id means none. Renders of the clip's effect go here too, one a channel.
    QList<std::optional<AudioSuiteEffect>> channelAudioSuites;
    // Surround pans (p.704-710), one for each channel of a mono or stereo segment; empty for the
    // default (lumenis/model/surround_pan.h: surroundPansOf). Used in 5.1 and 7.1 sequences only.
    QList<SurroundPan> surround;
    // Surround pan automation, one entry for each channel (0 for a mono segment, 0 and 1 for a stereo one's L and R);
    // empty, or empty entries, for none. Used in 5.1 and 7.1 sequences only (lumenis/model/automation.h).
    QList<SurroundKeys> surroundKeys;
    bool hasSurroundAutomation() const {
        return std::any_of(surroundKeys.begin(), surroundKeys.end(), [](const SurroundKeys& k) { return !k.isEmpty(); });
    }
    // Set Local Clip Color (p.597-598): "#rrggbb", empty for none. Shown when the Clip Color dialog's
    // Timeline Local is on (lumenis/model/clip_coloring.h).
    QString localColor;
    // Add Timeline Clip Note (p.483): the segment's note, empty for none. A segment cut in two keeps
    // it on both parts.
    QString note;
    // The note's Note ID, Note Type and Note Color ("#rrggbb", a colour of model::clipColors() or another) (2026.12
    // guide p.482; What's New 2026.12 p.16). A note is any of the four set (hasNote()); "Removing a note clears all of
    // its fields".
    QString noteId;
    QString noteType;
    QString noteColor;
    bool hasNote() const { return !note.isEmpty() || !noteId.isEmpty() || !noteType.isEmpty() || !noteColor.isEmpty(); }
    ClipNote clipNote() const { return {noteId, noteType, noteColor, note}; }
    void setClipNote(const ClipNote& n) {
        noteId = n.id;
        noteType = n.type;
        noteColor = n.color;
        note = n.text;
    }
    // On a segment edited from a group clip (lumenis/model/group_clip.h): the camera angle it shows, an
    // index into the group's angles. Previous In Group and Next In Group change it (Editing Guide p.1131).
    std::optional<int> groupAngle;
    // The group's angle offsets (GroupAngle::offset) as the segment knows them: its angles play by these until Clip >
    // Refresh Sequence > Group Clips (p.478, p.1126) takes in the group's current ones (refreshGroupEdits). Empty for
    // segments from no group, and for angles past its end the group's own.
    QList<std::int64_t> groupOffsets;
    // Its Motion Adapter, on video and audio segments from a mixed rate clip. None for a clip at the
    // sequence's rate, and for segments edited before adapters (6.5d2), which count the clip's own
    // frames. Not an effect: Remove Effect leaves it (p.469).
    std::optional<MotionAdapter> adapter;
    // Its Spatial Adapter (Editing Guide p.528; lumenis/model/frame_flex.h), on video segments from a clip with a Reformat
    // attribute or a FrameFlex box: how the clip's picture fits the frame. None: pillarboxed or letterboxed (ours, as
    // before 8.5a). Not an effect: Remove Effect leaves it.
    std::optional<SpatialAdapter> spatial;
    // Its Color Adapter (Editing Guide p.528, p.540; lumenis/model/color_adapter.h), on video segments from a clip with
    // colour transformations: the clip's Color Encoding as the segment took it. Not an effect: Remove Effect leaves it;
    // Refresh Sequence > Remove Color Adapters takes it off (p.544).
    std::optional<ColorEncoding> color;
    // Nested tracks (FX Guide p.219-224; lumenis/model/nest.h): the segment effect's own tracks, as a
    // sequence's composition (Sequence::toJson) whose frame nestIn + n is the segment's frame n. Filler with
    // an effect (a Submaster) can have them too. Empty: none.
    QJsonObject nest;
    std::int64_t nestIn = 0;
    // Its Color Correction mode corrections (FX Guide p.596-597; lumenis/model/color_correction.h), on video
    // segments: a Source and a Program side, merged into one adjustment (segmentCorrection) and applied before
    // every effect but a Timewarp. Empty: none. Not effects: Remove Effect leaves them outside Color Correction
    // mode.
    ColorCorrection sourceCorrection;
    ColorCorrection programCorrection;
    // The relationship each side's correction was made with (p.597; lumenis/model/correction_relations.h): Src Segment
    // and Prog Segment unless set. Only meaningful while that side has a correction.
    CorrectionRelationship sourceRelationship = CorrectionRelationship::SourceSegment;
    CorrectionRelationship programRelationship = CorrectionRelationship::ProgramSegment;
    bool hasCorrection() const { return !sourceCorrection.isEmpty() || !programCorrection.isEmpty(); }
    // Color Correction mode's comment on the segment (FX Guide p.609-610), from the Color Correction tool's Comments
    // button; empty for none. Shown with Clip Text > Comments. Ours: kept on the segment for both sides, and on both
    // parts of a segment cut in two.
    QString correctionComment;

    bool hasNest() const { return !nest.isEmpty(); }
    // Takes `by` frames off the segment's start (negative: puts them back) for what it shows: its clip's
    // source IN and its nest's. The length is the caller's.
    void shiftStart(std::int64_t by) {
        if (!isFiller()) sourceIn += by;
        if (hasNest()) nestIn += by;
    }
    bool hasEffects() const { return effect || transition; }
    bool hasAutomation() const { return !volumeKeys.isEmpty() || !panKeys.isEmpty() || hasSurroundAutomation(); }
    bool isFiller() const { return clipId.isEmpty(); }
    // The MobID the segment refers to: sourceMob, else the one derived from clipId; null for filler.
    MobId sourceMobId() const;
    // A filler segment of `length` frames with nothing else set.
    static Segment filler(std::int64_t length);
    bool operator==(const Segment&) const = default;
};

// An Audio Track Effect insert (Editing Guide p.790-795; docs/spec/track-effects.md): the effect's id
// (media::audioEffects()), its name when it was inserted, so an effect that is not installed can
// still be named ("Unavailable Effect", p.790), its parameter values by parameter id, and whether it
// is bypassed (p.794).
struct TrackInsert {
    QString effect;
    QString name;
    QMap<QString, double> params;
    bool bypass = false;
    bool operator==(const TrackInsert&) const = default;
};
// "Up to five Audio Track Effect plug-in inserts on each audio track", a through e (p.790-791).
inline constexpr int kTrackInserts = 5;
// How far Enlarge Track and Reduce Track go from a track's default height (ours): Track::heightStep
// stays within -kTrackHeightSteps / 2 and kTrackHeightSteps.
inline constexpr int kTrackHeightSteps = 8;

// One track of a sequence: its segments laid end to end. Segments are kept tidy: no empty
// segments, and neighbouring plain filler merged (see Sequence::normalize()).
struct Track {
    TrackKind kind = TrackKind::Video;
    int number = 1;
    // Audio tracks only; video and data tracks keep Mono.
    AudioFormat format = AudioFormat::Mono;
    QList<Segment> segments; // back to back from frame 0
    bool locked = false;     // no edits (p.633)
    bool syncLocked = false; // kept in sync with other sync-locked tracks (p.493)
    // Audio tracks: the Audio Track Effect inserts a-e, processed left to right (p.794).
    std::array<std::optional<TrackInsert>, kTrackInserts> inserts{};
    bool hasInserts() const;
    // "This track is LFE only" (p.710): a mono audio track heard only on the LFE channel of a surround
    // mix, without a panner.
    bool lfeOnly = false;

    // The Timeline's per track settings, kept with the sequence: "Media Composer stores per track
    // settings with the sequence and does not apply them to other sequences" (p.677). They are
    // display state, not edits: changing them takes no undo step.
    // The Track Control panel's Waveform and Clip Volume/Pan buttons (p.602, p.677-680), shown
    // while the Timeline's Allow Per Track Settings is on. showVolume and showPan are one or the
    // other, as in the Audio Data menu.
    bool showWaveform = false;
    bool showClipVolume = false;
    bool showVolume = false;
    bool showPan = false;
    // The surround pan graph shown instead (p.679-680, "Pan L > [speaker layout]"): a model::automationKey such as
    // "L.front"; empty for none. One of showVolume, showPan and this at a time.
    QString showSurround{};
    // Inactive (p.602): "play back your sequence without processing the plug-in effects or
    // automation for the inactive track". Audio tracks only.
    bool inactive = false;
    // Track Color (Fast menu, p.597): "#rrggbb", or empty for the Timeline's own colour.
    QString color{};
    // Enlarge Track and Reduce Track (Ctrl+L, Ctrl+K, p.594): steps from the track's default
    // height, kTrackHeightSteps either way (ours).
    int heightStep = 0;
    // Rename Track (p.635): the track's own name, shown on its track button and in the Audio Mixer
    // with its number; empty for the default (V1, A2 ...). name() stays the track's identity.
    QString customName{};

    QString name() const { return trackName(kind, number); }
    // The sum of the segment lengths: the frame after the track's last one.
    std::int64_t length() const;
    // The segment covering `frame` and its first frame, or -1.
    int segmentAt(std::int64_t frame, std::int64_t* start = nullptr) const;
    // Where segments start and the track ends.
    // Always starts with 0 and ends with length().
    QList<std::int64_t> editPoints() const;
    bool operator==(const Track&) const = default;
};

struct SegmentRef;

// A sequence's tracks and segments (guide ch. 15 and 19). Stored in the
// sequence's bin item.
// A value type: copy it, edit it, and storeIn() the item to keep the result. Frames count from
// the sequence's first frame (0), not from its start timecode. Track names are as trackName()
// gives them. Functions given an unknown track name do nothing (or return empty / false).
class Sequence {
public:
    // A new sequence's tracks: V1, A1, A2 and TC1 (p.459).
    static Sequence withDefaultTracks();
    // The item's composition, or the default tracks if it has none.
    static Sequence fromItem(const BinItem& item);
    // Writes the composition and the duration into a sequence item.
    void storeIn(BinItem& item) const;

    // The composition JSON: {tracks: [{name, segments: [...], locked?, syncLocked?, format?,
    // lfeOnly?, inserts?: [{slot (0-4), effect, name, params: {id: value}, bypass?}]}],
    // timecode, mix? ("5.1" or "7.1": mixFormat())}. A segment is {length, gain?, pan?,
    // volumeKeys?, panKeys?, surroundKeys?, eq?, effect?, render?, transition?, transitionRender?} (keys as [[frame, value], ...]) plus
    // addEdit? for filler or {clip, mob?, bin?, name, track, in, localColor?, surround?: [{front,
    // rear, fr, center?, side?, lfe?}], adapter?: {rate, sequenceRate, fieldMotion, type, interlaced?}}, and nest? (a composition like this one)
    // with nestIn? on any segment for
    // material.
    // fromJson() skips unreadable and duplicate tracks, tidies each track and sorts the tracks.
    QJsonObject toJson() const;
    static Sequence fromJson(const QJsonObject& o);

    const QList<Track>& tracks() const { return tracks_; }
    // The named track, or null. The pointer is valid until tracks are added or removed.
    const Track* track(const QString& name) const;
    Track* track(const QString& name);
    // Video, then audio, then data, each by number.
    QStringList trackNames() const;
    // Whether TC1 is shown; it has no segments.
    bool hasTimecodeTrack() const { return timecode_; }
    void setTimecodeTrack(bool on) { timecode_ = on; }
    // The Audio Mixer's Sequence Mix Format (p.686): the format the sequence is mixed in, Stereo
    // (the default), 5.1 or 7.1; it decides which speakers its tracks can be panned to and what an
    // Audio Mixdown's surround formats hold (lumenis/media/surround.h). Mono is taken as Stereo.
    AudioFormat mixFormat() const { return mixFormat_; }
    void setMixFormat(AudioFormat format);
    // A sequence made by Edit Group (p.1125; lumenis/model/group_clip.h): the bin and id of the group clip it edits, for
    // Update Group. Kept as "editsGroup": [bin, id]; empty for other sequences.
    const QStringList& editedGroup() const { return editedGroup_; }
    void setEditedGroup(const QString& binId, const QString& groupId) { editedGroup_ = {binId, groupId}; }

    // Timeline > New > Video Track, Audio Track, Data Track (p.625): the next
    // free number, or nothing past the limit (one data track).
    std::optional<QString> addTrack(TrackKind kind, AudioFormat format = AudioFormat::Mono);
    // Timeline > New > Insert Track (2026.12 guide p.673): a new track of `kind` and `format` numbered `number`, the
    // tracks of that kind from `number` on moving one number down (V2 becomes V3). False, changing nothing, when the
    // number is outside 1 to the next free one, or the kind would pass its limit (one data track).
    bool insertTrack(TrackKind kind, int number, AudioFormat format = AudioFormat::Mono);
    // Adds the named track if it is missing; a new audio track gets `format`.
    Track* ensureTrack(const QString& name, AudioFormat format = AudioFormat::Mono);
    // Puts a whole track in, replacing any of the same name (Split Track to Mono rebuilds tracks so).
    void restoreTrack(const Track& track);

    // The length of the longest track.
    std::int64_t duration() const;
    // Edit points on the named tracks (all tracks if empty), in order,
    // including the start and the ends of the tracks.
    QList<std::int64_t> editPoints(const QStringList& tracks = {}) const;

    // Material from a track: `length` frames from `start`, filler where the
    // track has nothing.
    QList<Segment> material(const QString& track, std::int64_t start, std::int64_t length) const;

    // Edits on one track (p.466-467, p.478-479). Frames past the end of the
    // track are first filled with filler. Removing returns what was removed.
    // splice() inserts the material at `at`, pushing the rest of the track later. overwrite() replaces
    // the frames from `at` for the material's length, so the track only grows if the material goes
    // past its end. lift() replaces [start, start + length) with filler; extract() removes it and
    // closes the gap. Both clip the range to the track.
    void splice(const QString& track, std::int64_t at, const QList<Segment>& material);
    void overwrite(const QString& track, std::int64_t at, const QList<Segment>& material);
    QList<Segment> lift(const QString& track, std::int64_t start, std::int64_t length);
    QList<Segment> extract(const QString& track, std::int64_t start, std::int64_t length);

    // Deletes a track (p.636).
    bool removeTrack(const QString& name);

    // Timeline > Add Filler at Start (p.462): `length` frames of filler before everything on every
    // track. False for an empty sequence ("You cannot add filler ... to an empty sequence") or a
    // length of 0, and when a track is locked.
    bool addFillerAtStart(std::int64_t length);
    // Timeline > Find Black Hole and Find Flash Frame (p.644-645): the first frame after `after` on
    // `tracks` where a run of filler starts (within the sequence's duration), or where a clip shorter
    // than `shorterThan` frames starts; nothing if there is none.
    std::optional<std::int64_t> findBlackHole(const QStringList& tracks, std::int64_t after) const;
    std::optional<std::int64_t> findFlashFrame(const QStringList& tracks, std::int64_t after, std::int64_t shorterThan) const;
    // Create Sequence Based on Selection (p.613-614): a copy keeping only `segments`, the others
    // becoming filler. "Tracks that did not have something selected in the original sequence are not
    // included ... If there was filler at the end of the original sequence, it is removed"; "Track
    // attributes such as custom names, mute/solo states, and waveforms are maintained".
    Sequence selectionCopy(const QList<SegmentRef>& segments) const;

    // Heads and Heads Tails views (p.638-639): the sequence cut into clips at every edit point of
    // `tracks` ("the system cuts all tracks to the same edit point"), as [start, end) pairs in order.
    QList<std::pair<std::int64_t, std::int64_t>> headsSpans(const QStringList& tracks) const;
    // Alt+drag in those views (p.639): frames [start, start + length) of `tracks` move to `to`, a
    // frame of the sequence as it is before the move. False, with nothing changed, if `to` is inside
    // the span or at its ends, if the span is empty, or if one of the tracks is missing or locked.
    bool moveSpan(const QStringList& tracks, std::int64_t start, std::int64_t length, std::int64_t to);

    // Add Edit (p.639-640): an edit point at `frame` on the track. Returns
    // false if one is already there or the frame is outside the track.
    bool addEdit(const QString& track, std::int64_t frame);
    // Timeline > Remove Match Frame Edits (p.640): joins segments that
    // continue each other within [start, start + length). Returns how many.
    // An empty `tracks` list means every track. Only edits strictly inside the range are joined.
    int removeMatchFrameEdits(const QStringList& tracks, std::int64_t start, std::int64_t length);
    // Whether the edit between two neighbouring segments is a match frame:
    // the second continues the first (p.639).
    static bool isMatchFrame(const Segment& before, const Segment& after);

    // A part of the sequence as a sequence of its own: the Clipboard
    // (p.479-480). Tracks keep their names; empty tracks are left out.
    Sequence excerpt(const QStringList& tracks, std::int64_t start, std::int64_t length) const;

    // Merges filler and drops empty segments after a track was changed
    // through track().
    // The same tidying every edit function does at its end.
    void normalize(const QString& track);

    bool operator==(const Sequence&) const = default;

private:
    // Splits the segment at `frame` so a segment starts there; pads the
    // track with filler to reach it. Returns that segment's index.
    // The part after the cut loses the Add Edit flag and the transition, which stay with the first
    // part. For a frame at or past the end, returns the number of segments (where to append).
    static int cut(Track& track, std::int64_t frame);
    // Drops segments of length <= 0 and merges filler into the filler before it unless the later
    // one has an Add Edit or effects, or the earlier one has a segment effect.
    static void tidy(Track& track);
    // Video, then audio, then data, each by number.
    void sortTracks();

    // Always sorted by sortTracks(), and without duplicate names.
    QList<Track> tracks_;
    bool timecode_ = true;
    AudioFormat mixFormat_ = AudioFormat::Stereo;
    QStringList editedGroup_;
};

// The tracks a monitor's clip offers on the source side of the Track
// Selector (p.626): a sequence's own tracks, a clip's Tracks column (its audio
// channels grouped by its Track Formats, lumenis/model/multichannel.h), or V1,
// A1 and A2 for clips without one.
QStringList sourceTracksOf(const BinItem& item);

// The Track Selector panel's selections and patches (p.625-630).
// The Timeline (src/ui/timeline.*) keeps one for the Track Selector; applyEdit() reads it.
class TrackPatch {
public:
    // The source clip changed: tracks it still has keep their selection and
    // patches; new tracks start selected.
    void setSourceTracks(const QStringList& tracks);
    // The source side's tracks, in the order given to setSourceTracks().
    const QStringList& sourceTracks() const { return source_; }

    // Tracks are selected until deselected.
    bool isSourceSelected(const QString& track) const;
    void setSourceSelected(const QString& track, bool on);
    bool isRecordSelected(const QString& track) const { return !recordOff_.contains(track); }
    void setRecordSelected(const QString& track, bool on);
    // The sequence's selected tracks, in its order.
    QStringList selectedRecordTracks(const Sequence& sequence) const;

    // Patching: audio only to audio, video only to video, never data
    // (p.629). Returns false if not allowed.
    // patch() also needs `source` to be one of sourceTracks(). A source track already patched to
    // `record` takes the moved track's old record track (or its own default) in exchange. Patching a
    // track to its own name restores its default.
    static bool canPatch(const QString& source, const QString& record);
    bool patch(const QString& source, const QString& record);
    // Timeline > Restore Default Patch (p.630).
    void restoreDefault() { patch_.clear(); }
    // The record track a source track goes to: its patch, or by default the track of the same name.
    QString recordFor(const QString& source) const;
    // The source track patched to a record track, or empty.
    QString sourceFor(const QString& record) const;

    // Pairs edited: a source track selected, patched to a record track that
    // is selected or does not exist yet (p.626).
    QList<std::pair<QString, QString>> editPairs(const Sequence& sequence) const;

    bool operator==(const TrackPatch&) const = default;

private:
    // The source tracks; sourceOff_ and recordOff_ hold the deselected tracks (all are selected by
    // default).
    QStringList source_;
    QSet<QString> sourceOff_;
    QSet<QString> recordOff_;
    QHash<QString, QString> patch_; // source -> record
};

// The marks and position of one monitor, for working out an edit.
// Frames from the clip's or sequence's first frame; in and out are inclusive marks, nullopt when
// not set; duration is the clip's length in frames (for a sequence, its duration()).
struct EditMarks {
    std::optional<std::int64_t> in;
    std::optional<std::int64_t> out;
    std::int64_t position = 0;
    std::int64_t duration = 0;
};

// A three-point edit worked out from the marks (p.466-468, phantom marks
// p.501): source material from `sourceStart`, placed at `recordStart`.
struct EditPlan {
    std::int64_t sourceStart = 0;
    std::int64_t recordStart = 0;
    std::int64_t length = 0;
    QString error; // why the edit cannot be made
    bool ok() const { return error.isEmpty(); }
};
// The marks are used in this order: source IN and OUT; record IN and OUT (a lone source OUT
// backtimes); a source OUT alone; a record OUT alone; else from the source IN (or position) to
// the end of the clip. When the source marks give the length, a record OUT without a record IN
// backtimes: the edit ends on it. On failure `error`
// holds the message to show and the other fields are not to be used.
// Single Mark Editing (Composer settings, p.1159, p.468; on by default): a lone source mark takes
// the source position as the other one: a source OUT alone edits from the position, a source IN
// alone up to the position when the position is after it. Without it a source OUT alone edits from
// the clip's start and a source IN alone to the clip's end (ours).
EditPlan planEdit(const EditMarks& source, const EditMarks& record, bool singleMark = true);

// Split edits with audio marks (p.411, "mark audio and video separately for an edit ... useful for creating an overlap
// edit"; how edits use them is ours, docs/spec/audio-marks.md): the marks an edit's audio tracks use, each audio mark
// in place of the mark of its kind.
EditMarks withAudioMarks(EditMarks marks, std::optional<std::int64_t> audioIn, std::optional<std::int64_t> audioOut);
// The patch with only the source tracks of `kind` selected (the others deselected), for one half of a split edit.
TrackPatch patchOfKind(const TrackPatch& patch, TrackKind kind);

// Sync Point editing (p.495-496, Composer > Sync Point Overwrite): the source position is lined up
// with the record position; the duration comes from two marks, IN and OUT in one monitor (the other
// clear), or a source IN with a record OUT, or a record IN with a source OUT. Other marks are an
// error, as is material before the clip or the sequence starts.
EditPlan planSyncPoint(const EditMarks& source, const EditMarks& record);

// Fit to Fill (FX guide p.170): the source IN to OUT overwritten into the record IN to OUT, with
// a Variable Speed motion effect that makes it fit; `speed` gets the source length over the
// record length. Needs all four marks (ours: the guide describes only marked durations on both
// sides).
EditPlan planFitToFill(const EditMarks& source, const EditMarks& record, double* speed);

// Splice-in pushes later material along; Overwrite replaces it.
enum class EditKind { SpliceIn, Overwrite };

// Edits the marked source material into the sequence on every edited
// track pair. Returns the record tracks changed. A pair whose record track
// exists with another audio format than the source track's is left out
// (multichannel tracks patch only to tracks of their format, p.629; see
// editFormatMismatch); missing record tracks are added in the source's format.
// A source sequence is edited in as its segments (taken from its patched track); a clip becomes
// one segment per track pair. Missing record tracks are added; locked ones are skipped. A splice
// into a sync-locked track splices filler into the other sync-locked tracks (p.493).
// Without `createTracks` (Composer settings, Auto-create New Tracks off, p.1159-1160) a pair whose
// record track does not exist is left out, unless the sequence has no tracks at all.
QStringList applyEdit(Sequence& sequence, EditKind kind, const EditPlan& plan, const QString& binId,
                      const BinItem& source, const TrackPatch& patch, bool createTracks = true);
// The first edited pair whose record track exists with another format than its source track
// ("you can only patch multichannel audio tracks to multichannel audio tracks, or mono tracks to
// mono tracks", p.629), as "A1 is stereo but A2 is mono"; empty when every pair matches.
QString editFormatMismatch(const Sequence& sequence, const BinItem& source, const TrackPatch& patch);

// Lift or Extract the frames [start, start + length) on the given tracks.
// Locked tracks are left alone. Extract also extracts from the other
// sync-locked tracks when a sync-locked track is among them (p.479), and
// closes the range on any other unlocked track where it lies in the plain
// filler that ends the track (ours: that is only the sequence's end).
// Returns the record tracks changed.
QStringList removeMaterial(Sequence& sequence, bool extract, std::int64_t start, std::int64_t length,
                           const QStringList& tracks);

// Replace Edit (p.467-468): the segment under the record position on the
// first edited track (or the record IN to OUT) filled with source
// material lined up on the two positions.
EditPlan planReplace(const Sequence& sequence, const QString& track, const EditMarks& source,
                     const EditMarks& record);

// Pastes a Clipboard sequence onto the tracks it came from (ks2009), at
// `at`. Returns the tracks changed; locked tracks are left alone.
// Each of the clip's tracks is pasted for the clip's whole duration, so shorter tracks are padded
// with filler.
QStringList paste(Sequence& sequence, const Sequence& clip, std::int64_t at, EditKind kind);

// A segment, by its track and first frame.
// A reference stays valid only while the segment starts at that frame; segmentFor() checks it.
struct SegmentRef {
    QString track;
    std::int64_t start = 0;
    bool operator==(const SegmentRef&) const = default;
};
// The segment a reference names, and its length; nullopt if it is gone.
std::optional<Segment> segmentFor(const Sequence& sequence, const SegmentRef& ref);
// Change Source Track (p.595; 2026.8 guide p.507, What's New 2026.8 p.7): the
// audio segment `ref` names takes its sound from `sourceTrack`, another
// audio track of the same clip. Its place, length, clip gain, pan and
// effects stay; the clip itself is not changed. False if `ref` names no
// audio segment, or `sourceTrack` is not an audio track.
bool changeSourceTrack(Sequence& sequence, const SegmentRef& ref, const QString& sourceTrack);
// Change Source Track > More: a subclip's segment takes `sourceTrack` of the
// master clip `master` (in `masterBin`) instead, the subclip starting
// `offset` frames into it (its Clip source, BinItem::sources). The segment
// then refers to the master clip, at the same frames.
bool changeSourceTrack(Sequence& sequence, const SegmentRef& ref, const BinItem& master, const QString& masterBin,
                       std::int64_t offset, const QString& sourceTrack);
// Default Sync Locks On (Timeline settings, p.1220): sync-locks every video and audio track of a
// sequence item, a new one taking the default tracks first.
void syncLockAllTracks(BinItem& sequence);
// Segment editing (p.610-623): moves selected segments `frames` later and
// `tracks` tracks up (negative: down), Lift/Overwrite or Extract/Splice-in,
// or copies them (Alt-drag, p.620). Tracks past the last are added
// (p.635). On failure nothing changes and `error` says why. Returns the
// moved segments' new references.
// With `keepSync` (Segment Drag Sync Locks, p.618), an Extract/Splice-in move into a sync-locked track
// leaves filler where the segment was and splices filler into the other sync-locked tracks at the
// new place, so every track keeps its sync.
QList<SegmentRef> moveSegments(Sequence& sequence, const QList<SegmentRef>& segments, std::int64_t frames, int tracks,
                               EditKind kind, bool copy, QString* error = nullptr, bool keepSync = false);
// Deletes segments: Lift leaves filler, Extract closes the gaps (p.621).
bool deleteSegments(Sequence& sequence, const QList<SegmentRef>& segments, bool extract);
// The selected segments as a Clipboard sequence, from the first one's start
// (p.622), and that start.
Sequence copySegments(const Sequence& sequence, const QList<SegmentRef>& segments, std::int64_t* start = nullptr);

// Match Frame (p.432-434): the segment under `position` on the first of
// `tracks` in V1, A1, A2 order that has material there, and the frame of
// its clip.
struct MatchedFrame {
    Segment segment;
    std::int64_t frame = 0; // counted from the clip's start
};
// An empty `tracks` list means every track. Filler never matches.
std::optional<MatchedFrame> matchFrame(const Sequence& sequence, const QStringList& tracks, std::int64_t position);

// Audio Mixdown's targets (p.732): the audio tracks, in order, that are not in `exclude` and hold
// nothing but filler in frames [start, end) (a track that ends before `start` counts).
QStringList emptyAudioTracks(const Sequence& sequence, std::int64_t start, std::int64_t end, const QStringList& exclude = {});

// Reverse Match Frame (p.433-434): the sequence frames, in order, that show frame `frame` of clip
// `clipId` from one of `sourceTracks` (empty: any) on one of `tracks` (empty: every track).
QList<std::int64_t> reverseMatchFrames(const Sequence& sequence, const QStringList& tracks, const QString& clipId,
                                       const QStringList& sourceTracks, std::int64_t frame);

// ---- Trimming (guide ch. 20, p.647-665)

// Which side of an edit point a trim roller is on: the outgoing segment
// (A-side), the incoming one (B-side), or both (a dual-roller trim, p.655).
enum class TrimSide { A, B, Both };
// Single-roller trims: Ripple moves the rest of the track (p.654);
// Overwrite keeps the track's length, adding filler or overwriting (p.653).
enum class TrimKind { Ripple, Overwrite };

// A roller at the edit point `frame` of `track`.
// `frame` is the edit point: the frame after the A-side's last frame, which is the B-side's
// first.
struct TrimRoller {
    QString track;
    std::int64_t frame = 0;
    TrimSide side = TrimSide::Both;
    bool operator==(const TrimRoller&) const = default;
};

// How long a segment's clip is, so trims stop at the end of its media;
// nullopt when unknown (no limit). Filler has no limit.
using SourceLength = std::function<std::optional<std::int64_t>(const Segment&)>;

// The frames all the rollers can move together, in unison, [min, max]:
// no segment shorter than one frame (p.647), no trim past a clip's media,
// and with sync locks no sync-locked track losing anything but filler
// (p.662).
// Frames, relative to where the rollers are now; {0, 0} when they cannot move.
struct TrimRange {
    std::int64_t min = 0;
    std::int64_t max = 0;
};
TrimRange trimRange(const Sequence& sequence, const QList<TrimRoller>& rollers, TrimKind kind,
                    const SourceLength& sourceLength = {});
// Trims by `frames` (positive: later), clamped to trimRange. Ripple trims
// keep the other sync-locked tracks in sync with filler when a trimmed
// track is sync-locked (p.662). Locked tracks are not trimmed. Returns the
// rollers at their new places; `applied` is the frames actually trimmed.
QList<TrimRoller> trim(Sequence& sequence, const QList<TrimRoller>& rollers, TrimKind kind, std::int64_t frames,
                       const SourceLength& sourceLength = {}, std::int64_t* applied = nullptr);

// The edit points of a track that rollers can sit on: between two
// segments, and the end of the track.
// Every segment end, in order (0 is not included).
QList<std::int64_t> trimPoints(const Sequence& sequence, const QString& track);

// Slip: the segments show other frames of their clips; positive shows
// later material (Slip Left, p.665). Slide: the segments move along the
// track, trimming their neighbours (p.663). Both are clamped; they return
// the frames applied.
std::int64_t slipSegments(Sequence& sequence, const QList<SegmentRef>& segments, std::int64_t frames,
                          const SourceLength& sourceLength = {});
std::int64_t slideSegments(Sequence& sequence, QList<SegmentRef>& segments, std::int64_t frames,
                           const SourceLength& sourceLength = {});

// Extend (p.661): on each track, the edit nearest the mark is moved to it
// with a dual-roller trim: the next edit back to an IN, or the previous edit
// forward to just after an OUT. Returns the tracks changed.
QStringList extendEdits(Sequence& sequence, const QStringList& tracks, std::int64_t mark, bool toIn,
                        const SourceLength& sourceLength = {});

// ---- Effects (FX guide ch. 2-3)

// Where an effect from the Effect Palette can go (FX guide p.456-490).
// Segment effects go on video segments, transitions on the cuts of
// video and audio tracks; never on data tracks (p.44).
// Spatial: a segment's FrameFlex effect, its spatial adapter's (lumenis/model/frame_flex.h; Editing Guide p.533), which
// the Effect Editor shows like a segment effect; not a target for the Effect Palette.
enum class EffectTarget { Segment, Transition, Spatial };

// Puts a segment effect on the segment at `frame`, replacing any there.
// Video tracks only; false on any other track, a locked track or past the end of the track.
// With `nest` (Alt+drag or Alt+double-click, FX Guide p.216, p.276) a segment that has an effect keeps it
// inside a nest under the new one (model::nestEffect, lumenis/model/nest.h); a Timewarp cannot be the outer
// effect ("it must be the innermost effect", p.177).
bool applySegmentEffect(Sequence& sequence, const QString& track, std::int64_t frame, const Effect& effect, bool nest = false);

// How much material a transition at the cut `frame` may use: frames of
// the outgoing clip past its end (Media A) and of the incoming clip before
// its start (Media B), within the two segments (p.48). nullopt: there is
// no cut there.
struct TransitionRoom {
    std::int64_t before = 0; // the most frames before the cut
    std::int64_t after = 0;  // the most frames after the cut
};
std::optional<TransitionRoom> transitionRoom(const Sequence& sequence, const QString& track, std::int64_t frame,
                                             const SourceLength& sourceLength = {});
// Whether the transition fits the room; if not, `which` names the side that
// is short ("Media A" (outgoing), "Media B" (incoming), or "Media A and
// Media B" when both are; the Insufficient Source dialog, FX guide p.48).
// It is empty when the transition fits or only its length is zero.
bool transitionFits(const Transition& transition, const TransitionRoom& room, QString* which = nullptr);
// Size To Fit (p.48): the transition shortened to the room, keeping its
// alignment where it can.
Transition sizeToFit(const Transition& transition, const TransitionRoom& room);
// Puts a transition at the cut `frame`. Returns false if there is no cut
// there or it does not fit.
bool applyTransition(Sequence& sequence, const QString& track, std::int64_t frame, const Transition& transition,
                     const SourceLength& sourceLength = {});
// Remove Effect (p.47): the transition at the cut `frame`, or else the
// segment effect of the segment there. Returns what was removed: "", or
// the effect's name.
QString removeEffect(Sequence& sequence, const QString& track, std::int64_t frame, EffectTarget target);

// An effect in the sequence and where it is.
// For a transition, `frame` is the first frame of the segment that carries it (its B-side).
struct EffectRef {
    QString track;
    std::int64_t frame = 0; // the cut, or the segment's first frame
    EffectTarget target = EffectTarget::Segment;
    bool operator==(const EffectRef&) const = default;
};
// The effect the Effect Editor shows at `position` (p.83-84): on the first
// of `tracks` (selected tracks, top down) with a transition spanning the
// position or a segment effect under it, else a segment with a FrameFlex box
// (its EffectTarget::Spatial; ours: a segment effect comes first).
std::optional<EffectRef> effectAt(const Sequence& sequence, const QStringList& tracks, std::int64_t position);
// The effect an EffectRef names.
// Null when the reference no longer names an effect. Pointers are valid until the track changes.
const Effect* effectFor(const Sequence& sequence, const EffectRef& ref);
Effect* effectFor(Sequence& sequence, const EffectRef& ref);
const Transition* transitionFor(const Sequence& sequence, const EffectRef& ref);
Transition* transitionFor(Sequence& sequence, const EffectRef& ref);

// ---- Audio (ch. 21)

// Clip gain: the fader goes to +12 dB, typed values to +36 dB (p.669-670);
// the bottom of the fader is -∞, stored as kGainOff.
inline constexpr double kGainMax = 36.0;
inline constexpr double kGainFaderMax = 12.0;
inline constexpr double kGainOff = -1000.0;
inline constexpr int kPanMax = 100; // ours: the guide gives no range
// Rounds to 0.1 dB and caps at kGainMax; anything at or below kGainOff + 1 becomes kGainOff.
double clampGain(double db);
// Clip Volume and Pan mode (p.702, p.711): sets the gain and/or pan of the
// whole segments of a track that overlap [start, start + length); never
// part of a segment. Filler and locked tracks are left alone. Returns how
// many segments were set.
// A pan of kDefaultPan removes the segments' own pans (Remove Pan on Track), so they play at the
// track's default again.
int setClipAudio(Sequence& sequence, const QString& track, std::int64_t start, std::int64_t length,
                 std::optional<double> gain, std::optional<int> pan);
inline constexpr int kDefaultPan = std::numeric_limits<int>::min();
// Adjust Pan/Vols on Track (p.711): adds `byDb` to the clip gain and `byPan` to the pan (from the
// default `side` for segments without one) of the same segments. Returns how many changed.
int adjustClipAudio(Sequence& sequence, const QString& track, std::int64_t start, std::int64_t length, double byDb,
                    int byPan, int side);
// Remove Default Clip Pan on Track (`commit` false): segments whose own pan equals the default
// `side` lose it, so they follow the default from now on. Commit Default Clip Pan on Track:
// segments without a pan of their own take `side` as theirs, so they keep it when the default
// changes (p.711). Returns how many changed.
int setDefaultClipPan(Sequence& sequence, const QString& track, std::int64_t start, std::int64_t length, int side,
                      bool commit);

// A loaded clip's marks (lumenis/model/monitor.h, LoadedClip): inclusive frames, nullopt when not set.
struct ClipMarks {
    std::optional<std::int64_t> in;
    std::optional<std::int64_t> out;
    std::optional<std::int64_t> audioIn;
    std::optional<std::int64_t> audioOut;
    bool operator==(const ClipMarks&) const = default;
};

// Marking as an undo step (Undo Only Record Events, p.1160 and p.466: with it off, undoing first takes back the marks
// made since the last edit): the marks of the item `itemId` loaded in the Record monitor (`record`) or the Source
// monitor, before and after.
struct MarkChange {
    bool record = false;
    QString itemId;
    ClipMarks before;
    ClipMarks after;
};

// One step of Edit > Undo/Redo (p.466): a sequence item before and after, or a monitor's marks.
struct EditStep {
    // The menu text of the edit; binId is the bin holding the sequence item.
    QString description; // "Splice-in", "Overwrite", "Mark IN" ...
    QString binId;
    BinItem before;
    BinItem after;
    // A mark step: the marks to put back, and no item (`before` and `after` unused).
    std::optional<MarkChange> marks;
};

// Undo and redo, 100 levels (p.466).
class EditHistory {
public:
    static constexpr int kLevels = 100;

    // Drops any steps that were undone, adds the step and forgets the oldest past kLevels.
    void push(EditStep step);
    bool canUndo() const { return next_ > 0; }
    bool canRedo() const { return next_ < steps_.size(); }
    // The step undone or redone.
    // Pointers are valid until the next push() or clear(); null when there is nothing to do. The
    // caller puts the step's `before` (undo) or `after` (redo) item back into its bin.
    const EditStep* undo();
    const EditStep* redo();
    void clear();
    // Edit > Undo/Redo List: the most recent first, and how many of them
    // can be undone (the rest can be redone).
    QStringList descriptions() const;
    int undoCount() const { return static_cast<int>(next_); }

private:
    QList<EditStep> steps_;
    qsizetype next_ = 0; // steps before this are done
};

} // namespace lumenis::model
