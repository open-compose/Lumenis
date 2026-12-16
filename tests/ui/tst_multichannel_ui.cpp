// Multichannel tracks in the application (Editing Guide p.279-281, p.671-672, p.734-736;
// docs/spec/multichannel.md): the Modify dialog's Set Multichannel Audio, Clip > Modify > Modify Clip
// on a bin's selection, and Split Track to Mono leaving a copy of the sequence in its bin. Editing and
// splitting are also in the edit scenarios (tests/scenarios/12-multichannel.json); the model in
// tests/model/tst_multichannel.cpp. Surround mixing's Audio Mixer buttons and the Audio Mixdown
// dialog's surround formats (docs/spec/surround.md) are here too; the mixing itself is in
// tests/media/tst_surround.cpp.
#include "lumenis/ext/provider.h"
#include "lumenis/media/audio_fx.h"
#include "lumenis/media/managed.h"
#include "lumenis/model/audio_suite.h"
#include "lumenis/model/bin.h"
#include "lumenis/model/multichannel.h"
#include "lumenis/model/sequence.h"
#include "lumenis/ui/audio_tools.h"
#include "lumenis/ui/bin_container.h"
#include "lumenis/ui/bin_view.h"
#include "lumenis/ui/command_registry.h"
#include "lumenis/ui/composer.h"
#include "lumenis/ui/insert_track_dialog.h"
#include "lumenis/ui/main_window.h"
#include "lumenis/ui/mixdown_dialog.h"
#include "lumenis/ui/modify_dialog.h"
#include "lumenis/ui/settings.h"
#include "lumenis/ui/set_multichannel_dialog.h"
#include "lumenis/ui/theme.h"
#include "lumenis/ui/timeline.h"

#include <QAction>
#include <QApplication>
#include <QComboBox>
#include <QDial>
#include <QLabel>
#include <QTableWidget>
#include <QLineEdit>
#include <QDir>
#include <QRadioButton>
#include <QMenu>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QToolButton>

using namespace lumenis;
using namespace lumenis::ui;
using lumenis::model::AudioFormat;
using lumenis::model::BinItem;
using lumenis::model::BinItemKind;

namespace {

BinItem clip(const char* id, const char* tracks, const char* formats = "") {
    BinItem c;
    c.id = QString::fromLatin1(id);
    c.name = QString::fromLatin1(id);
    c.kind = BinItemKind::MasterClip;
    c.editRate = Rational(25);
    c.durationFrames = 50;
    c.fields.insert(QStringLiteral("Tracks"), QString::fromLatin1(tracks));
    if (*formats) c.fields.insert(QStringLiteral("Track Formats"), QString::fromLatin1(formats));
    return c;
}

} // namespace

class TestMultichannelUi : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() { applyTheme(*qApp); }

    // Set Multichannel Audio (p.671-672).
    void modifyDialog() {
        const QList<BinItem> clips{clip("one", "V1 A1-8", "Stereo A1A2"), clip("two", "A1-6")};
        ModifyDialog d(clips);
        // The options, Set Multichannel Audio the one available (p.280).
        QCOMPARE(d.optionsMenu()->currentText(), QStringLiteral("Set Multichannel Audio"));
        QCOMPARE(d.optionsMenu()->count(), 12);
        // Four pairs; the clips differ on A1A2, so it starts Mixed.
        QCOMPARE(d.pairCount(), 4);
        QVERIFY(!d.pairFormat(0));
        QCOMPARE(d.formatButton(0)->text(), QStringLiteral("Mixed"));
        QCOMPARE(d.pairFormat(1), std::optional(AudioFormat::Mono));
        // Mixed changes nothing.
        QStringList errors;
        QList<BinItem> out = d.apply(clips, &errors);
        QCOMPARE(out.size(), 2);
        QCOMPARE(out.at(0).fields.value(QStringLiteral("Track Formats")), QStringLiteral("Stereo A1A2"));
        QVERIFY(!out.at(1).fields.contains(QStringLiteral("Track Formats")));
        // Clicking cycles: Mono, Stereo, 5.1 (three pairs, their buttons dimmed), 7.1, Mono.
        d.formatButton(1)->click();
        QCOMPARE(d.pairFormat(1), std::optional(AudioFormat::Stereo));
        d.formatButton(1)->click();
        QCOMPARE(d.pairFormat(1), std::optional(AudioFormat::Surround51));
        QVERIFY(d.covered(2) && d.covered(3));
        QVERIFY(!d.formatButton(2)->isEnabled());
        d.formatButton(1)->click(); // 7.1 does not fit from A3 in eight tracks
        QCOMPARE(d.pairFormat(1), std::optional(AudioFormat::Mono));
        QVERIFY(!d.covered(2));
        // 5.1 on A3-A8 for both: it fits the first clip but not the six-track second one.
        d.setPairFormat(1, AudioFormat::Surround51);
        d.setPairFormat(0, AudioFormat::Mono);
        out = d.apply(clips, &errors);
        QCOMPARE(out.size(), 1);
        QCOMPARE(out.first().fields.value(QStringLiteral("Track Formats")), QStringLiteral("5.1 A3A4A5A6A7A8"));
        QCOMPARE(errors.size(), 1);
        QVERIFY(errors.first().startsWith(QLatin1String("two")));
        // Sequences and subclips cannot be modified (p.672).
        BinItem sub = clip("sub", "A1-2");
        sub.kind = BinItemKind::Subclip;
        errors.clear();
        ModifyDialog subDialog({sub});
        subDialog.setPairFormat(0, AudioFormat::Stereo);
        QVERIFY(subDialog.apply({sub}, &errors).isEmpty());
        QCOMPARE(errors.size(), 1);
    }

    // Clip > Modify > Modify Clip on the bin's selection, and Split Track to Mono keeping a copy.
    void inTheApplication() {
        QTemporaryDir dir;
        ext::ProviderRegistry providers;
        CommandRegistry commands;
        commands.loadBuiltin();
        MainWindow window(commands, providers);
        window.resize(1200, 760);
        window.show();
        window.settings().setUser(dir.filePath(QStringLiteral("Users")), QStringLiteral("ed"));
        model::ProjectEntry project;
        project.folder = dir.filePath(QStringLiteral("Film"));
        project.settings.name = QStringLiteral("Film");
        project.settings.format.editRate = Rational(25);
        QDir().mkpath(project.folder);
        window.setProject(project);
        QCoreApplication::processEvents();
        const QString binId = window.binContainer().newBin();
        BinDocument* bin = window.binContainer().openBin(binId);
        QVERIFY(bin);
        bin->addItem(clip("band", "V1 A1-4"));
        BinView* view = window.binContainer().viewFor(bin);
        QVERIFY(view);
        view->selectIds({QStringLiteral("band")});
        window.setModifyHook([](ModifyDialog& d) {
            d.setPairFormat(0, AudioFormat::Stereo);
            return true;
        });
        QVERIFY(commands.action(QStringLiteral("clip.modify.modify_clip"))->isEnabled());
        commands.action(QStringLiteral("clip.modify.modify_clip"))->trigger();
        QCOMPARE(bin->bin().item(QStringLiteral("band"))->fields.value(QStringLiteral("Track Formats")), QStringLiteral("Stereo A1A2"));
        // The source tracks follow: A1 stereo, A2 and A3 the other channels.
        QCOMPARE(model::sourceTracksOf(*bin->bin().item(QStringLiteral("band"))), (QStringList{"V1", "A1", "A2", "A3"}));

        // A sequence with a stereo track; Split All Tracks leaves the copy in the bin.
        BinItem seqItem = model::newSequence(bin->bin(), Rational(25), QDateTime::currentDateTimeUtc());
        model::Sequence seq = model::Sequence::withDefaultTracks();
        model::Segment s;
        s.clipId = QStringLiteral("band");
        s.binId = binId;
        s.name = QStringLiteral("band");
        s.sourceTrack = QStringLiteral("A1");
        s.length = 10;
        seq.ensureTrack(QStringLiteral("A3"), AudioFormat::Stereo)->segments = {s};
        seq.storeIn(seqItem);
        bin->addItem(seqItem);
        window.composer().load(MonitorId::Record, binId, seqItem);
        const int items = static_cast<int>(bin->bin().items.size());
        commands.action(QStringLiteral("timeline.split_all_tracks"))->trigger();
        const model::Sequence after = model::Sequence::fromItem(window.composer().state(MonitorId::Record).current()->item);
        QCOMPARE(after.track(QStringLiteral("A3"))->format, AudioFormat::Mono);
        QVERIFY(after.track(QStringLiteral("A4")));
        QCOMPARE(static_cast<int>(bin->bin().items.size()), items + 1);
        QVERIFY(bin->bin().items.last().name.startsWith(seqItem.name + QStringLiteral(".Copy")));
        // Nothing left to split.
        QVERIFY(!window.timeline().splitTracksToMono(QString()));
        QVERIFY(!window.timeline().lastMessage().isEmpty());

        // The Sequence Mix Format button (p.686): an undoable change to the sequence.
        AudioMixer& mixer = window.audioMixer();
        QToolButton* format = mixer.sequenceMixButton();
        QVERIFY(format->isEnabled());
        QCOMPARE(format->text(), QStringLiteral("Stereo Sequence"));
        QCOMPARE(format->menu()->actions().size(), 3);
        format->menu()->findChild<QAction*>(QStringLiteral("sequenceMix:5.1"))->trigger();
        auto mixFormat = [&window] {
            return model::Sequence::fromItem(window.composer().state(MonitorId::Record).current()->item).mixFormat();
        };
        QCOMPARE(mixFormat(), AudioFormat::Surround51);
        QCOMPARE(format->text(), QStringLiteral("5.1 Sequence"));
        QVERIFY(!mixer.setSequenceMixFormat(AudioFormat::Surround51)); // no change
        QVERIFY(window.timeline().perform(QStringLiteral("edit.undo")));
        QCOMPARE(mixFormat(), AudioFormat::Stereo);
        QCOMPARE(format->text(), QStringLiteral("Stereo Sequence"));
        QVERIFY(mixer.setSequenceMixFormat(AudioFormat::Surround71));

        // The Mix Mode Selection button (p.689, p.691-692): its choice is the Audio Project setting.
        QToolButton* mix = mixer.mixModeButton();
        QCOMPARE(mix->menu()->findChildren<QAction*>().size() >= 10, true);
        mix->menu()->findChild<QAction*>(QStringLiteral("mixMode:5.1-smpte"))->trigger();
        QCOMPARE(mixer.monitorMix(), media::MonitorMix::Smpte51);
        QCOMPARE(mix->text(), QStringLiteral("5.1 SMPTE"));
        QCOMPARE(window.settings().text(QStringLiteral("Audio Project"), QStringLiteral("mixMode")), QStringLiteral("5.1-smpte"));
        mixer.setMixMode(QStringLiteral("direct")); // not one of ours: ignored
        QCOMPARE(mixer.monitorMix(), media::MonitorMix::Smpte51);
        // What plays is the sequence's 7.1 mix on 5.1 SMPTE speakers.
        const auto playing = window.mixOf(*window.composer().state(MonitorId::Record).current(), {});
        QCOMPARE(playing->channels(), 6);
        QCOMPARE(playing->monitor(), media::MonitorMix::Smpte51);
        QCOMPARE(playing->rightChannel(), 1);
        mixer.setMixMode(QStringLiteral("stereo"));
    }

    // The Audio Mixdown dialog's Stereo, 5.1 and 7.1 (p.732): "a stereo or surround sound mixdown
    // goes to the next available stereo or surround sound track", else a new one.
    // Clip > Modify > Set Format on a sequence (p.1294; 8.7c1): the dialog starts on it for sequences, the project's
    // format first; another edit rate duplicates the sequence, the same one modifies it.
    void setFormatOnSequences() {
        QTemporaryDir dir;
        ext::ProviderRegistry providers;
        CommandRegistry commands;
        commands.loadBuiltin();
        MainWindow window(commands, providers);
        window.settings().setUser(dir.filePath(QStringLiteral("Users")), QStringLiteral("ed"));
        model::ProjectEntry project;
        project.folder = dir.filePath(QStringLiteral("Film"));
        project.settings.name = QStringLiteral("Film");
        project.settings.format.editRate = Rational(25);
        QDir().mkpath(project.folder);
        window.setProject(project);
        QCoreApplication::processEvents();
        const QString binId = window.binContainer().newBin();
        BinDocument* bin = window.binContainer().openBin(binId);
        QVERIFY(bin);
        BinItem seqItem = model::newSequence(bin->bin(), Rational(25), QDateTime::currentDateTimeUtc());
        seqItem.name = QStringLiteral("Cut");
        model::Sequence seq = model::Sequence::withDefaultTracks();
        model::Segment s;
        s.clipId = QStringLiteral("band");
        s.name = QStringLiteral("band");
        s.sourceTrack = QStringLiteral("V1");
        s.length = 50;
        seq.track(QStringLiteral("V1"))->segments = {s};
        seq.storeIn(seqItem);
        bin->addItem(seqItem);
        BinView* view = window.binContainer().viewFor(bin);
        QVERIFY(view);
        view->selectIds({seqItem.id});
        auto indexOf = [](const ModifyDialog& d, const std::string& label) {
            const QList<ProjectFormat> list = d.formats();
            for (int i = 0; i < list.size(); ++i) {
                if (list.at(i).label() == label) return i;
            }
            return -1;
        };
        bool startedOnSetFormat = false;
        std::string first;
        window.setModifyHook([&](ModifyDialog& d) {
            startedOnSetFormat = d.setsFormat();
            first = d.formats().first().label();
            d.chooseFormat(indexOf(d, "1080p/24"));
            return true;
        });
        const int items = static_cast<int>(bin->bin().items.size());
        QCOMPARE(window.modifySelection(), 1);
        QVERIFY(startedOnSetFormat);
        QCOMPARE(first, project.settings.format.label());
        QCOMPARE(static_cast<int>(bin->bin().items.size()), items + 1);
        const BinItem& made = bin->bin().items.last();
        QCOMPARE(made.name, QStringLiteral("Cut 24 fps"));
        QCOMPARE(made.editRate, Rational(24));
        QCOMPARE(made.durationFrames, 48);
        // The same edit rate: modified in place.
        window.setModifyHook([&](ModifyDialog& d) {
            d.chooseFormat(indexOf(d, "1080i/50"));
            return true;
        });
        view->selectIds({seqItem.id});
        QCOMPARE(window.modifySelection(), 1);
        QCOMPARE(static_cast<int>(bin->bin().items.size()), items + 1);
        QCOMPARE(bin->bin().item(seqItem.id)->fields.value(QStringLiteral("Format")), QStringLiteral("1080i/50"));
    }

    // Timeline > New > Audio Track > Adaptive and Insert Track (2026.12 guide p.673).
    void adaptiveTracks() {
        QTemporaryDir dir;
        ext::ProviderRegistry providers;
        CommandRegistry commands;
        commands.loadBuiltin();
        MainWindow window(commands, providers);
        window.settings().setUser(dir.filePath(QStringLiteral("Users")), QStringLiteral("ed"));
        model::ProjectEntry project;
        project.folder = dir.filePath(QStringLiteral("Film"));
        project.settings.name = QStringLiteral("Film");
        project.settings.format.editRate = Rational(25);
        QDir().mkpath(project.folder);
        window.setProject(project);
        QCoreApplication::processEvents();
        window.binContainer().openBin(window.binContainer().newBin());
        commands.action(QStringLiteral("timeline.new.sequence"))->trigger();
        QCoreApplication::processEvents();
        QVERIFY(window.composer().state(MonitorId::Record).current());
        auto record = [&] { return model::Sequence::fromItem(window.composer().state(MonitorId::Record).current()->item); };
        const model::Sequence before = record();
        const int audioBefore = static_cast<int>(std::count_if(before.tracks().cbegin(), before.tracks().cend(),
                                                               [](const model::Track& t) { return t.kind == model::TrackKind::Audio; }));
        commands.action(QStringLiteral("timeline.new.audio_track.adaptive"))->trigger();
        const QString added = QStringLiteral("A%1").arg(audioBefore + 1);
        QVERIFY(record().track(added));
        QCOMPARE(record().track(added)->format, AudioFormat::Adaptive);

        // The dialog: Adaptive chosen, the Track Num menu 1 to the next free number.
        InsertTrackDialog dialog(record());
        QCOMPARE(dialog.choice().kind, model::TrackKind::Audio);
        QCOMPARE(dialog.choice().format, AudioFormat::Adaptive);
        QCOMPARE(dialog.numberMenu()->count(), audioBefore + 2);
        QCOMPARE(dialog.choice().number, audioBefore + 2);
        dialog.typeMenu()->setCurrentIndex(dialog.typeMenu()->findText(QStringLiteral("Video")));
        QCOMPARE(dialog.choice().kind, model::TrackKind::Video);
        QCOMPARE(dialog.numberMenu()->count(), 2);
        // Timeline > New > Insert Track through the dialog's answer: an Adaptive track at A1.
        window.timeline().setInsertTrackAsk([](const model::Sequence&) {
            return std::optional<InsertTrackChoice>(InsertTrackChoice{model::TrackKind::Audio, AudioFormat::Adaptive, 1});
        });
        commands.action(QStringLiteral("timeline.new.insert_track"))->trigger();
        QCOMPARE(record().track(QStringLiteral("A1"))->format, AudioFormat::Adaptive);
        QCOMPARE(record().track(QStringLiteral("A%1").arg(audioBefore + 2))->format, AudioFormat::Adaptive);
        // The Timeline's right-click New menu has both.
        std::unique_ptr<QMenu> menu(window.timeline().contextMenu({}, std::nullopt));
        QStringList texts;
        for (QMenu* m : menu->findChildren<QMenu*>())
            for (QAction* a : m->actions()) texts << a->text();
        QVERIFY(texts.contains(QStringLiteral("Adaptive")));
        QVERIFY(texts.contains(QStringLiteral("Insert Track")));
    }

    // "You can expand an Adaptive clip to view and edit its individual channels, or step into the track" (2026.12 guide
    // p.673): double-click in the Record and Source Timelines, Step In/Out, the refusals, the waveform options.
    void adaptiveChannels() {
        QTemporaryDir dir;
        ext::ProviderRegistry providers;
        CommandRegistry commands;
        commands.loadBuiltin();
        MainWindow window(commands, providers);
        window.settings().setUser(dir.filePath(QStringLiteral("Users")), QStringLiteral("ed"));
        model::ProjectEntry project;
        project.folder = dir.filePath(QStringLiteral("Film"));
        project.settings.name = QStringLiteral("Film");
        project.settings.format.editRate = Rational(25);
        QDir().mkpath(project.folder);
        window.setProject(project);
        QCoreApplication::processEvents();
        const QString binId = window.binContainer().newBin();
        BinDocument* bin = window.binContainer().openBin(binId);
        BinItem poly;
        poly.id = QStringLiteral("poly");
        poly.name = QStringLiteral("Poly");
        poly.kind = BinItemKind::MasterClip;
        poly.editRate = Rational(25);
        poly.durationFrames = 50;
        poly.fields.insert(QStringLiteral("Tracks"), QStringLiteral("A1-4"));
        poly.fields.insert(QStringLiteral("Track Formats"), QStringLiteral("Adaptive A1A2A3A4"));
        bin->addItem(poly);
        commands.action(QStringLiteral("timeline.new.sequence"))->trigger();
        QCoreApplication::processEvents();
        Timeline& timeline = window.timeline();
        Composer& composer = window.composer();
        const QString sequenceId = composer.state(MonitorId::Record).current()->item.id;
        auto record = [&] { return model::Sequence::fromItem(composer.state(MonitorId::Record).current()->item); };
        auto stored = [&] { return model::Sequence::fromItem(*bin->bin().item(sequenceId)); };
        // A1 an Adaptive track with a four-channel clip from frame 10, A2 mono.
        QVERIFY(timeline.changeRecordSequence(QStringLiteral("Setup"), [](model::Sequence& s) {
            for (const model::Track& t : s.tracks()) {
                if (t.kind == model::TrackKind::Audio) s.removeTrack(t.name());
            }
            model::Segment clip;
            clip.clipId = QStringLiteral("poly");
            clip.binId = QStringLiteral("bin");
            clip.name = QStringLiteral("Poly");
            clip.sourceTrack = QStringLiteral("A1");
            clip.length = 20;
            clip.channels = 4;
            s.ensureTrack(QStringLiteral("A1"), AudioFormat::Adaptive)->segments = {model::Segment::filler(10), clip};
            clip.sourceTrack = QStringLiteral("A3");
            clip.channels = 0;
            clip.length = 30;
            s.ensureTrack(QStringLiteral("A2"))->segments = {clip};
            return true;
        }));
        const model::Sequence original = stored();

        // Double-click the clip: its four channels under A1, A2 moved to A6, the Record monitor showing them.
        QVERIFY(!timeline.doubleClickTrack(QStringLiteral("A1"), 3)); // filler
        QVERIFY(timeline.doubleClickTrack(QStringLiteral("A1"), 15));
        QVERIFY(timeline.areChannelsShown());
        QVERIFY(!timeline.areChannelsSteppedIn());
        QVERIFY(composer.state(MonitorId::Record).current()->item.id.contains(QLatin1String("/channels:A1:10")));
        QCOMPARE(record().trackNames().filter(QStringLiteral("A")), (QStringList{"A1", "A2", "A3", "A4", "A5", "A6"}));
        QVERIFY(timeline.isChannelRow(QStringLiteral("A2")));
        QVERIFY(!timeline.isMonitored(QStringLiteral("A3"))); // the Adaptive track plays them
        QVERIFY(timeline.isMonitored(QStringLiteral("A1")));
        QCOMPARE(timeline.channelFrames(), (std::pair<std::int64_t, std::int64_t>{10, 30}));
        QCOMPARE(record().track(QStringLiteral("A5"))->segments.last().sourceTrack, QStringLiteral("A4"));
        // A change to a channel track alone is refused; one to another track goes to the bin, without the channels.
        QVERIFY(!timeline.changeRecordSequence(QStringLiteral("Pan"), [](model::Sequence& s) {
            s.track(QStringLiteral("A3"))->segments.last().pan = 40; // a channel's gain alone is kept (adaptiveControls)
            return true;
        }));
        QVERIFY(!timeline.lastMessage().isEmpty());
        QCOMPARE(stored(), original);
        QVERIFY(timeline.changeRecordSequence(QStringLiteral("Gain"), [](model::Sequence& s) {
            s.track(QStringLiteral("A6"))->segments.first().gain = -6;
            return true;
        }));
        QCOMPARE(stored().trackNames().filter(QStringLiteral("A")), (QStringList{"A1", "A2"}));
        QCOMPARE(stored().track(QStringLiteral("A2"))->segments.first().gain, -6.0);
        QVERIFY(timeline.areChannelsShown());
        commands.action(QStringLiteral("edit.undo"))->trigger();
        QCOMPARE(stored(), original);
        // Double-click the clip again: closed.
        QVERIFY(timeline.doubleClickTrack(QStringLiteral("A1"), 12));
        QVERIFY(!timeline.areChannelsShown());
        QCOMPARE(composer.state(MonitorId::Record).current()->item.id, sequenceId);

        // Step In on the selected Adaptive track; no new Adaptive track inside; Step Out.
        timeline.patch().setRecordSelected(QStringLiteral("A1"), true);
        QVERIFY(timeline.stepIn());
        QVERIFY(timeline.areChannelsSteppedIn());
        QCOMPARE(record().track(QStringLiteral("A2"))->customName, QStringLiteral("A1.1"));
        QVERIFY(!timeline.channelFrames());
        const int tracks = static_cast<int>(record().tracks().size());
        commands.action(QStringLiteral("timeline.new.audio_track.adaptive"))->trigger();
        QCOMPARE(static_cast<int>(record().tracks().size()), tracks);
        QVERIFY(timeline.lastMessage().contains(QLatin1String("stepped into")));
        QVERIFY(!timeline.insertTrack(model::TrackKind::Audio, 1, AudioFormat::Adaptive));
        QVERIFY(!timeline.doubleClickTrack(QStringLiteral("A1"), 15)); // stays until Step Out
        QVERIFY(timeline.stepOut());
        QVERIFY(!timeline.areChannelsShown());
        QCOMPARE(stored(), original);

        // The Source Timeline: the clip's Adaptive group as an Adaptive track, its channels on a double-click.
        composer.loadDefault(binId, *bin->bin().item(QStringLiteral("poly")));
        timeline.setShowSource(true);
        QCOMPARE(timeline.shown().track(QStringLiteral("A1"))->format, AudioFormat::Adaptive);
        QVERIFY(timeline.doubleClickTrack(QStringLiteral("A1"), 5));
        QVERIFY(timeline.areChannelsShown());
        QCOMPARE(timeline.shown().track(QStringLiteral("A4"))->segments.first().sourceTrack, QStringLiteral("A3"));
        QVERIFY(timeline.doubleClickTrack(QStringLiteral("A3"), 5)); // a channel track closes it too
        QVERIFY(!timeline.areChannelsShown());
        timeline.setShowSource(false);

        // Waveform Options: Show Mix for Adaptive, or Show Track for Adaptive; kept in the Timeline's view.
        QVERIFY(!timeline.display().adaptiveChannelWaveforms);
        QMenu* fast = timeline.fastMenu();
        QMenu* options = fast->findChild<QMenu*>(QStringLiteral("waveformOptions"));
        QVERIFY(options);
        QAction* showTrack = nullptr;
        for (QAction* a : options->actions()) {
            if (a->text() == QLatin1String("Show Track for Adaptive")) showTrack = a;
        }
        QVERIFY(showTrack);
        showTrack->trigger();
        QVERIFY(timeline.display().adaptiveChannelWaveforms);
        QVERIFY(Timeline::displayFromJson(Timeline::displayToJson(timeline.display())).adaptiveChannelWaveforms);
    }

    // "Clip Gain, Volume, Pan, and Effects on Adaptive Tracks" (What's New 2026.12 p.4; 2026.12 guide p.674): a gain on
    // one channel, "-- dB", the Audio Mixer stepped in, the Track Control panel's Clip Gain only, mono inserts only.
    void adaptiveControls() {
        QTemporaryDir dir;
        ext::ProviderRegistry providers;
        CommandRegistry commands;
        commands.loadBuiltin();
        MainWindow window(commands, providers);
        window.settings().setUser(dir.filePath(QStringLiteral("Users")), QStringLiteral("ed"));
        model::ProjectEntry project;
        project.folder = dir.filePath(QStringLiteral("Film"));
        project.settings.name = QStringLiteral("Film");
        project.settings.format.editRate = Rational(25);
        QDir().mkpath(project.folder);
        window.setProject(project);
        QCoreApplication::processEvents();
        const QString binId = window.binContainer().newBin();
        BinDocument* bin = window.binContainer().openBin(binId);
        commands.action(QStringLiteral("timeline.new.sequence"))->trigger();
        QCoreApplication::processEvents();
        Timeline& timeline = window.timeline();
        Composer& composer = window.composer();
        AudioMixer& mixer = window.audioMixer();
        const QString sequenceId = composer.state(MonitorId::Record).current()->item.id;
        auto stored = [&] { return model::Sequence::fromItem(*bin->bin().item(sequenceId)); };
        QVERIFY(timeline.changeRecordSequence(QStringLiteral("Setup"), [](model::Sequence& s) {
            for (const model::Track& t : s.tracks()) {
                if (t.kind == model::TrackKind::Audio) s.removeTrack(t.name());
            }
            model::Segment clip;
            clip.clipId = QStringLiteral("poly");
            clip.name = QStringLiteral("Poly");
            clip.sourceTrack = QStringLiteral("A1");
            clip.length = 20;
            clip.channels = 3;
            s.ensureTrack(QStringLiteral("A1"), AudioFormat::Adaptive)->segments = {clip};
            return true;
        }));
        composer.moveTo(MonitorId::Record, 5);
        mixer.setMode(AudioMixer::Mode::Auto);

        // Double-click: the channel tracks set clip gain only; a gain on one of them is that channel's.
        QVERIFY(timeline.doubleClickTrack(QStringLiteral("A1"), 5));
        mixer.refresh();
        QCOMPARE(mixer.mode(), AudioMixer::Mode::Auto); // only Step In switches the mode
        QVERIFY(mixer.strip(QStringLiteral("A3")));
        QVERIFY(mixer.strip(QStringLiteral("A3"))->panKnob()->isHidden());
        QVERIFY(!mixer.strip(QStringLiteral("A1"))->panKnob()->isHidden());
        std::unique_ptr<QMenu> data(timeline.trackAudioDataMenu(QStringLiteral("A3"), false, nullptr));
        QStringList items;
        for (QAction* a : data->actions()) items << a->text();
        QCOMPARE(items, QStringList{QStringLiteral("Clip Volume")});
        mixer.setMode(AudioMixer::Mode::Clip);
        QVERIFY(timeline.setClipAudio(QStringLiteral("A3"), -12.0, std::nullopt, false, QStringLiteral("Clip Gain")));
        QCOMPARE(stored().track(QStringLiteral("A1"))->segments.first().channelGains, (QList<double>{0, -12, 0}));
        mixer.refresh();
        QCOMPARE(mixer.strip(QStringLiteral("A1"))->levelBox()->text(), QStringLiteral("-- dB"));
        QCOMPARE(mixer.strip(QStringLiteral("A3"))->gain(), -12.0);
        QVERIFY(timeline.closeChannels());
        // Clip gain on the clip is every channel's again.
        QVERIFY(timeline.setClipAudio(QStringLiteral("A1"), -3.0, std::nullopt, false, QStringLiteral("Clip Gain")));
        QVERIFY(stored().track(QStringLiteral("A1"))->segments.first().channelGains.isEmpty());

        // Step In: Clip mode, Auto and Live unavailable, no pans; the mode comes back on Step Out.
        mixer.setMode(AudioMixer::Mode::Auto);
        timeline.patch().setRecordSelected(QStringLiteral("A1"), true);
        QVERIFY(timeline.stepIn());
        mixer.refresh();
        QCOMPARE(mixer.mode(), AudioMixer::Mode::Clip);
        QVERIFY(!mixer.modeButton(AudioMixer::Mode::Auto)->isEnabled());
        QVERIFY(!mixer.modeButton(AudioMixer::Mode::Live)->isEnabled());
        QVERIFY(mixer.strip(QStringLiteral("A1"))->panKnob()->isHidden());
        QVERIFY(timeline.stepOut());
        mixer.refresh();
        QCOMPARE(mixer.mode(), AudioMixer::Mode::Auto);
        QVERIFY(mixer.modeButton(AudioMixer::Mode::Auto)->isEnabled());

        // Inserts: mono effects only, the others refused with the guide's message and left out of the list.
        media::AudioEffectInfo stereo;
        stereo.id = QStringLiteral("test.stereo");
        stereo.name = QStringLiteral("Stereo Widener");
        stereo.category = QStringLiteral("Test");
        stereo.mono = false;
        media::registerAudioEffects({stereo}, [](const QString&) { return std::unique_ptr<media::AudioEffect>(); });
        QVERIFY(!timeline.setTrackInsert(QStringLiteral("A1"), 0, Timeline::newInsert(QStringLiteral("test.stereo")),
                                         QStringLiteral("Insert")));
        QCOMPARE(timeline.lastMessage(), QStringLiteral("Effect does not apply due to audio format mismatch."));
        QVERIFY(timeline.setTrackInsert(QStringLiteral("A1"), 0, Timeline::newInsert(QStringLiteral("builtin.trim")),
                                        QStringLiteral("Insert")));
        QVERIFY(stored().track(QStringLiteral("A1"))->inserts[0].has_value());
        QMenu fx;
        timeline.fillTrackEffectsMenu(&fx, QStringLiteral("A1"));
        QStringList categories;
        for (QMenu* m : fx.findChildren<QMenu*>()) categories << m->title();
        QVERIFY(!categories.contains(QStringLiteral("Test")));

        // AudioSuite on the Adaptive clip renders channel by channel (What's New 2026.12 p.4).
        QVERIFY(timeline.changeRecordSequence(QStringLiteral("AudioSuite"), [](model::Sequence& s) {
            return model::setAudioSuite(s, QStringLiteral("A1"), 0, 20,
                                        model::AudioSuiteEffect{QStringLiteral("builtin.gain"), QStringLiteral("Gain"), {}, {}, 0, 0, {}}) > 0;
        }));
        QStringList renderedTracks;
        const auto done = timeline.renderAudioSuite({QStringLiteral("A1")}, 0, 20, [&](const model::Segment& s, QString*) {
            renderedTracks << s.sourceTrack;
            model::AudioSuiteEffect e = *s.audioSuite;
            e.rendered = QStringLiteral("render-%1.wav").arg(s.sourceTrack);
            e.renderedKey = model::audioSuiteKey(s);
            return std::optional(e);
        });
        QCOMPARE(done, std::optional<int>(3));
        QCOMPARE(renderedTracks, (QStringList{"A1", "A2", "A3"}));
        QVERIFY(model::isRendered(stored().track(QStringLiteral("A1"))->segments.first()));

        // The meters: one wide bar for the Adaptive track, a bar a channel elsewhere (What's New 2026.12 p.4; p.693).
        QVERIFY(timeline.changeRecordSequence(QStringLiteral("Stereo"), [](model::Sequence& s) {
            s.ensureTrack(QStringLiteral("A2"), AudioFormat::Stereo);
            return true;
        }));
        mixer.refresh();
        StripMeter* wide = mixer.strip(QStringLiteral("A1"))->meter();
        QVERIFY(wide->isWide());
        QCOMPARE(wide->bars(), 1);
        QCOMPARE(mixer.strip(QStringLiteral("A2"))->meter()->bars(), 2);
        QVERIFY(!mixer.master()->meter());
        mixer.setTrackLevels({{QStringLiteral("A1"), 0.1f}, {QStringLiteral("A1#3"), 0.5f}, {QStringLiteral("A2#2"), 1.0f}});
        QVERIFY(std::abs(wide->levels().first() - 20.0 * std::log10(0.5)) < 1e-6);
        QCOMPARE(mixer.strip(QStringLiteral("A2"))->meter()->levels(), (QList<double>{-90.0, 0.0}));
        mixer.setTrackLevels({});
        QCOMPARE(wide->levels().first(), -90.0);
    }

    // Clip > Audio > Set Multichannel's redesigned dialog for several clips at once, its warning, and the Adaptive
    // mixdowns (2026.12 guide p.674-675; What's New 2026.12 p.5-6).
    void setMultichannelAndMixdowns() {
        QTemporaryDir dir;
        const QString drive = dir.filePath(QStringLiteral("Drive"));
        QDir().mkpath(drive);
        media::setExtraMediaDrives({drive});
        ext::ProviderRegistry providers;
        CommandRegistry commands;
        commands.loadBuiltin();
        MainWindow window(commands, providers);
        window.settings().setUser(dir.filePath(QStringLiteral("Users")), QStringLiteral("ed"));
        model::ProjectEntry project;
        project.folder = dir.filePath(QStringLiteral("Film"));
        project.settings.name = QStringLiteral("Film");
        project.settings.format.editRate = Rational(25);
        project.settings.format.width = 320;
        project.settings.format.height = 180;
        QDir().mkpath(project.folder);
        window.setProject(project);
        QCoreApplication::processEvents();
        const QString binId = window.binContainer().newBin();
        BinDocument* bin = window.binContainer().openBin(binId);
        auto clipOf = [](const QString& id, const QString& tracks) {
            BinItem c;
            c.id = id;
            c.name = id;
            c.kind = BinItemKind::MasterClip;
            c.editRate = Rational(25);
            c.durationFrames = 50;
            c.fields.insert(QStringLiteral("Tracks"), tracks);
            return c;
        };
        bin->addItem(clipOf(QStringLiteral("eight"), QStringLiteral("A1-8")));
        bin->addItem(clipOf(QStringLiteral("four"), QStringLiteral("A1-4")));
        BinItem sub = clipOf(QStringLiteral("sub"), QStringLiteral("A1-2"));
        sub.kind = BinItemKind::Subclip;
        bin->addItem(sub);

        // The dialog: the layout over the widest clip's channels, mono at first; formats and the Actions buttons.
        {
            SetMultichannelDialog dialog({*bin->bin().item(QStringLiteral("eight")), *bin->bin().item(QStringLiteral("four"))});
            QCOMPARE(dialog.channels(), 8);
            QCOMPARE(dialog.groups().size(), 8);
            QVERIFY(dialog.clipsLabel()->text().startsWith(QStringLiteral("2")));
            QVERIFY(dialog.formatMenu(0)->findText(QStringLiteral("Adaptive - 8")) >= 0);
            QVERIFY(dialog.formatMenu(1)->findText(QStringLiteral("Stereo")) < 0); // A2 starts no pair
            QVERIFY(dialog.setGroupFormat(0, AudioFormat::Adaptive, 8));
            QCOMPARE(dialog.groups().size(), 1);
            QCOMPARE(dialog.table()->rowCount(), 1);
            dialog.setShowAllChannels(true);
            QCOMPARE(dialog.table()->rowCount(), 8);
            QVERIFY(dialog.channelButton(6)->isChecked());
            dialog.channelButton(6)->click(); // Ch6 out, as pictured on p.6
            QCOMPARE(dialog.groups(), (QList<model::ChannelGroup>{{AudioFormat::Adaptive, 1, 5}, {AudioFormat::Mono, 6, 0},
                                                                   {AudioFormat::Adaptive, 7, 2}}));
            int supported = 0;
            const QList<BinItem> changed = dialog.apply({*bin->bin().item(QStringLiteral("eight")), *bin->bin().item(QStringLiteral("four"))}, &supported);
            QCOMPARE(supported, 2);
            QCOMPARE(changed.at(1).fields.value(QStringLiteral("Track Formats")), QStringLiteral("Adaptive A1A2A3A4"));
        }

        // Through the command, on three clips: 5.1 from A1 fits only the eight-channel clip. "Only 1 of 3 selected
        // clips support this edit." Don't warn again: no message the next time.
        window.binContainer().activeView()->selectIds({QStringLiteral("eight"), QStringLiteral("four"), QStringLiteral("sub")});
        window.setSetMultichannelHook([](SetMultichannelDialog& d) { return d.setGroupFormat(0, AudioFormat::Surround51); });
        QStringList warnings;
        window.setMultichannelWarningHook([&](const QString& text) {
            warnings << text;
            return true;
        });
        commands.action(QStringLiteral("clip.audio.set_multichannel"))->trigger();
        QCOMPARE(bin->bin().item(QStringLiteral("eight"))->fields.value(QStringLiteral("Track Formats")), QStringLiteral("5.1 A1A2A3A4A5A6"));
        QVERIFY(!bin->bin().item(QStringLiteral("four"))->fields.contains(QStringLiteral("Track Formats")));
        QCOMPARE(warnings, QStringList{QStringLiteral("Only 1 of 3 selected clips support this edit.")});
        QVERIFY(!window.settings().flag(QStringLiteral("Audio"), QStringLiteral("warnMultichannelEdit")));
        commands.action(QStringLiteral("clip.audio.set_multichannel"))->trigger();
        QCOMPARE(warnings.size(), 1);
        // Adaptive on the subclip too ("master clips and subclips").
        window.binContainer().activeView()->selectIds({QStringLiteral("sub")});
        window.setSetMultichannelHook([](SetMultichannelDialog& d) { return d.setGroupFormat(0, AudioFormat::Adaptive, 2); });
        QCOMPARE(window.setMultichannel(), 1);
        QCOMPARE(bin->bin().item(QStringLiteral("sub"))->fields.value(QStringLiteral("Track Formats")), QStringLiteral("Adaptive A1A2"));

        // The Audio Mixdown dialog's Adaptive and its Target Adaptive Track menu.
        AudioMixdownDialog::Setup setup;
        setup.sourceTracks = {QStringLiteral("A1"), QStringLiteral("A2")};
        setup.emptyTracks = {QStringLiteral("A3"), QStringLiteral("A4")};
        setup.formats = {{QStringLiteral("A4"), AudioFormat::Adaptive}};
        setup.bins = {{QStringLiteral("b"), QStringLiteral("Bin")}};
        AudioMixdownDialog mixdown(setup);
        mixdown.findChild<QRadioButton*>(QStringLiteral("mixdownFormat:Adaptive"))->click();
        QCOMPARE(mixdown.format(), media::MixdownFormat::Adaptive);
        QCOMPARE(mixdown.targetLabel()->text(), QStringLiteral("Target Adaptive Track"));
        QCOMPARE(mixdown.targetTracks(), QStringList{QStringLiteral("A4")});

        // Mixdown > Op1a-MXF Mixdown with Adaptive sound: an MXF OP1a master clip, its channels one Adaptive track.
        commands.action(QStringLiteral("timeline.new.sequence"))->trigger();
        QCoreApplication::processEvents();
        Timeline& timeline = window.timeline();
        const QString sequenceId = window.composer().state(MonitorId::Record).current()->item.id;
        QVERIFY(timeline.changeRecordSequence(QStringLiteral("Setup"), [](model::Sequence& seq) {
            model::Segment s;
            s.clipId = QStringLiteral("four");
            s.name = QStringLiteral("four");
            s.sourceTrack = QStringLiteral("A1");
            s.length = 10;
            seq.ensureTrack(QStringLiteral("A1"))->segments = {s};
            s.sourceTrack = QStringLiteral("A2");
            seq.ensureTrack(QStringLiteral("A2"))->segments = {s};
            seq.ensureTrack(QStringLiteral("A3"))->segments = {s};
            return true;
        }));
        window.binContainer().activeView()->selectIds({sequenceId});
        window.setOp1aMixdownHook([](Op1aMixdownDialog& d) {
            d.setAudioFormat(media::MixdownFormat::Adaptive);
            return true;
        });
        const auto made = window.op1aMixdown();
        QVERIFY(made);
        QCOMPARE(made->fields.value(QStringLiteral("Track Formats")), QStringLiteral("Adaptive A1A2A3"));
        QVERIFY(made->name.endsWith(QStringLiteral("Mixdown")));
    }

    void mixdownFormats() {
        AudioMixdownDialog::Setup setup;
        setup.sourceTracks = {QStringLiteral("A1")};
        setup.emptyTracks = {QStringLiteral("A2"), QStringLiteral("A3"), QStringLiteral("A4"), QStringLiteral("A5")};
        setup.formats = {{QStringLiteral("A3"), AudioFormat::Surround51}, {QStringLiteral("A5"), AudioFormat::Stereo}};
        setup.bins = {{QStringLiteral("b"), QStringLiteral("Bin")}};
        AudioMixdownDialog d(setup);
        for (const char* name : {"Mono", "Dual Mono", "Stereo", "5.1", "7.1"}) {
            auto* b = d.findChild<QRadioButton*>(QStringLiteral("mixdownFormat:") + QString::fromLatin1(name));
            QVERIFY(b && b->isEnabled());
        }
        auto targets = [&d] {
            QStringList out;
            for (int i = 0; i < d.targetBox()->count(); ++i) out << d.targetBox()->itemText(i);
            return out;
        };
        // Mono tracks only for Mono and Dual Mono.
        d.setFormat(media::MixdownFormat::Mono);
        QCOMPARE(targets(), (QStringList{"A2", "A4", "New Track"}));
        d.setFormat(media::MixdownFormat::DualMono);
        QCOMPARE(targets(), (QStringList{"A2 and A4", "New Tracks"}));
        d.setFormat(media::MixdownFormat::Surround51);
        QCOMPARE(d.format(), media::MixdownFormat::Surround51);
        QCOMPARE(targets(), (QStringList{"A3", "New Track"}));
        QCOMPARE(d.targetTracks(), QStringList{QStringLiteral("A3")});
        d.setFormat(media::MixdownFormat::Stereo);
        QCOMPARE(targets(), (QStringList{"A5", "New Track"}));
        d.setFormat(media::MixdownFormat::Surround71);
        QCOMPARE(targets(), (QStringList{"New Track"}));
        QVERIFY(d.targetTracks().isEmpty());
    }
};

QTEST_MAIN(TestMultichannelUi)
#include "tst_multichannel_ui.moc"
