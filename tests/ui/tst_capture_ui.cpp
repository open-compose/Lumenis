// Capture from tape in the application (16.5; docs/spec/capture.md; Editing Guide p.144-188): the Capture tool's decks,
// Select Tape's name, marks typed and by duration, a capture into the active bin, Log mode's logged clip, Batch Capture
// giving it media under its own MobID from the deck holding its tape (Mounted, Skip This Tape), and Decompose of a
// sequence into .new clips that Batch Capture captures.
#include "lumenis/ext/provider.h"
#include "lumenis/media/link.h"
#include "lumenis/media/managed.h"
#include "lumenis/media/media.h"
#include "lumenis/media/tape_deck.h"
#include "lumenis/model/capture_log.h"
#include "lumenis/model/sequence.h"
#include "lumenis/ui/bin_container.h"
#include "lumenis/ui/bin_view.h"
#include "lumenis/ui/capture_dialogs.h"
#include "lumenis/ui/capture_tool.h"
#include "lumenis/ui/command_registry.h"
#include "lumenis/ui/deck_controller.h"
#include "lumenis/ui/video_input_tool.h"
#include "lumenis/ui/composer.h"
#include "lumenis/ui/main_window.h"
#include "lumenis/ui/settings.h"
#include "lumenis/ui/timeline.h"

#include <QAction>
#include <QDir>
#include <QTemporaryDir>
#include <QTest>

using namespace lumenis;
using namespace lumenis::ui;

namespace {

QColor colourOf(int frame) { return QColor::fromHsv((frame * 37) % 360, 200, 60 + (frame * 9) % 180); }

// `frames` frames of colour and sound at tape timecode `in` on the tape in `folder`.
bool record(const QString& folder, std::int64_t in, int frames) {
    media::FolderTapeDeckProvider decks;
    std::string why;
    auto session = decks.open(QFileInfo(folder).absoluteFilePath().toStdString(), &why);
    if (!session) return false;
    ext::DeckRecording r;
    r.in = in;
    r.width = 256;
    r.height = 144;
    r.channels = 2;
    if (!session->beginRecord(r, &why)) return false;
    std::vector<float> sound(1920 * 2, 0.1f);
    for (int f = 0; f < frames; ++f) {
        QImage frame(256, 144, QImage::Format_RGBA8888);
        frame.fill(colourOf(f));
        if (!session->writeFrame(frame.constBits(), static_cast<int>(frame.bytesPerLine()), sound.data(), 1920, &why)) return false;
    }
    return session->finish(&why);
}

} // namespace

class TestCaptureUi : public QObject {
    Q_OBJECT
private slots:
    void captureLogAndBatchCapture() {
        QTemporaryDir dir;
        const std::int64_t hour = 25 * 3600;
        const QString deck1 = dir.filePath(QStringLiteral("Deck1"));
        const QString deck2 = dir.filePath(QStringLiteral("Deck2"));
        QVERIFY(QDir().mkpath(deck1));
        QVERIFY(QDir().mkpath(deck2));
        QVERIFY(record(deck1, hour, 40));
        media::setTapeName(deck1, QStringLiteral("A001"));
        media::setTapeDeckFolders({deck1});
        const QString drive = dir.filePath(QStringLiteral("Media"));
        QVERIFY(QDir().mkpath(drive));
        media::setExtraMediaDrives({drive});
        ext::ProviderRegistry providers;
        providers.add(std::make_shared<media::FolderTapeCaptureProvider>());
        CommandRegistry commands;
        commands.loadBuiltin();
        MainWindow window(commands, providers);
        window.resize(1200, 760);
        window.show();
        window.settings().setUser(dir.filePath(QStringLiteral("Users")), QStringLiteral("ed"));
        model::ProjectEntry project;
        project.folder = dir.filePath(QStringLiteral("Cap"));
        project.settings.name = QStringLiteral("Cap");
        project.settings.format.editRate = Rational(25);
        project.settings.format.width = 256;
        project.settings.format.height = 144;
        QDir().mkpath(project.folder);
        window.setProject(project);
        QCoreApplication::processEvents();
        window.settings().setValue(QStringLiteral("Media Creation"), QStringLiteral("captureResolution"), QStringLiteral("dnx_lb"));
        window.settings().setValue(QStringLiteral("Media Creation"), QStringLiteral("captureVideoDrive"), drive);
        window.settings().setValue(QStringLiteral("Media Creation"), QStringLiteral("captureAudioDrive"), drive);
        const QString binId = window.binContainer().newBin();
        BinDocument* bin = window.binContainer().openBin(binId);
        QVERIFY(bin);

        // File > Input > Tape Capture opens the tool on the deck and its tape.
        QAction* open = commands.action(QStringLiteral("file.input.tape_capture"));
        QVERIFY(open && open->isEnabled());
        open->trigger();
        CaptureTool& tool = window.captureTool();
        QVERIFY(tool.deck());
        QCOMPARE(tool.deckName(), QStringLiteral("Deck1"));
        QCOMPARE(tool.tapeName(), QStringLiteral("A001"));
        QCOMPARE(tool.position(), hour);
        QCOMPARE(tool.resolution(), QStringLiteral("dnx_lb"));
        QCOMPARE(tool.videoDrive(), drive);

        // Marks typed: IN 01:00:00:02, then a duration of 5 frames sets the OUT.
        QVERIFY(tool.typeMarkIn(QStringLiteral("01:00:00:02")));
        QVERIFY(tool.typeDuration(QStringLiteral("00:00:00:05")));
        QCOMPARE(*tool.markOut(), hour + 6);
        QVERIFY(!tool.typeMarkOut(QStringLiteral("not timecode")));
        tool.setClipName(QStringLiteral("Wide"));
        tool.setComment(QStringLiteral("nice light"));
        tool.selectTracks(true, {1});
        const auto captured = window.captureFromTool();
        QVERIFY(captured);
        QCOMPARE(captured->name, QStringLiteral("Wide"));
        QCOMPARE(captured->fields.value(QStringLiteral("Tape")), QStringLiteral("A001"));
        QCOMPARE(captured->fields.value(QStringLiteral("Start")), QStringLiteral("01:00:00:02"));
        QCOMPARE(captured->fields.value(QStringLiteral("Comments")), QStringLiteral("nice light"));
        QCOMPARE(captured->durationFrames, std::int64_t(5));
        QVERIFY(bin->bin().item(captured->id));
        QVERIFY(!tool.markIn() && tool.clipName().isEmpty());

        // Log mode: a logged clip, offline, of the marks; numbered after the tape without a name.
        tool.setLogMode(true);
        tool.setMarkIn(hour + 10);
        tool.setMarkOut(hour + 19);
        tool.selectTracks(true, {1, 2});
        const auto logged = window.logFromTool();
        QVERIFY(logged);
        QCOMPARE(logged->name, QStringLiteral("A001.01"));
        QCOMPARE(logged->durationFrames, std::int64_t(10));
        QCOMPARE(logged->fields.value(QStringLiteral("Tracks")), QStringLiteral("V1 A1 A2"));
        QVERIFY(!media::isLinked(*logged));
        // Logging without marks says what to do.
        QVERIFY(!window.logFromTool());

        // A clip logged on tape B002, which no deck holds yet.
        bin->addItem(model::loggedClip(QStringLiteral("Close"), QStringLiteral("B002"), hour + 3, 4, Rational(25), false, true, 0));
        const QString closeId = bin->bin().items.last().id;

        // Batch Capture of both: A001 is in Deck1; B002 is asked for, loaded into Deck2, then Mounted.
        BinView* view = window.binContainer().activeView();
        QVERIFY(view);
        view->selectIds({logged->id, closeId});
        QStringList asked;
        window.setCaptureTapeHook([&](const QString& tape) {
            asked << tape;
            if (!record(deck2, hour, 10)) return MainWindow::CaptureTapeChoice::Cancel;
            media::setTapeName(deck2, QStringLiteral("B002"));
            media::setTapeDeckFolders({deck1, deck2});
            return MainWindow::CaptureTapeChoice::Mounted;
        });
        bool offlineByDefault = false;
        window.setBatchCaptureHook([&](BatchCaptureDialog& d) {
            offlineByDefault = d.options().offlineOnly;
            return true;
        });
        QCOMPARE(window.batchCapture(), 2);
        QCOMPARE(asked, QStringList{QStringLiteral("B002")});
        QVERIFY(offlineByDefault);
        const model::BinItem again = *bin->bin().item(logged->id);
        QCOMPARE(again.mobId, logged->mobId);
        QVERIFY(media::linkOf(again) && media::linkOf(again)->isManaged());
        QCOMPARE(again.durationFrames, std::int64_t(10));
        QCOMPARE(again.fields.value(QStringLiteral("Start")), QStringLiteral("01:00:00:10"));
        QVERIFY(media::linkOf(*bin->bin().item(closeId)));
        // Offline media only: nothing left to capture.
        view->selectIds({logged->id, closeId});
        QCOMPARE(window.batchCapture(), 0);

        // Decompose a sequence of Wide: a .new.01 clip with 2-frame handles inside Wide, the segment moved onto it.
        Composer& composer = window.composer();
        composer.loadDefault(binId, *bin->bin().item(captured->id));
        composer.moveTo(MonitorId::Source, 1);
        composer.state(MonitorId::Source).markIn();
        composer.moveTo(MonitorId::Source, 2);
        composer.state(MonitorId::Source).markOut();
        QVERIFY(window.timeline().perform(QStringLiteral("edit.splice_in")));
        const QString sequenceId = composer.state(MonitorId::Record).current()->item.id;
        view->selectIds({sequenceId});
        window.setDecomposeHook([](DecomposeDialog& d) {
            DecomposeDialog::Options o = d.options();
            o.decompose.handles = 2;
            o.newSequence = true;
            d.setOptions(o);
            return true;
        });
        QCOMPARE(window.decomposeSelection(), 1);
        const model::BinItem* fresh = nullptr;
        const model::BinItem* decomposed = nullptr;
        for (const model::BinItem& i : bin->bin().items) {
            if (i.name == QLatin1String("Wide.new.01")) fresh = &i;
            if (i.name.endsWith(QLatin1String(".Decomposed.01"))) decomposed = &i;
        }
        QVERIFY(fresh && decomposed);
        // Wide's frames 1-2 with 2 handles, kept inside Wide (0-4): frames 0 to 4, tape 01:00:00:02 on.
        QCOMPARE(fresh->fields.value(QStringLiteral("Start")), QStringLiteral("01:00:00:02"));
        QCOMPARE(fresh->durationFrames, std::int64_t(5));
        QVERIFY(!media::isLinked(*fresh));
        const model::Segment seg = model::Sequence::fromItem(*decomposed).track(QStringLiteral("V1"))->segments.first();
        QCOMPARE(seg.clipId, fresh->id);
        QCOMPARE(seg.sourceIn, std::int64_t(1));
        // The original sequence is unchanged.
        QCOMPARE(model::Sequence::fromItem(*bin->bin().item(sequenceId)).track(QStringLiteral("V1"))->segments.first().clipId, captured->id);
        // Batch Capture of the new clip.
        view->selectIds({fresh->id});
        const QString freshId = fresh->id;
        QCOMPARE(window.batchCapture(), 1);
        QVERIFY(media::linkOf(*bin->bin().item(freshId)));

        // Tools > New Deck Controller: the deck's timecode, J-K-L, stepping, Eject; without decks, NO DECK.
        QAction* controllerAction = commands.action(QStringLiteral("tools.new_deck_controller"));
        QVERIFY(controllerAction && controllerAction->isEnabled());
        controllerAction->trigger();
        QCOMPARE(window.deckControllers().size(), 1);
        DeckController* controller = window.deckControllers().first();
        QVERIFY(controller->deck());
        QCOMPARE(controller->display(), QStringLiteral("01:00:00:00"));
        QTest::keyClick(controller, Qt::Key_L);
        QCOMPARE(controller->speed(), 1);
        QTest::keyClick(controller, Qt::Key_L);
        QCOMPARE(controller->speed(), 2);
        controller->advance();
        QCOMPARE(controller->position(), hour + 2);
        QTest::keyClick(controller, Qt::Key_K);
        QCOMPARE(controller->speed(), 0);
        QTest::keyClick(controller, Qt::Key_J);
        QCOMPARE(controller->speed(), -1);
        controller->advance();
        QCOMPARE(controller->position(), hour + 1);
        controller->eject();
        QCOMPARE(controller->display(), QStringLiteral("NO TAPE"));
        controller->setDecks({});
        QCOMPARE(controller->display(), QStringLiteral("NO DECK"));
        controller->close();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        QCOMPARE(window.deckControllers().size(), 0);
        // The Capture tool's J-K-L.
        tool.stop();
        QTest::keyClick(&tool, Qt::Key_L);
        QVERIFY(tool.playing() && !tool.playingBackward());
        QTest::keyClick(&tool, Qt::Key_J);
        QVERIFY(tool.playingBackward());
        QTest::keyClick(&tool, Qt::Key_K);
        QVERIFY(!tool.playing());

        // Tools > Video Input Tool: the tape's picture in the monitors, the presets, levels applied to a capture, saved
        // for the tape and brought back when the tape is chosen.
        QAction* videoInputAction = commands.action(QStringLiteral("tools.video_input_tool"));
        QVERIFY(videoInputAction && videoInputAction->isEnabled());
        tool.setLogMode(false);
        tool.cue(hour + 5);
        videoInputAction->trigger();
        VideoInputTool& vit = window.videoInputTool();
        QCOMPARE(vit.levels().input, QStringLiteral("Composite"));
        vit.showWaveform(true);
        QVERIFY(!vit.monitorImage().isNull());
        vit.showVectorscope(true);
        QVERIFY(!vit.waveformShown() && !vit.monitorImage().isNull());
        QVERIFY(vit.presetLit(QStringLiteral("gain")));
        vit.setValue(QStringLiteral("gain"), 130.0);
        QVERIFY(!vit.presetLit(QStringLiteral("gain")));
        vit.togglePreset(QStringLiteral("gain")); // back to the factory preset
        QVERIFY(vit.presetLit(QStringLiteral("gain")));
        vit.togglePreset(QStringLiteral("gain")); // back to the last manual value
        QCOMPARE(vit.levels().value(QStringLiteral("gain")), 130.0);
        emit vit.saveForTapeRequested(QStringLiteral("A001"));
        // Captured with the levels: brighter than the tape.
        tool.setMarkIn(hour + 5);
        tool.setMarkOut(hour + 5);
        tool.setClipName(QStringLiteral("Bright"));
        const auto bright = window.captureFromTool();
        QVERIFY(bright);
        media::FrameCache cache;
        const QColor raw = colourOf(5);
        const QColor got = cache.frame(*bright, 0).pixelColor(128, 72);
        QVERIFY2(got.lightness() > raw.lightness() + 10, qPrintable(QStringLiteral("%1 vs %2").arg(got.lightness()).arg(raw.lightness())));
        // The factory levels, then the tape chosen again: A001's saved levels come back.
        vit.togglePreset(QStringLiteral("gain"));
        QCOMPARE(vit.levels().value(QStringLiteral("gain")), 100.0);
        emit tool.tapeChosen(QStringLiteral("A001"));
        QCOMPARE(vit.levels().value(QStringLiteral("gain")), 130.0);
        QVERIFY(window.savedVideoInput(QStringLiteral("A001")));
        QVERIFY(!window.savedVideoInput(QStringLiteral("B002")));

        // Modify Pulldown Phase: the logged clip Close gets its Pullin; Wide, with media, is refused.
        QAction* pulldown = commands.action(QStringLiteral("clip.modify.modify_pulldown_phase"));
        QVERIFY(pulldown && pulldown->isEnabled());
        model::BinItem ntsc = model::loggedClip(QStringLiteral("Ntsc"), QStringLiteral("C003"), 0, 20, Rational(30000, 1001), false, true, 2);
        ntsc.fields.insert(QStringLiteral("Start"), QStringLiteral("02:00:00:04"));
        bin->addItem(ntsc);
        view->selectIds({ntsc.id, captured->id});
        window.setPulldownPhaseHook([] { return QLatin1Char('A'); });
        QCOMPARE(window.modifyPulldownPhase(), 1);
        QCOMPARE(bin->bin().item(ntsc.id)->fields.value(QStringLiteral("Pullin")), QStringLiteral("D"));
        QVERIFY(bin->bin().item(captured->id)->fields.value(QStringLiteral("Pullin")).isEmpty());

        media::setTapeDeckFolders({});
        media::setExtraMediaDrives({});
    }
};

QTEST_MAIN(TestCaptureUi)
#include "tst_capture_ui.moc"
