// Scripted edit scenarios (ROADMAP Phase 4 gates 1 and 2; docs/spec/edit-scenarios.md). Each file in
// tests/scenarios is a JSON list of scenarios: clips, a starting sequence, steps (loading clips,
// marks, positions, tracks, segment selections, trims and commands by their id, as the user would
// give them) and the sequence expected at the end. A Composer and Timeline of their own run them.
// After the last step every scenario is undone step by step back to its starting sequence and
// redone to its end, and each state is compared by hash with the one recorded on the way (gate 2).
#include "lumenis/core/project_format.h"
#include "lumenis/model/adaptive_channels.h"
#include "lumenis/model/frame_flex.h"
#include "lumenis/model/audio_eq.h"
#include "lumenis/model/automation.h"
#include "lumenis/model/effect_keyframes.h"
#include "lumenis/model/tracking.h"
#include "lumenis/model/multichannel.h"
#include "lumenis/model/nest.h"
#include "lumenis/model/pan_scan.h"
#include "lumenis/model/group_clip.h"
#include "lumenis/model/sequence.h"
#include "lumenis/model/title_clip.h"
#include "lumenis/model/surround_pan.h"
#include "lumenis/ui/audio_eq.h"
#include "lumenis/ui/audio_tools.h"
#include "lumenis/ui/audio_suite.h"
#include "lumenis/ui/bin_dock.h"
#include "lumenis/ui/composer.h"
#include "lumenis/ui/theme.h"
#include "lumenis/ui/timeline.h"

#include <QAction>
#include <QApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QMenu>
#include <QJsonObject>
#include <QMimeData>
#include <QLabel>
#include <QMap>
#include <QTest>

#include <cmath>

using namespace lumenis;
using namespace lumenis::ui;
using model::BinItem;
using model::BinItemKind;

namespace {

const Rational kRate(25);

// The folders of scenario files: LUMENIS_SCENARIOS (a list, as PATH writes it) when it is set,
// else tests/scenarios.
QStringList scenarioDirs() {
    const QString env = qEnvironmentVariable("LUMENIS_SCENARIOS");
    if (!env.isEmpty()) return env.split(QDir::listSeparator(), Qt::SkipEmptyParts);
    return {QStringLiteral(LUMENIS_SCENARIO_DIR)};
}

// An Audio EQ as scenarios write it: only the values that differ from model::AudioEq's defaults.
QJsonObject eqToJson(const model::AudioEq& e) {
    const model::AudioEq d;
    QJsonObject o;
    if (e.low != d.low) o.insert(QStringLiteral("low"), e.low);
    if (e.mid != d.mid) o.insert(QStringLiteral("mid"), e.mid);
    if (e.high != d.high) o.insert(QStringLiteral("high"), e.high);
    if (e.lowTurnover != d.lowTurnover) o.insert(QStringLiteral("lowTurnover"), e.lowTurnover);
    if (e.highTurnover != d.highTurnover) o.insert(QStringLiteral("highTurnover"), e.highTurnover);
    if (e.midFrequency != d.midFrequency) o.insert(QStringLiteral("midFrequency"), e.midFrequency);
    if (e.wideMid != d.wideMid) o.insert(QStringLiteral("wideMid"), e.wideMid);
    if (e.in != d.in) o.insert(QStringLiteral("in"), e.in);
    if (!e.preset.isEmpty()) o.insert(QStringLiteral("preset"), e.preset);
    if (e.midOctaves > 0) o.insert(QStringLiteral("midOctaves"), e.midOctaves);
    return o;
}

model::AudioEq eqFromJson(const QJsonObject& o) {
    model::AudioEq e;
    e.low = o.value(QStringLiteral("low")).toDouble(e.low);
    e.mid = o.value(QStringLiteral("mid")).toDouble(e.mid);
    e.high = o.value(QStringLiteral("high")).toDouble(e.high);
    e.lowTurnover = o.value(QStringLiteral("lowTurnover")).toInt(e.lowTurnover);
    e.highTurnover = o.value(QStringLiteral("highTurnover")).toInt(e.highTurnover);
    e.midFrequency = o.value(QStringLiteral("midFrequency")).toDouble(e.midFrequency);
    e.wideMid = o.value(QStringLiteral("wideMid")).toBool(e.wideMid);
    e.in = o.value(QStringLiteral("in")).toBool(e.in);
    e.preset = o.value(QStringLiteral("preset")).toString();
    e.midOctaves = o.value(QStringLiteral("midOctaves")).toDouble();
    return e;
}

// What a scenario starts from and runs in.
struct Run {
    Composer composer;
    Timeline timeline{composer};
    AudioEqTool eq{timeline};
    AudioSuiteTool suite{timeline};
    QHash<QString, BinItem> clips; // by name
    QHash<QString, BinItem> items; // by id: clips and the sequences stored
    QHash<QString, model::CorrectionTemplate> correctionTemplates; // saved by name (FX Guide p.612-614)
    QString error;
    QHash<QString, std::int64_t> sounds; // clip id -> "sound"

    Run() {
        composer.setItemResolver([this](const QString&, const QString& id) -> std::optional<BinItem> {
            if (items.contains(id)) return items.value(id);
            return std::nullopt;
        });
        timeline.setSequenceStore([this](const QString&, const BinItem& item, bool) {
            items.insert(item.id, item);
            return true;
        });
        timeline.setSequenceMaker([]() -> std::optional<std::pair<QString, BinItem>> {
            BinItem s;
            s.id = model::newItemId();
            s.name = QStringLiteral("Untitled Sequence.01");
            s.kind = BinItemKind::Sequence;
            s.editRate = kRate;
            return std::make_pair(QStringLiteral("bin"), s);
        });
        timeline.resize(900, 300);
        // Clips at another rate than the sequences' are mixed rate clips (motion_adapter.h).
        composer.setAdapterOptions(kRate, false, true);
    }

    bool fail(const QString& why) {
        if (error.isEmpty()) error = why;
        return false;
    }

    MonitorId monitorOf(const QJsonValue& v) const {
        return v.toString() == QLatin1String("source") ? MonitorId::Source : MonitorId::Record;
    }

    // ["A", sourceIn, length] or ["filler", length], with `track` the clip's track used.
    model::Segment segmentOf(const QJsonArray& a, const QString& track) {
        if (a.at(0).toString() == QLatin1String("filler")) {
            // Filler can carry an effect too (Pan and Scan on a track of its own, FX Guide p.231).
            model::Segment f = model::Segment::filler(a.at(1).toInteger());
            if (a.last().isObject() && a.last().toObject().contains(QStringLiteral("effect"))) {
                f.effect = model::Effect::fromJson(a.last().toObject().value(QStringLiteral("effect")).toObject());
            }
            return f;
        }
        const BinItem c = clips.value(a.at(0).toString());
        model::Segment s;
        s.clipId = c.id;
        s.binId = QStringLiteral("bin");
        s.name = c.name;
        s.sourceTrack = a.size() > 3 && a.at(3).isString() ? a.at(3).toString() : track;
        s.sourceIn = a.at(1).toInteger();
        s.length = a.at(2).toInteger();
        // A trailing object can give the segment an effect, as model::Effect::toJson writes it, and
        // "nested": effects nested over it in turn, the last outermost (Alt+drag, FX Guide p.216).
        if (a.last().isObject() && a.last().toObject().contains(QStringLiteral("effect"))) {
            s.effect = model::Effect::fromJson(a.last().toObject().value(QStringLiteral("effect")).toObject());
            for (const QJsonValue& v : a.last().toObject().value(QStringLiteral("nested")).toArray()) {
                model::nestEffect(s, model::Effect::fromJson(v.toObject()));
            }
        }
        return s;
    }

    bool setUp(const QJsonObject& scenario) {
        for (const QJsonValue& v : scenario.value(QStringLiteral("clips")).toArray()) {
            const QJsonObject o = v.toObject();
            BinItem i;
            i.id = model::newItemId();
            i.name = o.value(QStringLiteral("name")).toString();
            i.kind = BinItemKind::MasterClip;
            i.durationFrames = o.value(QStringLiteral("frames")).toInteger(100);
            i.editRate = kRate;
            // "rate": a mixed rate clip's own frame rate, "50" or "30000/1001" (p.469).
            if (o.contains(QStringLiteral("rate"))) {
                const QStringList r = o.value(QStringLiteral("rate")).toString().split(QLatin1Char('/'));
                i.editRate = Rational(r.value(0).toLongLong(), r.size() > 1 ? r.value(1).toLongLong() : 1);
            }
            i.fields.insert(QStringLiteral("Tracks"), o.value(QStringLiteral("tracks")).toString(QStringLiteral("V1 A1-2")));
            // The source tape (the Tape column), for the Src Tape relationship (FX Guide p.597).
            if (o.contains(QStringLiteral("tape"))) i.fields.insert(QStringLiteral("Tape"), o.value(QStringLiteral("tape")).toString());
            // Its Start timecode and Camera column, for Spot to Timecode (2026.12 guide p.497).
            if (o.contains(QStringLiteral("start"))) i.fields.insert(QStringLiteral("Start"), o.value(QStringLiteral("start")).toString());
            if (o.contains(QStringLiteral("camera"))) i.fields.insert(QStringLiteral("Camera"), o.value(QStringLiteral("camera")).toString());
            // Multichannel groups, as the Track Formats column has them (p.671).
            if (o.contains(QStringLiteral("formats"))) i.fields.insert(QStringLiteral("Track Formats"), o.value(QStringLiteral("formats")).toString());
            // The Reformat attribute (the Reformatting Options column, p.476) and a FrameFlex box's Size (p.530).
            if (o.contains(QStringLiteral("reformat"))) i.fields.insert(QStringLiteral("Reformatting Options"), o.value(QStringLiteral("reformat")).toString());
            if (o.contains(QStringLiteral("frameflex_size"))) {
                model::FrameFlex flex;
                flex.size = o.value(QStringLiteral("frameflex_size")).toDouble();
                model::setFrameFlex(i, flex);
            }
            // Apply Gain and Center Pan (p.216, p.714).
            i.audioGain = o.value(QStringLiteral("gain")).toDouble();
            if (o.contains(QStringLiteral("pan"))) i.audioPan = o.value(QStringLiteral("pan")).toInt();
            // "title": a fast-saved classic Title Effect clip of `frames` (FX Guide p.357, p.365; title_clip.h).
            if (o.value(QStringLiteral("title")).toBool()) {
                i.fields.clear();
                model::ClassicTitle t;
                model::ClassicObject words;
                words.id = QStringLiteral("Text 1");
                words.text = i.name;
                words.rect = QRectF(200, 200, 800, 0);
                t.objects << words;
                if (o.value(QStringLiteral("roll")).toBool()) {
                    t.motion = model::ClassicMotion::Rolling;
                    t.pages = 2;
                }
                model::reviseClassicTitleClip(i, t, {}, QDateTime::currentDateTimeUtc());
            }
            // "group": a group clip of the clips named, synced by "offsets" (group frame g is frame g + offset of each),
            // showing angle "selected" (Editing Guide p.1124; group_clip.h), its audio tracks patched by "trackAngles".
            if (o.contains(QStringLiteral("group"))) {
                i.kind = BinItemKind::Group;
                model::GroupClip g;
                const QJsonArray names = o.value(QStringLiteral("group")).toArray();
                const QJsonArray offsets = o.value(QStringLiteral("offsets")).toArray();
                for (int k = 0; k < names.size(); ++k) {
                    if (!clips.contains(names[k].toString())) return fail(QStringLiteral("no clip %1 to group").arg(names[k].toString()));
                    model::GroupAngle a;
                    a.binId = QStringLiteral("bin");
                    a.clip = clips.value(names[k].toString());
                    a.clipId = a.clip.id;
                    a.offset = offsets.at(k).toInteger();
                    g.angles << a;
                }
                g.selected = o.value(QStringLiteral("selected")).toInt();
                // "trackAngles": {track: angle}, the Group menu's patching (p.1133).
                const QJsonObject patched = o.value(QStringLiteral("trackAngles")).toObject();
                for (auto it = patched.begin(); it != patched.end(); ++it) g.trackAngles.insert(it.key(), it.value().toInt());
                // "speakerAngles": {speaker: angle}, the speakers assigned to camera angles for AutoCut (2026.8 guide p.451).
                const QJsonObject speakers = o.value(QStringLiteral("speakerAngles")).toObject();
                for (auto it = speakers.begin(); it != speakers.end(); ++it) g.speakerAngles.insert(it.key(), it.value().toInt());
                model::setGroup(i, g);
                i.fields.insert(QStringLiteral("Tracks"), model::groupTracks(g).join(QLatin1Char(' ')));
            }
            // "sound": where the clip's sound is, in frames, for Waveform Sync (the offset between two clips is the
            // difference; MainWindow measures it from the media, media::waveformOffset).
            if (o.contains(QStringLiteral("sound"))) sounds.insert(i.id, o.value(QStringLiteral("sound")).toInteger());
            clips.insert(i.name, i);
            items.insert(i.id, i);
        }
        timeline.setSoundOffset([this](const BinItem& a, const BinItem& b, QString*) -> std::optional<std::int64_t> {
            if (!sounds.contains(a.id) || !sounds.contains(b.id)) return std::nullopt;
            return sounds.value(b.id) - sounds.value(a.id);
        });
        const QJsonObject seq = scenario.value(QStringLiteral("sequence")).toObject();
        if (seq.isEmpty()) return true;
        BinItem s;
        s.id = model::newItemId();
        s.name = QStringLiteral("Cut");
        s.kind = BinItemKind::Sequence;
        s.editRate = kRate;
        model::Sequence sequence = model::Sequence::withDefaultTracks();
        const QJsonObject tracks = seq.value(QStringLiteral("tracks")).toObject();
        for (auto it = tracks.begin(); it != tracks.end(); ++it) {
            const QString name = it.key();
            while (!sequence.track(name)) {
                const model::TrackKind kind = name.startsWith(QLatin1Char('V'))   ? model::TrackKind::Video
                                              : name.startsWith(QLatin1Char('A')) ? model::TrackKind::Audio
                                                                                  : model::TrackKind::Data;
                if (!sequence.addTrack(kind)) return fail(QStringLiteral("cannot add track %1").arg(name));
            }
            QList<model::Segment> material;
            for (const QJsonValue& m : it.value().toArray()) material << segmentOf(m.toArray(), name);
            sequence.splice(name, 0, material);
        }
        sequence.storeIn(s);
        items.insert(s.id, s);
        composer.load(MonitorId::Record, QStringLiteral("bin"), s);
        return true;
    }

    bool step(const QJsonObject& o) {
        if (o.contains(QStringLiteral("load"))) {
            const QString name = o.value(QStringLiteral("clip")).toString();
            if (!clips.contains(name)) return fail(QStringLiteral("no clip %1").arg(name));
            composer.load(monitorOf(o.value(QStringLiteral("load"))), QStringLiteral("bin"), clips.value(name));
            return true;
        }
        if (o.contains(QStringLiteral("mark"))) {
            model::MonitorState& m = composer.state(monitorOf(o.value(QStringLiteral("mark"))));
            m.clearBoth();
            if (o.contains(QStringLiteral("in"))) {
                m.setPosition(o.value(QStringLiteral("in")).toInteger());
                m.markIn();
            }
            if (o.contains(QStringLiteral("out"))) {
                m.setPosition(o.value(QStringLiteral("out")).toInteger());
                m.markOut();
            }
            if (o.contains(QStringLiteral("at"))) m.setPosition(o.value(QStringLiteral("at")).toInteger());
            return true;
        }
        if (o.contains(QStringLiteral("activate"))) {
            composer.setActiveMonitor(monitorOf(o.value(QStringLiteral("activate"))));
            return true;
        }
        if (o.contains(QStringLiteral("position"))) {
            composer.state(monitorOf(o.value(QStringLiteral("position")))).setPosition(o.value(QStringLiteral("frame")).toInteger());
            return true;
        }
        if (o.contains(QStringLiteral("source_tracks")) || o.contains(QStringLiteral("record_tracks"))) {
            const bool source = o.contains(QStringLiteral("source_tracks"));
            const QJsonArray on = o.value(source ? QStringLiteral("source_tracks") : QStringLiteral("record_tracks")).toArray();
            QStringList wanted;
            for (const QJsonValue& v : on) wanted << v.toString();
            model::TrackPatch& p = timeline.patch();
            const QStringList all = source ? p.sourceTracks() : timeline.shown().trackNames();
            for (const QString& t : all) {
                const bool selected = source ? p.isSourceSelected(t) : p.isRecordSelected(t);
                if (selected != wanted.contains(t)) source ? timeline.toggleSourceTrack(t) : timeline.toggleRecordTrack(t);
            }
            return true;
        }
        if (o.contains(QStringLiteral("patch"))) {
            const QJsonArray a = o.value(QStringLiteral("patch")).toArray();
            const bool ok = timeline.patchTracks(a.at(0).toString(), a.at(1).toString());
            if (ok == o.value(QStringLiteral("refused")).toBool()) {
                return fail(ok ? QStringLiteral("the patch was not refused") : QStringLiteral("cannot patch: ") + timeline.lastMessage());
            }
            return true;
        }
        if (o.contains(QStringLiteral("split_mono"))) {
            // Split Track to Mono on a track, or "" for Split All Tracks to Mono (p.734-736).
            const bool ok = timeline.splitTracksToMono(o.value(QStringLiteral("split_mono")).toString());
            if (ok == o.value(QStringLiteral("refused")).toBool()) {
                return fail(ok ? QStringLiteral("the split was not refused") : timeline.lastMessage());
            }
            return true;
        }
        if (o.contains(QStringLiteral("mix_format"))) {
            // The Audio Mixer's Sequence Mix Format button (p.686): "stereo", "5.1" or "7.1".
            const auto format = model::formatFromName(o.value(QStringLiteral("mix_format")).toString());
            if (!format) return fail(QStringLiteral("no such mix format"));
            AudioMixer mixer(timeline);
            const bool ok = mixer.setSequenceMixFormat(*format);
            if (ok == o.value(QStringLiteral("refused")).toBool()) {
                return fail(ok ? QStringLiteral("the mix format change was not refused") : QStringLiteral("nothing changed"));
            }
            return true;
        }
        if (o.contains(QStringLiteral("timeline_setting"))) {
            // A Timeline setting's option (p.1218-1221), by its Timeline::Options name.
            Timeline::Options options = timeline.options();
            const QString name = o.value(QStringLiteral("timeline_setting")).toString();
            const bool on = o.value(QStringLiteral("value")).toBool(true);
            if (name == QLatin1String("segmentDragSyncLocks")) {
                options.segmentDragSyncLocks = on;
            } else if (name == QLatin1String("defaultSyncLocks")) {
                options.defaultSyncLocks = on;
            } else {
                return fail(QStringLiteral("unknown Timeline setting %1").arg(name));
            }
            timeline.setOptions(options);
            return true;
        }
        if (o.contains(QStringLiteral("sync_lock"))) {
            timeline.toggleSyncLock(o.value(QStringLiteral("sync_lock")).toString());
            return true;
        }
        if (o.contains(QStringLiteral("select"))) {
            QList<model::SegmentRef> refs;
            for (const QJsonValue& v : o.value(QStringLiteral("select")).toArray()) {
                const QJsonArray a = v.toArray();
                refs << model::SegmentRef{a.at(0).toString(), a.at(1).toInteger()};
            }
            timeline.setSelection(refs);
            return true;
        }
        if (o.contains(QStringLiteral("surround_pan"))) {
            // A surround pan at the Record position (p.704-706): [track, channel, pan as in the
            // composition JSON].
            const QJsonArray a = o.value(QStringLiteral("surround_pan")).toArray();
            const bool ok = timeline.setSurroundPan(a.at(0).toString(), a.at(1).toInt(),
                                                    model::surroundPanFromJson(a.at(2).toObject()));
            if (ok == o.value(QStringLiteral("refused")).toBool()) {
                return fail(ok ? QStringLiteral("the pan was not refused") : timeline.lastMessage());
            }
            return true;
        }
        if (o.contains(QStringLiteral("clip_pan"))) {
            // A Clip mode pan of the segment under the Record position (p.702): [track, pan], null
            // for none of its own (Remove Pan).
            const QJsonArray a = o.value(QStringLiteral("clip_pan")).toArray();
            const int pan = a.at(1).isNull() ? model::kDefaultPan : a.at(1).toInt();
            if (!timeline.setClipAudio(a.at(0).toString(), std::nullopt, pan, false, QStringLiteral("Clip Pan"))) {
                return fail(timeline.lastMessage());
            }
            return true;
        }
        if (o.contains(QStringLiteral("default_clip_pan"))) {
            // Commit (true) or Remove (false) Default Clip Pan on Track (p.711): [tracks, commit].
            const QJsonArray a = o.value(QStringLiteral("default_clip_pan")).toArray();
            QStringList tracks;
            for (const QJsonValue& v : a.at(0).toArray()) tracks << v.toString();
            const bool ok = timeline.setDefaultClipPan(tracks, a.at(1).toBool());
            if (ok == o.value(QStringLiteral("refused")).toBool()) {
                return fail(ok ? QStringLiteral("the default clip pan was not refused") : timeline.lastMessage());
            }
            return true;
        }
        if (o.contains(QStringLiteral("adjust_clip_audio"))) {
            // Adjust Pan/Vols on Track (p.711): [tracks, dB, pan].
            const QJsonArray a = o.value(QStringLiteral("adjust_clip_audio")).toArray();
            QStringList tracks;
            for (const QJsonValue& v : a.at(0).toArray()) tracks << v.toString();
            if (!timeline.adjustClipAudio(tracks, a.at(1).toDouble(), a.at(2).toInt())) return fail(timeline.lastMessage());
            return true;
        }
        if (o.contains(QStringLiteral("lfe_only"))) {
            // "This track is LFE only" (p.710): [track, on].
            const QJsonArray a = o.value(QStringLiteral("lfe_only")).toArray();
            const bool ok = timeline.setLfeOnly(a.at(0).toString(), a.at(1).toBool());
            if (ok == o.value(QStringLiteral("refused")).toBool()) {
                return fail(ok ? QStringLiteral("LFE only was not refused") : timeline.lastMessage());
            }
            return true;
        }
        if (o.contains(QStringLiteral("correction"))) {
            // Color Correction mode on the segment at the Record position (FX Guide p.589-597): {path: value} set on the
            // current side's correction, {} removes the correction (the Remove Effect button, p.592).
            timeline.setCorrectionMode(true);
            const QJsonObject values = o.value(QStringLiteral("correction")).toObject();
            bool ok = false;
            if (values.isEmpty()) {
                ok = timeline.removeCorrection();
            } else {
                model::ColorCorrection c = timeline.currentCorrection().value_or(model::ColorCorrection{});
                for (auto it = values.begin(); it != values.end(); ++it) c.set(it.key(), it.value());
                ok = timeline.setCurrentCorrection(c, QStringLiteral("Color Correction"));
            }
            if (ok == o.value(QStringLiteral("refused")).toBool()) {
                return fail(ok ? QStringLiteral("the correction was not refused") : timeline.lastMessage());
            }
            return true;
        }
        if (o.contains(QStringLiteral("save_correction"))) {
            // Save Correction (FX Guide p.613): the current segment's corrections as a template, by a name of the scenario's.
            const auto t = timeline.currentCorrectionTemplate();
            if (!t || t->isEmpty()) return fail(QStringLiteral("nothing to save as a correction template"));
            correctionTemplates.insert(o.value(QStringLiteral("save_correction")).toString(), *t);
            return true;
        }
        if (o.contains(QStringLiteral("apply_correction"))) {
            // A saved template on the current segment (p.614-615): "template" relationships (a monitor drop) or "current"
            // (a bucket or Enter); with "track" and "frame", dropped on that segment in the Timeline.
            const QJsonObject a = o.value(QStringLiteral("apply_correction")).toObject();
            const QString name = a.value(QStringLiteral("name")).toString();
            if (!correctionTemplates.contains(name)) return fail(QStringLiteral("no such correction template"));
            const model::CorrectionTemplate t = correctionTemplates.value(name);
            bool ok = false;
            if (a.contains(QStringLiteral("track"))) {
                ok = timeline.dropCorrectionTemplate(a.value(QStringLiteral("track")).toString(), a.value(QStringLiteral("frame")).toInteger(), t);
            } else {
                timeline.setCorrectionMode(true);
                ok = timeline.applyCorrectionTemplate(t, a.value(QStringLiteral("relationships")).toString() == QLatin1String("template"));
            }
            if (ok == o.value(QStringLiteral("refused")).toBool()) {
                return fail(ok ? QStringLiteral("the template was not refused") : timeline.lastMessage());
            }
            return true;
        }
        if (o.contains(QStringLiteral("correction_type"))) {
            // The Correction Type button (FX Guide p.596-598): a relationship's key; on a segment corrected on that side
            // it converts the correction.
            timeline.setCorrectionMode(true);
            // "ccEffect": the Color Correction effect (FX Guide p.596, p.696).
            if (o.value(QStringLiteral("correction_type")).toString() == QLatin1String("ccEffect")) {
                timeline.setCorrectionOnEffect(true);
                return true;
            }
            const auto r = model::relationshipFromKey(o.value(QStringLiteral("correction_type")).toString());
            if (!r) return fail(QStringLiteral("unknown correction type"));
            timeline.setCorrectionRelationship(*r);
            return true;
        }
        if (o.contains(QStringLiteral("manage_correction"))) {
            // The Color Correction tool's Update, Merge, Flatten and Remove Correction (FX Guide p.700-706): their dialogs'
            // relationships (keys as model::relationshipKey) and Create New Sequence.
            timeline.setCorrectionMode(true);
            const QString what = o.value(QStringLiteral("manage_correction")).toString();
            using M = Timeline::CorrectionManagement;
            const M m = what == QLatin1String("update") ? M::Update
                        : what == QLatin1String("merge") ? M::Merge
                        : what == QLatin1String("flatten") ? M::Flatten
                                                           : M::Remove;
            QList<model::CorrectionRelationship> rs;
            for (const QJsonValue& v : o.value(QStringLiteral("relationships")).toArray()) {
                const auto r = model::relationshipFromKey(v.toString());
                if (!r) return fail(QStringLiteral("unknown relationship"));
                rs << *r;
            }
            const bool ok = timeline.manageCorrections(m, rs, o.value(QStringLiteral("new_sequence")).toBool());
            if (ok == o.value(QStringLiteral("refused")).toBool()) {
                return fail(ok ? QStringLiteral("the correction command was not refused") : timeline.lastMessage());
            }
            return true;
        }
        if (o.contains(QStringLiteral("clip_note"))) {
            // Add Timeline Clip Note on the selected segments (p.483); "" deletes the note (p.484). An object gives every
            // field, {"id", "type", "color", "text"} (2026.12 guide p.482); {} is the dialog's Remove.
            const QJsonValue v = o.value(QStringLiteral("clip_note"));
            bool ok = false;
            if (v.isObject()) {
                const QJsonObject n = v.toObject();
                ok = timeline.setClipNote(timeline.selection(),
                                          model::ClipNote{n.value(QStringLiteral("id")).toString(), n.value(QStringLiteral("type")).toString(),
                                                          n.value(QStringLiteral("color")).toString(), n.value(QStringLiteral("text")).toString()});
            } else {
                ok = timeline.setClipNote(timeline.selection(), v.toString());
            }
            if (ok == o.value(QStringLiteral("refused")).toBool()) {
                return fail(ok ? QStringLiteral("the clip note was not refused") : QStringLiteral("the clip note was refused"));
            }
            return true;
        }
        if (o.contains(QStringLiteral("heads_move"))) {
            // Heads view's Alt+drag (p.639): [clip, before clip], over the selected record tracks.
            const QJsonArray a = o.value(QStringLiteral("heads_move")).toArray();
            const bool ok = timeline.moveHeads(a.at(0).toInt(), a.at(1).toInt());
            if (ok == o.value(QStringLiteral("refused")).toBool()) {
                return fail(ok ? QStringLiteral("the heads move was not refused") : timeline.lastMessage());
            }
            return true;
        }
        if (o.contains(QStringLiteral("local_color"))) {
            // Set Local Clip Color on the selected segments (p.598); "" is None.
            const bool ok = timeline.setLocalClipColor(o.value(QStringLiteral("local_color")).toString());
            if (ok == o.value(QStringLiteral("refused")).toBool()) {
                return fail(ok ? QStringLiteral("the local color was not refused") : timeline.lastMessage());
            }
            return true;
        }
        if (o.contains(QStringLiteral("move"))) {
            // A segment-mode drag: frames, tracks up, and the red (overwrite) or yellow (splice) tool.
            const QJsonArray a = o.value(QStringLiteral("move")).toArray();
            const model::EditKind kind = o.value(QStringLiteral("tool")).toString() == QLatin1String("extract")
                                             ? model::EditKind::SpliceIn
                                             : model::EditKind::Overwrite;
            if (!timeline.moveSelection(a.at(0).toInteger(), a.at(1).toInt(), kind, o.value(QStringLiteral("copy")).toBool())) {
                return fail(QStringLiteral("the move was refused: %1").arg(timeline.lastMessage()));
            }
            return true;
        }
        if (o.contains(QStringLiteral("rollers"))) {
            QList<model::TrimRoller> rollers;
            for (const QJsonValue& v : o.value(QStringLiteral("rollers")).toArray()) {
                const QJsonArray a = v.toArray();
                model::TrimRoller r;
                r.track = a.at(0).toString();
                r.frame = a.at(1).toInteger();
                const QString side = a.at(2).toString(QStringLiteral("both"));
                r.side = side == QLatin1String("a") ? model::TrimSide::A : side == QLatin1String("b") ? model::TrimSide::B : model::TrimSide::Both;
                rollers << r;
            }
            const model::TrimKind kind = o.value(QStringLiteral("kind")).toString() == QLatin1String("overwrite")
                                             ? model::TrimKind::Overwrite
                                             : model::TrimKind::Ripple;
            if (!timeline.isTrimMode() && !timeline.enterTrimMode()) return fail(QStringLiteral("no trim mode"));
            timeline.setRollers(rollers, kind);
            return true;
        }
        if (o.contains(QStringLiteral("slip"))) {
            // Slip (or with "slide", Slide) the segments in Trim mode; then {"trim": n} moves them.
            QList<model::SegmentRef> refs;
            for (const QJsonValue& v : o.value(QStringLiteral("slip")).toArray()) {
                const QJsonArray a = v.toArray();
                refs << model::SegmentRef{a.at(0).toString(), a.at(1).toInteger()};
            }
            timeline.setSlip(refs, o.value(QStringLiteral("slide")).toBool());
            return true;
        }
        if (o.contains(QStringLiteral("source_track"))) {
            // [track, start, source track]: the segment's right-click Change Source Track (p.595).
            const QJsonArray a = o.value(QStringLiteral("source_track")).toArray();
            QMenu* menu = timeline.contextMenu({}, model::SegmentRef{a.at(0).toString(), a.at(1).toInteger()});
            menu->deleteLater();
            QMenu* change = menu->findChild<QMenu*>(QStringLiteral("changeSourceTrack"));
            if (!change) return fail(QStringLiteral("no Change Source Track on %1 at %2").arg(a.at(0).toString()).arg(a.at(1).toInteger()));
            for (QAction* act : change->actions()) {
                if (act->text() == a.at(2).toString()) {
                    act->trigger();
                    return true;
                }
            }
            return fail(QStringLiteral("Change Source Track does not offer %1").arg(a.at(2).toString()));
        }
        if (o.contains(QStringLiteral("audio_data"))) {
            // The graph keyframe steps act on (Audio Data, p.715): "volume", "pan", or a surround pan's member
            // ("L.front", "R.center" ..., model::automationKey; p.679-680).
            const auto param = model::automationFromKey(o.value(QStringLiteral("audio_data")).toString());
            if (!param) return fail(QStringLiteral("no such graph"));
            timeline.setAudioData(false, param);
            return true;
        }
        if (o.contains(QStringLiteral("key_drag"))) {
            // [track, record frame, frames later, value up]: a keyframe drag (p.716).
            const QJsonArray a = o.value(QStringLiteral("key_drag")).toArray();
            const bool ok = timeline.dragKeyframes(model::KeyRef{a.at(0).toString(), a.at(1).toDouble()}, a.at(2).toDouble(),
                                                   a.at(3).toDouble(), false);
            if (ok == o.value(QStringLiteral("refused")).toBool()) {
                return fail(ok ? QStringLiteral("the keyframe drag was not refused") : timeline.lastMessage());
            }
            return true;
        }
        if (o.contains(QStringLiteral("eq"))) {
            // The Audio EQ tool's values, those not given at their defaults (p.739).
            eq.setEq(eqFromJson(o.value(QStringLiteral("eq")).toObject()));
            return true;
        }
        if (o.contains(QStringLiteral("eq_drop"))) {
            // The Audio EQ tool's effect icon dropped on an audio clip in the Timeline (p.740): the
            // tool's values, as the icon carries them, on the segment at [track, record frame].
            const QJsonArray at = o.value(QStringLiteral("eq_drop")).toArray();
            QMimeData mime;
            mime.setData(eqTemplateMime(), eq.iconTemplate());
            const auto dropped = timeline.droppedEq(&mime);
            const bool ok = dropped && timeline.dropEq(at.at(0).toString(), at.at(1).toInteger(), *dropped);
            if (ok == o.value(QStringLiteral("refused")).toBool()) {
                return fail(ok ? QStringLiteral("the EQ drop was not refused") : QStringLiteral("the EQ drop was refused"));
            }
            return true;
        }
        if (o.contains(QStringLiteral("expand"))) {
            // [track, record frame]: the segment effect there expanded in the Timeline (FX Guide p.220).
            const QJsonArray a = o.value(QStringLiteral("expand")).toArray();
            const bool ok = timeline.expandNest(a.at(0).toString(), a.at(1).toInteger());
            if (ok == o.value(QStringLiteral("refused")).toBool()) {
                return fail(ok ? QStringLiteral("the expansion was not refused") : timeline.lastMessage());
            }
            return true;
        }
        if (o.contains(QStringLiteral("close_nest"))) {
            // The expanded nest closed again (p.221).
            if (!timeline.closeNest()) return fail(timeline.lastMessage());
            return true;
        }
        if (o.contains(QStringLiteral("subdivide"))) {
            // [track, record frame]: the Pan and Scan effect there divided at the cuts of the selected tracks
            // below it, as the Effect Editor's Subdivide Effect does (FX Guide p.235-236).
            const QJsonArray a = o.value(QStringLiteral("subdivide")).toArray();
            const bool ok = timeline.changeRecordSequence(QStringLiteral("Subdivide Effect"), [&](model::Sequence& s) {
                return model::subdivideEffect(s, a.at(0).toString(), a.at(1).toInteger(), timeline.patch().selectedRecordTracks(s));
            });
            if (ok == o.value(QStringLiteral("refused")).toBool()) {
                return fail(ok ? QStringLiteral("the subdivision was not refused") : QStringLiteral("nothing was subdivided"));
            }
            return true;
        }
        if (o.contains(QStringLiteral("autocut"))) {
            // {"autocut": [track, start, group clip], "lines": [[group frame, speaker] ...]}: AutoCut on the group segment
            // there with the group's transcript lines (2026.8 guide p.451-452; MainWindow::autoCut reads them from the
            // transcript store).
            const QJsonArray a = o.value(QStringLiteral("autocut")).toArray();
            const auto group = model::groupOf(clips.value(a.at(2).toString()));
            if (!group) return fail(QStringLiteral("no group clip %1").arg(a.at(2).toString()));
            QList<std::pair<std::int64_t, QString>> lines;
            for (const QJsonValue& v : o.value(QStringLiteral("lines")).toArray()) lines.append({v.toArray().at(0).toInteger(), v.toArray().at(1).toString()});
            int switches = 0;
            timeline.changeRecordSequence(QStringLiteral("AutoCut"), [&](model::Sequence& s) {
                switches = model::autoCut(s, a.at(0).toString(), a.at(1).toInteger(), *group, lines);
                return switches > 0;
            });
            if (switches != o.value(QStringLiteral("switches")).toInt()) return fail(QStringLiteral("%1 switches").arg(switches));
            return true;
        }
        if (o.contains(QStringLiteral("nested_move"))) {
            // [track, record frame, from, to]: a nested effect's title row dragged in the Effect Editor
            // (FX Guide p.222), on the segment effect at the frame.
            const QJsonArray a = o.value(QStringLiteral("nested_move")).toArray();
            const model::Sequence seq = model::Sequence::fromItem(composer.state(MonitorId::Record).current()->item);
            const model::Track* t = seq.track(a.at(0).toString());
            std::int64_t start = 0;
            const int i = t ? t->segmentAt(a.at(1).toInteger(), &start) : -1;
            const bool ok = i >= 0 &&
                            timeline.moveNestedEffect(model::EffectRef{a.at(0).toString(), start, model::EffectTarget::Segment},
                                                      a.at(1).toInteger() - start, a.at(2).toInt(), a.at(3).toInt());
            if (ok == o.value(QStringLiteral("refused")).toBool()) {
                return fail(ok ? QStringLiteral("the move was not refused") : timeline.lastMessage());
            }
            return true;
        }
        if (o.contains(QStringLiteral("template_drop"))) {
            // An effect template dragged from a bin to [track, record frame] of the Timeline (FX Guide p.53):
            // "template" as model::EffectTemplate::toJson writes it; "source": [clip, source IN, length] saves
            // it with its source media (Alt+drag of the effect icon).
            const QJsonArray at = o.value(QStringLiteral("template_drop")).toArray();
            auto t = model::EffectTemplate::fromJson(o.value(QStringLiteral("template")).toObject());
            if (!t) return fail(QStringLiteral("the template cannot be read"));
            if (o.contains(QStringLiteral("source"))) {
                model::Segment source = segmentOf(o.value(QStringLiteral("source")).toArray(), at.at(0).toString());
                source.effect = t->effect;
                t = model::segmentTemplate(source, kRate, true);
            }
            QMimeData mime;
            mime.setData(effectTemplateMime(),
                         QJsonDocument(QJsonObject{{QStringLiteral("name"), t->effect.name}, {QStringLiteral("template"), t->toJson()}})
                             .toJson(QJsonDocument::Compact));
            const auto dropped = timeline.droppedTemplate(&mime);
            const bool ok = dropped && timeline.dropTemplate(at.at(0).toString(), at.at(1).toInteger(), *dropped);
            if (ok == o.value(QStringLiteral("refused")).toBool()) {
                return fail(ok ? QStringLiteral("the template drop was not refused") : timeline.lastMessage());
            }
            return true;
        }
        if (o.contains(QStringLiteral("eq_menu"))) {
            // An item of the Audio EQ tool's Fast menu (p.740).
            for (QAction* a : eq.fastMenu()->actions()) {
                if (a->text() == o.value(QStringLiteral("eq_menu")).toString()) {
                    a->trigger();
                    return true;
                }
            }
            return fail(QStringLiteral("no %1 in the Audio EQ Fast menu").arg(o.value(QStringLiteral("eq_menu")).toString()));
        }
        if (o.contains(QStringLiteral("audiosuite"))) {
            // An AudioSuite plug-in chosen in the Plug-In Selection menu (null: None), on the segments
            // under the position on the selected tracks (p.797), then `params` set as its dialog's OK
            // does (p.798).
            const QJsonValue id = o.value(QStringLiteral("audiosuite"));
            bool ok = suite.choosePlugin(id.isNull() ? QString() : id.toString());
            if (ok && o.contains(QStringLiteral("params"))) {
                QMap<QString, double> values = suite.current() ? suite.current()->params : QMap<QString, double>{};
                const QJsonObject params = o.value(QStringLiteral("params")).toObject();
                for (auto it = params.begin(); it != params.end(); ++it) values.insert(it.key(), it.value().toDouble());
                ok = suite.setValues(values);
            }
            if (ok == o.value(QStringLiteral("refused")).toBool()) {
                return fail(ok ? QStringLiteral("the AudioSuite plug-in was not refused") : suite.messageLabel()->text());
            }
            return true;
        }
        if (o.contains(QStringLiteral("audiosuite_menu"))) {
            // An item of the AudioSuite tool's Fast menu (p.799).
            for (QAction* a : suite.fastMenu()->actions()) {
                if (a->text() == o.value(QStringLiteral("audiosuite_menu")).toString()) {
                    a->trigger();
                    return true;
                }
            }
            return fail(QStringLiteral("no %1 in the AudioSuite Fast menu").arg(o.value(QStringLiteral("audiosuite_menu")).toString()));
        }
        if (o.contains(QStringLiteral("punch_in"))) {
            // A recorded take edited in by Audio Punch-In (p.749-751): {"clip": name, "targets": [track or
            // "" for New Track, ...], "punches": [[record frame, length, clip frame], ...], "extend_to": record frame}, the
            // last where an Extended Audio Punch-In stopped (p.751-752, p.1149).
            const QJsonObject p = o.value(QStringLiteral("punch_in")).toObject();
            const QString name = p.value(QStringLiteral("clip")).toString();
            if (!clips.contains(name)) return fail(QStringLiteral("no clip %1").arg(name));
            QStringList targets;
            for (const QJsonValue& t : p.value(QStringLiteral("targets")).toArray()) targets << t.toString();
            QList<Timeline::PunchIn> punches;
            for (const QJsonValue& v : p.value(QStringLiteral("punches")).toArray()) {
                const QJsonArray a = v.toArray();
                punches << Timeline::PunchIn{a.at(0).toInteger(), a.at(1).toInteger(), a.at(2).toInteger()};
            }
            const bool ok = timeline.punchIn(QStringLiteral("bin"), clips.value(name), targets, punches,
                                             p.value(QStringLiteral("extend_to")).toInteger()).has_value();
            if (ok == o.value(QStringLiteral("refused")).toBool()) {
                return fail(ok ? QStringLiteral("the punch-in was not refused") : timeline.lastMessage());
            }
            return true;
        }
        if (o.contains(QStringLiteral("insert"))) {
            // [track, slot, effect id or null]: an Audio Track Effect put in or taken out (p.791-795).
            const QJsonArray a = o.value(QStringLiteral("insert")).toArray();
            const std::optional<model::TrackInsert> in =
                a.at(2).isNull() ? std::nullopt : std::optional(Timeline::newInsert(a.at(2).toString()));
            const bool ok = timeline.setTrackInsert(a.at(0).toString(), a.at(1).toInt(), in, QStringLiteral("insert"));
            if (ok == o.value(QStringLiteral("refused")).toBool()) {
                return fail(ok ? QStringLiteral("the insert was not refused") : timeline.lastMessage());
            }
            return true;
        }
        if (o.contains(QStringLiteral("move_insert"))) {
            // [from track, slot, to track, slot, copy]: an insert button dragged (p.795).
            const QJsonArray a = o.value(QStringLiteral("move_insert")).toArray();
            if (!timeline.moveTrackInsert(a.at(0).toString(), a.at(1).toInt(), a.at(2).toString(), a.at(3).toInt(),
                                          a.at(4).toBool())) {
                return fail(timeline.lastMessage());
            }
            return true;
        }
        if (o.contains(QStringLiteral("lock"))) {
            timeline.setTracksLocked({o.value(QStringLiteral("lock")).toString()}, true);
            return true;
        }
        if (o.contains(QStringLiteral("insert_track"))) {
            // Timeline > New > Insert Track (2026.12 guide p.673): [kind "V"/"A"/"D", number, audio format name].
            const QJsonArray a = o.value(QStringLiteral("insert_track")).toArray();
            const QString kind = a.at(0).toString();
            const model::TrackKind k = kind == QLatin1String("V") ? model::TrackKind::Video
                                       : kind == QLatin1String("D") ? model::TrackKind::Data
                                                                    : model::TrackKind::Audio;
            const auto format = model::formatFromName(a.at(2).toString(QStringLiteral("Mono")));
            const bool ok = timeline.insertTrack(k, a.at(1).toInt(), format.value_or(model::AudioFormat::Mono));
            if (ok == o.value(QStringLiteral("refused")).toBool()) {
                return fail(ok ? QStringLiteral("the track was not refused") : QStringLiteral("the track was refused: %1").arg(timeline.lastMessage()));
            }
            return true;
        }
        if (o.contains(QStringLiteral("expand_channels"))) {
            // Double-click an Adaptive clip (2026.12 guide p.673): [track, frame]; `false` for Step Out or closing them.
            const QJsonArray a = o.value(QStringLiteral("expand_channels")).toArray();
            const bool ok = a.isEmpty() ? timeline.closeChannels()
                                        : timeline.doubleClickTrack(a.at(0).toString(), a.at(1).toInteger());
            return ok ? true : fail(timeline.lastMessage());
        }
        if (o.contains(QStringLiteral("clip_gain"))) {
            // The Audio Mixer's Clip mode (p.702): [track, frame, dB], the gain of the segment there.
            const QJsonArray a = o.value(QStringLiteral("clip_gain")).toArray();
            composer.moveTo(MonitorId::Record, a.at(1).toInteger());
            if (!timeline.setClipAudio(a.at(0).toString(), a.at(2).toDouble(), std::nullopt, false, QStringLiteral("Clip Gain"))) {
                return fail(timeline.lastMessage());
            }
            return true;
        }
        if (o.contains(QStringLiteral("spot"))) {
            // Spot to Timecode (2026.12 guide p.497-498): the named clips, whole, at their Start timecode.
            const QJsonObject spot = o.value(QStringLiteral("spot")).toObject();
            QList<model::SpotSource> sources;
            for (const QJsonValue& n : spot.value(QStringLiteral("clips")).toArray()) {
                if (!clips.contains(n.toString())) return fail(QStringLiteral("no clip %1").arg(n.toString()));
                sources << model::SpotSource{clips.value(n.toString()), QStringLiteral("bin")};
            }
            model::SpotOptions options;
            options.newTracks = spot.value(QStringLiteral("new_tracks")).toBool(false);
            options.separateByCamera = spot.value(QStringLiteral("separate_by_camera")).toBool(true);
            const model::SpotResult result = timeline.spotClips(sources, options);
            if (!result.ok()) return fail(QStringLiteral("nothing was spotted: %1").arg(result.error));
            return true;
        }
        if (o.contains(QStringLiteral("bin_edit"))) {
            // Bin editing into the Timeline (p.623-624): the clip from the bin, spliced in or
            // overwritten at a frame (a drag) or at the Record monitor's marks (V and B).
            const QString name = o.value(QStringLiteral("clip")).toString();
            if (!clips.contains(name)) return fail(QStringLiteral("no clip %1").arg(name));
            const auto kind = o.value(QStringLiteral("bin_edit")).toString() == QLatin1String("splice") ? model::EditKind::SpliceIn
                                                                                                      : model::EditKind::Overwrite;
            std::optional<std::int64_t> at;
            if (o.contains(QStringLiteral("at"))) at = o.value(QStringLiteral("at")).toInteger();
            if (!timeline.editClip(kind, QStringLiteral("bin"), clips.value(name), at)) {
                return fail(QStringLiteral("the bin edit was not made: %1").arg(timeline.lastMessage()));
            }
            return true;
        }
        if (o.contains(QStringLiteral("jkl"))) {
            // J-K-L Trim (p.658-659): L (or J for a negative count) plays the Record monitor from the
            // transition, which is moved n frames on before K stops it.
            const std::int64_t n = o.value(QStringLiteral("jkl")).toInteger();
            composer.setActiveMonitor(MonitorId::Record);
            composer.perform(n < 0 ? QStringLiteral("play.play_reverse") : QStringLiteral("play.play_forward"));
            composer.moveTo(MonitorId::Record, composer.state(MonitorId::Record).position() + n);
            composer.perform(QStringLiteral("play.pause"));
            return true;
        }
        if (o.contains(QStringLiteral("trim"))) {
            const bool ok = timeline.trimBy(o.value(QStringLiteral("trim")).toInteger());
            if (ok == o.value(QStringLiteral("refused")).toBool()) {
                return fail(ok ? QStringLiteral("the trim was not refused")
                               : QStringLiteral("the trim was refused: %1").arg(timeline.lastMessage()));
            }
            return true;
        }
        // Waveform Sync (p.1126) on the segments listed as [track, start].
        if (o.contains(QStringLiteral("waveform_sync"))) {
            QList<model::SegmentRef> refs;
            for (const QJsonValue& v : o.value(QStringLiteral("waveform_sync")).toArray()) {
                refs.append({v.toArray().at(0).toString(), v.toArray().at(1).toInteger()});
            }
            timeline.setSelection(refs);
            const bool ok = timeline.waveformSync();
            if (ok == o.value(QStringLiteral("refused")).toBool()) return fail(QStringLiteral("waveform_sync: %1").arg(timeline.lastMessage()));
            return true;
        }
        // The Group menu's Audio Follow Video (p.1133).
        if (o.contains(QStringLiteral("audio_follow_video"))) {
            composer.setAudioFollowVideo(o.value(QStringLiteral("audio_follow_video")).toBool());
            return true;
        }
        // MultiCamera mode's camera choice (p.1129-1131): angle n at the Record monitor's position, cut there with "cut".
        if (o.contains(QStringLiteral("group_angle"))) {
            const bool ok = timeline.setGroupAngle(o.value(QStringLiteral("group_angle")).toInt(), o.value(QStringLiteral("cut")).toBool());
            if (ok == o.value(QStringLiteral("refused")).toBool()) return fail(QStringLiteral("group_angle: %1").arg(timeline.lastMessage()));
            return true;
        }
        // Previous In Group (-1) or Next In Group (1) on the Record monitor's group segment (p.1131).
        if (o.contains(QStringLiteral("group_step"))) {
            const bool ok = timeline.stepGroupAngle(o.value(QStringLiteral("group_step")).toInt());
            if (ok == o.value(QStringLiteral("refused")).toBool()) return fail(QStringLiteral("group_step: %1").arg(timeline.lastMessage()));
            return true;
        }
        if (o.contains(QStringLiteral("command"))) {
            const QString id = o.value(QStringLiteral("command")).toString();
            // The Timeline's perform() is true for every command it handles; a refused edit leaves
            // its reason in lastMessage().
            const bool ok = Timeline::handles(id) ? timeline.perform(id) && timeline.lastMessage().isEmpty() : composer.perform(id);
            // A step may expect a command to be refused (an edit the guide does not allow).
            if (ok == o.value(QStringLiteral("refused")).toBool()) {
                return fail(QStringLiteral("%1 %2: %3").arg(id, ok ? QStringLiteral("was not refused") : QStringLiteral("failed"),
                                                             timeline.lastMessage()));
            }
            return true;
        }
        return fail(QStringLiteral("unknown step %1").arg(QString::fromUtf8(QJsonDocument(o).toJson(QJsonDocument::Compact))));
    }

    // The Record monitor's sequence, as the scenario files write it.
    // A nest's tracks: [clip, source IN, length] and ["filler", length], without trailing filler.
    static QJsonObject plainTracks(const model::Sequence& seq) {
        QJsonObject out;
        for (const model::Track& t : seq.tracks()) {
            QJsonArray segs;
            for (const model::Segment& g : t.segments) {
                segs.append(g.isFiller() ? QJsonArray{QStringLiteral("filler"), qint64(g.length)}
                                         : QJsonArray{g.name, qint64(g.sourceIn), qint64(g.length)});
            }
            while (!segs.isEmpty() && segs.last().toArray().at(0).toString() == QLatin1String("filler")) segs.removeLast();
            if (!segs.isEmpty()) out.insert(t.name(), segs);
        }
        return out;
    }

    QJsonObject recordTracks() const {
        QJsonObject out;
        const model::LoadedClip* c = composer.state(MonitorId::Record).current();
        if (!c) return out;
        const model::Sequence s = model::Sequence::fromItem(c->item);
        for (const model::Track& t : s.tracks()) {
            QJsonArray segs;
            for (const model::Segment& g : t.segments) {
                if (g.isFiller()) {
                    QJsonArray f{QStringLiteral("filler"), qint64(g.length)};
                    // A Submaster's nest (FX Guide p.226): its effect and tracks as [clip, in, length].
                    if (g.hasNest()) f.append(QJsonObject{{QStringLiteral("effect"), g.effect ? g.effect->name : QString()},
                                                          {QStringLiteral("nest"), plainTracks(model::nestOf(g))}});
                    // Another effect on filler (Pan and Scan, FX Guide p.231): its name.
                    else if (g.effect) f.append(QJsonObject{{QStringLiteral("effect"), g.effect->name}});
                    segs.append(f);
                } else {
                    QJsonArray a{g.name, qint64(g.sourceIn), qint64(g.length)};
                    if (g.sourceTrack != t.name()) a.append(g.sourceTrack);
                    // A motion effect's speed (Fit to Fill), rounded to 1/1000, and volume and pan
                    // automation keyframes as [[clip frame, value], ...].
                    QJsonObject extra;
                    if (g.effect) {
                        if (const auto speed = model::motionSpeed(*g.effect)) {
                            extra.insert(QStringLiteral("speed"), std::round(*speed * 1000.0) / 1000.0);
                        }
                    }
                    for (const auto& [name, keys] : {std::pair{"volume", &g.volumeKeys}, std::pair{"pan", &g.panKeys}}) {
                        if (keys->isEmpty()) continue;
                        QJsonArray list;
                        for (const model::AudioKey& k : *keys) list.append(QJsonArray{k.frame, k.value});
                        extra.insert(QLatin1String(name), list);
                    }
                    // Surround pan keyframes under their parameter's key ("L.frontRear": [[clip frame, value], ...]).
                    for (int p = static_cast<int>(model::AutomationParam::FrontL); p <= static_cast<int>(model::AutomationParam::CenterR); ++p) {
                        const auto param = static_cast<model::AutomationParam>(p);
                        const QList<model::AudioKey>& keys = model::keysOf(g, param);
                        if (keys.isEmpty()) continue;
                        QJsonArray list;
                        for (const model::AudioKey& k : keys) list.append(QJsonArray{k.frame, k.value});
                        extra.insert(model::automationKey(param), list);
                    }
                    if (g.eq) extra.insert(QStringLiteral("eq"), eqToJson(*g.eq));
                    // A group clip's segment: the angle it shows (group_clip.h).
                    if (g.groupAngle) extra.insert(QStringLiteral("angle"), *g.groupAngle);
                    // Nested effects (FX Guide p.221), outermost first, at the segment's first frame.
                    if (g.hasNest()) {
                        QJsonArray names;
                        for (const model::NestedEffect& n : model::nestedEffects(g, 0)) names.append(n.effect.name);
                        extra.insert(QStringLiteral("nested"), names);
                        // And the nest's tracks, as a Submaster's are.
                        extra.insert(QStringLiteral("nest"), plainTracks(model::nestOf(g)));
                    }
                    // A Motion Adapter: the clip's own rate (p.469).
                    if (g.adapter) extra.insert(QStringLiteral("adapter"), QString::fromStdString(frameRateText(g.adapter->clipRate)));
                    // Effect keyframes by parameter as [[position, value], ...]: frames for Fixed
                    // keyframes, else the effect's time rounded to 1/1000 (FX Guide p.124).
                    if (g.effect) {
                        QJsonObject keyed;
                        for (const QString& k : model::keyframedParameters(*g.effect)) {
                            const model::ParameterKeyframes p =
                                model::keyframesOf(*g.effect, k.section(QLatin1Char('/'), 0, 0), k.section(QLatin1Char('/'), 1));
                            QJsonArray list;
                            for (const model::EffectKeyframe& key : p.keys) {
                                list.append(QJsonArray{p.fixed ? key.at : std::round(key.at * 1000.0) / 1000.0, key.value});
                            }
                            keyed.insert(k, list);
                        }
                        if (!keyed.isEmpty()) extra.insert(QStringLiteral("keyframes"), keyed);
                        // Tracking data by tracker as [[the frames with data points], reference frame], frames
                        // counted from the segment's first (FX Guide p.281-282).
                        QJsonObject tracked;
                        for (const model::Tracker& tracker : model::trackingOf(*g.effect).trackers) {
                            QJsonArray frames;
                            for (std::int64_t f : model::pointFrames(tracker)) frames.append(qint64(f));
                            tracked.insert(tracker.name, QJsonArray{frames, qint64(tracker.reference)});
                        }
                        if (!tracked.isEmpty()) extra.insert(QStringLiteral("tracking"), tracked);
                    }
                    if (g.audioSuite) {
                        // [plug-in, {the values not at their defaults}].
                        QJsonObject params;
                        const auto info = media::findAudioSuitePlugin(g.audioSuite->effect);
                        for (auto it = g.audioSuite->params.cbegin(); it != g.audioSuite->params.cend(); ++it) {
                            const media::AudioEffectParam* p = info ? info->param(it.key()) : nullptr;
                            if (!p || p->defaultValue != it.value()) params.insert(it.key(), it.value());
                        }
                        extra.insert(QStringLiteral("audiosuite"), QJsonArray{g.audioSuite->effect, params});
                    }
                    if (!extra.isEmpty()) a.append(extra);
                    segs.append(a);
                }
            }
            // Trailing filler is not part of a track's material (filler with an effect is).
            while (!segs.isEmpty() && segs.last().toArray().at(0).toString() == QLatin1String("filler") && segs.last().toArray().size() == 2) {
                segs.removeLast();
            }
            out.insert(t.name(), segs);
        }
        return out;
    }

    QByteArray hash() const {
        // Before the first edit makes a sequence there is none; undoing that edit leaves the new
        // sequence empty (undo does not cover the bin), which is the same state.
        const model::LoadedClip* c = composer.state(MonitorId::Record).current();
        // An expanded nest is a view of the sequence (FX Guide p.220): its state is the sequence as stored.
        QJsonObject j = c ? model::Sequence::fromItem(c->item).toJson() : model::Sequence::withDefaultTracks().toJson();
        if (const auto stored = timeline.collapsedSequence()) j = stored->toJson();
        return QCryptographicHash::hash(QJsonDocument(j).toJson(QJsonDocument::Compact), QCryptographicHash::Sha256).toHex();
    }
};

} // namespace

class TestScenarios : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() { applyTheme(*qApp); }

    void scenarios_data() {
        QTest::addColumn<QJsonObject>("scenario");
        for (const QString& folder : scenarioDirs()) {
            const QDir dir(folder);
            const QStringList files = dir.entryList({QStringLiteral("*.json")}, QDir::Files, QDir::Name);
            QVERIFY2(!files.isEmpty(), qPrintable(dir.path()));
            for (const QString& file : files) {
                QFile f(dir.filePath(file));
                QVERIFY(f.open(QIODevice::ReadOnly));
                QJsonParseError e{};
                const QJsonDocument d = QJsonDocument::fromJson(f.readAll(), &e);
                QVERIFY2(e.error == QJsonParseError::NoError, qPrintable(file + QStringLiteral(": ") + e.errorString()));
                for (const QJsonValue& v : d.array()) {
                    const QJsonObject o = v.toObject();
                    const QString name = file.chopped(5) + QStringLiteral(": ") + o.value(QStringLiteral("name")).toString();
                    QTest::newRow(qPrintable(name)) << o;
                }
            }
        }
    }

    void scenarios() {
        QFETCH(QJsonObject, scenario);
        Run run;
        QVERIFY2(run.setUp(scenario), qPrintable(run.error));
        // Gate 2: the state at each undo level (QMap: by level). An undo or redo among the steps
        // must give back the state recorded at its level; a new edit replaces the levels above.
        QMap<int, QByteArray> states{{run.timeline.history().undoCount(), run.hash()}};
        // A step that makes several undo steps (Audio Punch-In, one per punch-in) leaves the levels
        // between unrecorded: each is recorded the first time undo or redo reaches it, and compared
        // after that.
        auto same = [&](int level) {
            if (!states.contains(level)) states.insert(level, run.hash());
            return run.hash() == states.value(level);
        };
        for (const QJsonValue& v : scenario.value(QStringLiteral("steps")).toArray()) {
            const QJsonObject o = v.toObject();
            const int before = run.timeline.history().undoCount();
            QVERIFY2(run.step(o), qPrintable(run.error));
            const int count = run.timeline.history().undoCount();
            const QString id = o.value(QStringLiteral("command")).toString();
            if (count != before && (id == QLatin1String("edit.undo") || id == QLatin1String("edit.redo"))) {
                QVERIFY2(same(count), qPrintable(QStringLiteral("%1 to level %2").arg(id).arg(count)));
            } else {
                // A new step, or a change that is not an undo step (a sync lock, a track's lock),
                // which is part of the state at its level.
                if (count != before) {
                    while (!states.isEmpty() && states.lastKey() > count) states.remove(states.lastKey());
                }
                states.insert(count, run.hash());
            }
        }
        const QJsonObject expected = scenario.value(QStringLiteral("expect")).toObject();
        const QJsonObject actual = run.recordTracks();
        // Where the monitors are, and what the Source monitor shows (Match Frame, p.432-434).
        const QJsonObject monitors = scenario.value(QStringLiteral("expect_monitors")).toObject();
        for (const QString& side : {QStringLiteral("source"), QStringLiteral("record")}) {
            if (!monitors.contains(side)) continue;
            const QJsonObject want = monitors.value(side).toObject();
            const model::MonitorState& m = run.composer.state(run.monitorOf(side));
            if (want.contains(QStringLiteral("position"))) QCOMPARE(m.position(), want.value(QStringLiteral("position")).toInteger());
            if (want.contains(QStringLiteral("clip"))) {
                QVERIFY(m.current());
                QCOMPARE(m.current()->item.name, want.value(QStringLiteral("clip")).toString());
            }
            if (want.contains(QStringLiteral("in"))) {
                const QJsonValue in = want.value(QStringLiteral("in"));
                QCOMPARE(m.in().has_value(), !in.isNull());
                if (m.in()) QCOMPARE(*m.in(), in.toInteger());
            }
            if (want.contains(QStringLiteral("out"))) {
                const QJsonValue out = want.value(QStringLiteral("out"));
                QCOMPARE(m.out().has_value(), !out.isNull());
                if (m.out()) QCOMPARE(*m.out(), out.toInteger());
            }
        }
        // The sequence's length, trailing filler included.
        if (scenario.contains(QStringLiteral("expect_duration"))) {
            const model::Sequence s = model::Sequence::fromItem(run.composer.state(MonitorId::Record).current()->item);
            QCOMPARE(s.duration(), scenario.value(QStringLiteral("expect_duration")).toInteger());
        }
        // Track formats ("mono", "stereo", "5.1", "7.1") and the channels the material comes from.
        const QJsonObject formats = scenario.value(QStringLiteral("expect_formats")).toObject();
        const QJsonObject channels = scenario.value(QStringLiteral("expect_channels")).toObject();
        if (!formats.isEmpty() || !channels.isEmpty()) {
            const model::Sequence s = model::Sequence::fromItem(run.composer.state(MonitorId::Record).current()->item);
            for (auto it = formats.begin(); it != formats.end(); ++it) {
                const model::Track* t = s.track(it.key());
                QVERIFY2(t, qPrintable(it.key()));
                QCOMPARE(model::formatName(t->format).toLower(), it.value().toString());
            }
            // An Adaptive clip's channel gains, a list for each material segment ([] when they are one).
            const QJsonObject gains = scenario.value(QStringLiteral("expect_channel_gains")).toObject();
            for (auto it = gains.begin(); it != gains.end(); ++it) {
                const model::Track* t = s.track(it.key());
                QVERIFY2(t, qPrintable(it.key()));
                QJsonArray got;
                for (const model::Segment& g : t->segments) {
                    if (g.isFiller()) continue;
                    QJsonArray one;
                    for (double d : g.channelGains) one.append(d);
                    got.append(one);
                }
                QCOMPARE(got, it.value().toArray());
            }
            // An Adaptive clip's AudioSuite effect on each channel (model::channelSegment), null for none.
            const QJsonObject channelSuites = scenario.value(QStringLiteral("expect_channel_audiosuites")).toObject();
            for (auto it = channelSuites.begin(); it != channelSuites.end(); ++it) {
                const model::Track* t = s.track(it.key());
                QVERIFY2(t, qPrintable(it.key()));
                QJsonArray got;
                for (const model::Segment& g : t->segments) {
                    if (g.isFiller()) continue;
                    QJsonArray one;
                    for (int k = 0; k < g.channels; ++k) {
                        const model::Segment c = model::channelSegment(g, k);
                        one.append(c.audioSuite ? QJsonValue(c.audioSuite->effect) : QJsonValue());
                    }
                    got.append(one);
                }
                QCOMPARE(got, it.value().toArray());
            }
            // The channels each material segment of an Adaptive track holds (Segment::channels).
            const QJsonObject counts = scenario.value(QStringLiteral("expect_channel_counts")).toObject();
            for (auto it = counts.begin(); it != counts.end(); ++it) {
                const model::Track* t = s.track(it.key());
                QVERIFY2(t, qPrintable(it.key()));
                QJsonArray got;
                for (const model::Segment& g : t->segments) {
                    if (!g.isFiller()) got.append(model::segmentChannels(*t, g));
                }
                QCOMPARE(got, it.value().toArray());
            }
            for (auto it = channels.begin(); it != channels.end(); ++it) {
                const model::Track* t = s.track(it.key());
                QVERIFY2(t, qPrintable(it.key()));
                QJsonArray got;
                for (const model::Segment& g : t->segments) {
                    if (!g.isFiller()) got.append(g.sourceTrack);
                }
                QCOMPARE(got, it.value().toArray());
            }
        }
        // Local clip colours: per track, each material segment's ("" for none).
        const QJsonObject locals = scenario.value(QStringLiteral("expect_local_colors")).toObject();
        if (!locals.isEmpty()) {
            const model::Sequence s = model::Sequence::fromItem(run.composer.state(MonitorId::Record).current()->item);
            for (auto it = locals.begin(); it != locals.end(); ++it) {
                const model::Track* t = s.track(it.key());
                QVERIFY2(t, qPrintable(it.key()));
                QJsonArray got;
                for (const model::Segment& g : t->segments) {
                    if (!g.isFiller()) got.append(g.localColor);
                }
                QCOMPARE(got, it.value().toArray());
            }
        }
        // Color Correction mode corrections: per track, whether each material segment has one.
        const QJsonObject corrected = scenario.value(QStringLiteral("expect_corrected")).toObject();
        if (!corrected.isEmpty()) {
            const model::Sequence s = model::Sequence::fromItem(run.composer.state(MonitorId::Record).current()->item);
            for (auto it = corrected.begin(); it != corrected.end(); ++it) {
                const model::Track* t = s.track(it.key());
                QVERIFY2(t, qPrintable(it.key()));
                QJsonArray got;
                for (const model::Segment& g : t->segments) {
                    if (!g.isFiller()) got.append(g.hasCorrection());
                }
                QCOMPARE(got, it.value().toArray());
            }
        }
        // The relationships: per track, each material segment's Source and Program relationship keys, "" for a side
        // without a correction ("sourceTape/", "/programTrack", "/").
        const QJsonObject relations = scenario.value(QStringLiteral("expect_relationships")).toObject();
        if (!relations.isEmpty()) {
            const model::Sequence s = model::Sequence::fromItem(run.composer.state(MonitorId::Record).current()->item);
            for (auto it = relations.begin(); it != relations.end(); ++it) {
                const model::Track* t = s.track(it.key());
                QVERIFY2(t, qPrintable(it.key()));
                QJsonArray got;
                for (const model::Segment& g : t->segments) {
                    if (g.isFiller()) continue;
                    got.append((g.sourceCorrection.isEmpty() ? QString() : model::relationshipKey(g.sourceRelationship)) + QLatin1Char('/') +
                               (g.programCorrection.isEmpty() ? QString() : model::relationshipKey(g.programRelationship)));
                }
                QCOMPARE(got, it.value().toArray());
            }
        }
        // Timeline Clip Notes: per track, each material segment's ("" for none).
        const QJsonObject notes = scenario.value(QStringLiteral("expect_notes")).toObject();
        if (!notes.isEmpty()) {
            const model::Sequence s = model::Sequence::fromItem(run.composer.state(MonitorId::Record).current()->item);
            for (auto it = notes.begin(); it != notes.end(); ++it) {
                const model::Track* t = s.track(it.key());
                QVERIFY2(t, qPrintable(it.key()));
                QJsonArray got;
                for (const model::Segment& g : t->segments) {
                    if (!g.isFiller()) got.append(g.note);
                }
                QCOMPARE(got, it.value().toArray());
            }
        }
        // The notes' fields: per track, each material segment's [id, type, color, text] (2026.12 guide p.482).
        const QJsonObject fields = scenario.value(QStringLiteral("expect_note_fields")).toObject();
        if (!fields.isEmpty()) {
            const model::Sequence s = model::Sequence::fromItem(run.composer.state(MonitorId::Record).current()->item);
            for (auto it = fields.begin(); it != fields.end(); ++it) {
                const model::Track* t = s.track(it.key());
                QVERIFY2(t, qPrintable(it.key()));
                QJsonArray got;
                for (const model::Segment& g : t->segments) {
                    if (!g.isFiller()) got.append(QJsonArray{g.noteId, g.noteType, g.noteColor, g.note});
                }
                QCOMPARE(got, it.value().toArray());
            }
        }
        // Surround pans: per track, each material segment's pans (as the composition JSON writes them).
        const QJsonObject pans = scenario.value(QStringLiteral("expect_surround")).toObject();
        if (!pans.isEmpty()) {
            const model::Sequence s = model::Sequence::fromItem(run.composer.state(MonitorId::Record).current()->item);
            for (auto it = pans.begin(); it != pans.end(); ++it) {
                const model::Track* t = s.track(it.key());
                QVERIFY2(t, qPrintable(it.key()));
                QJsonArray got;
                for (const model::Segment& g : t->segments) {
                    if (g.isFiller()) continue;
                    QJsonArray each;
                    for (const model::SurroundPan& p : g.surround) each.append(model::surroundPanToJson(p));
                    got.append(each);
                }
                QCOMPARE(got, it.value().toArray());
            }
        }
        // Clip gain and pan: per track, each material segment's [gain, pan], the pan null without
        // one of its own.
        const QJsonObject clipAudio = scenario.value(QStringLiteral("expect_clip_audio")).toObject();
        if (!clipAudio.isEmpty()) {
            const model::Sequence s = model::Sequence::fromItem(run.composer.state(MonitorId::Record).current()->item);
            for (auto it = clipAudio.begin(); it != clipAudio.end(); ++it) {
                const model::Track* t = s.track(it.key());
                QVERIFY2(t, qPrintable(it.key()));
                QJsonArray got;
                for (const model::Segment& g : t->segments) {
                    if (!g.isFiller()) got.append(QJsonArray{g.gain, g.ownPan() ? QJsonValue(g.pan) : QJsonValue()});
                }
                QCOMPARE(got, it.value().toArray());
            }
        }
        // Spatial adapters (8.5a): each track's segments' Reformat attribute and FrameFlex Size, null for none.
        const QJsonObject spatial = scenario.value(QStringLiteral("expect_spatial")).toObject();
        if (!spatial.isEmpty()) {
            const model::Sequence s = model::Sequence::fromItem(run.composer.state(MonitorId::Record).current()->item);
            for (auto it = spatial.begin(); it != spatial.end(); ++it) {
                const model::Track* t = s.track(it.key());
                QVERIFY2(t, qPrintable(it.key()));
                QJsonArray got;
                for (const model::Segment& g : t->segments) {
                    if (g.isFiller()) continue;
                    if (!g.spatial) {
                        got.append(QJsonValue());
                    } else {
                        got.append(QJsonArray{model::reformatText(g.spatial->reformat),
                                              g.spatial->frameFlex ? QJsonValue(g.spatial->frameFlex->size) : QJsonValue()});
                    }
                }
                QCOMPARE(got, it.value().toArray());
            }
        }
        // LFE-only tracks.
        if (scenario.contains(QStringLiteral("expect_lfe_only"))) {
            const model::Sequence s = model::Sequence::fromItem(run.composer.state(MonitorId::Record).current()->item);
            QJsonArray got;
            for (const model::Track& t : s.tracks()) {
                if (t.lfeOnly) got.append(t.name());
            }
            QCOMPARE(got, scenario.value(QStringLiteral("expect_lfe_only")).toArray());
        }
        // The Sequence Mix Format.
        if (scenario.contains(QStringLiteral("expect_mix"))) {
            const model::Sequence s = model::Sequence::fromItem(run.composer.state(MonitorId::Record).current()->item);
            QCOMPARE(model::formatName(s.mixFormat()).toLower(), scenario.value(QStringLiteral("expect_mix")).toString());
        }
        // Audio Track Effect inserts: per track, the effect in each slot a-e, or null.
        const QJsonObject inserts = scenario.value(QStringLiteral("expect_inserts")).toObject();
        if (!inserts.isEmpty()) {
            const model::Sequence s = model::Sequence::fromItem(run.composer.state(MonitorId::Record).current()->item);
            for (auto it = inserts.begin(); it != inserts.end(); ++it) {
                const model::Track* t = s.track(it.key());
                QVERIFY2(t, qPrintable(it.key()));
                QJsonArray got;
                for (const auto& in : t->inserts) got.append(in ? QJsonValue(in->effect) : QJsonValue());
                QCOMPARE(got, it.value().toArray());
            }
        }
        for (auto it = expected.begin(); it != expected.end(); ++it) {
            const QByteArray got = QJsonDocument(actual.value(it.key()).toArray()).toJson(QJsonDocument::Compact);
            const QByteArray want = QJsonDocument(it.value().toArray()).toJson(QJsonDocument::Compact);
            QVERIFY2(got == want, qPrintable(QStringLiteral("%1: got %2, expected %3")
                                                 .arg(it.key(), QString::fromUtf8(got), QString::fromUtf8(want))));
        }
        // Undo back to the start, then redo as far as it goes: each level's state, in turn.
        while (run.timeline.history().canUndo()) {
            QVERIFY(run.timeline.perform(QStringLiteral("edit.undo")));
            const int level = run.timeline.history().undoCount();
            QVERIFY2(same(level), qPrintable(QStringLiteral("undo to level %1").arg(level)));
        }
        while (run.timeline.history().canRedo()) {
            QVERIFY(run.timeline.perform(QStringLiteral("edit.redo")));
            const int level = run.timeline.history().undoCount();
            QVERIFY2(same(level), qPrintable(QStringLiteral("redo to level %1").arg(level)));
        }
    }
};

QTEST_MAIN(TestScenarios)
#include "tst_scenarios.moc"
