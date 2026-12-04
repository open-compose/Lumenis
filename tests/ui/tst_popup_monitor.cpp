// Pop-up monitors (lumenis/ui/popup_monitor.h; Editing Guide p.379, p.381, p.393-395, p.480, p.495, p.1153) and the
// Composer's Resize Monitor to Image (p.381, p.1161).
#include "lumenis/ext/provider.h"
#include "lumenis/media/media.h"
#include "lumenis/model/sequence.h"
#include "lumenis/ui/bin_container.h"
#include "lumenis/ui/button_mapping.h"
#include "lumenis/ui/command_registry.h"
#include "lumenis/ui/composer.h"
#include "lumenis/ui/main_window.h"
#include "lumenis/ui/panels.h"
#include "lumenis/ui/popup_monitor.h"
#include "lumenis/ui/settings.h"
#include "lumenis/ui/timeline.h"
#include "lumenis/ui/tool_windows.h"

#include <QAction>
#include <QApplication>
#include <QMenu>
#include <QTemporaryDir>
#include <QTest>
#include <QToolButton>

using namespace lumenis;
using namespace lumenis::ui;

namespace {

void settle() {
    for (int i = 0; i < 5; ++i) QCoreApplication::processEvents();
}

// A 64 x 36 movie of `frames` frames at 25 fps, frame n grey level 4n (so a frame tells where the monitor is).
bool writeRamp(const QString& path, int frames) {
    media::WriterSettings s;
    s.format = QStringLiteral("mov");
    s.videoCodec = QStringLiteral("ffv1");
    s.pixelFormat = QStringLiteral("bgr0");
    s.width = 64;
    s.height = 36;
    s.frameRate = Rational(25);
    media::MediaWriter w;
    if (!w.open(path, s)) return false;
    for (int i = 0; i < frames; ++i) {
        QImage image(64, 36, QImage::Format_RGBA8888);
        image.fill(QColor(4 * i, 4 * i, 4 * i));
        if (!w.writeVideo(image)) return false;
    }
    return w.finish();
}

int greyAt(const QImage& image) {
    return image.isNull() ? -1 : qGray(image.pixel(image.width() / 2, image.height() / 2));
}

} // namespace

class TestPopUpMonitor : public QObject {
    Q_OBJECT

private slots:
    void popUpMonitors() {
        QTemporaryDir dir;
        const QString movie = dir.filePath(QStringLiteral("ramp.mov"));
        QVERIFY(writeRamp(movie, 50));
        ext::ProviderRegistry providers;
        media::registerProviders(providers);
        CommandRegistry commands;
        commands.loadBuiltin();
        MainWindow window(commands, providers);
        window.resize(1200, 760);
        window.settings().setUser(dir.filePath(QStringLiteral("Users")), QStringLiteral("ed"));
        model::ProjectEntry project;
        project.folder = dir.filePath(QStringLiteral("Film"));
        project.settings.name = QStringLiteral("Film");
        project.settings.format.editRate = Rational(25);
        QDir().mkpath(project.folder);
        window.setProject(project);
        window.show();
        BinContainer& bins = window.binContainer();
        const QString binId = bins.newBin();
        BinDocument* bin = bins.openBin(binId);
        QCOMPARE(window.linkFiles(binId, {movie}).size(), qsizetype(1));
        const model::BinItem clip = bin->bin().items.first();

        // A double-click loads the Source monitor by default; with the Bin setting's "New Pop-up Monitor" it opens a
        // pop-up monitor (p.394, p.1153).
        emit bins.itemActivated(binId, clip.id);
        QCOMPARE(window.popUpMonitors().size(), qsizetype(0));
        QCOMPARE(window.composer().state(MonitorId::Source).current()->item.id, clip.id);
        window.settings().setValue(QStringLiteral("Bin"), QStringLiteral("doubleClickLoads"), QStringLiteral("popup"));
        emit bins.itemActivated(binId, clip.id);
        QCOMPARE(window.popUpMonitors().size(), qsizetype(1));
        PopUpMonitor* pop = window.popUpMonitors().first();
        QVERIFY(QTest::qWaitForWindowExposed(pop));
        QCOMPARE(pop->state().current()->item.id, clip.id);
        QCOMPARE(pop->clipNameButton()->text(), clip.name);
        QVERIFY(pop->isWindow());

        // Its picture is the clip's frame at its position; its buttons and the commands move it and mark it.
        QCOMPARE(greyAt(pop->frameImage(QSize(64, 36))), 0);
        QVERIFY(pop->button(QStringLiteral("play.play")));
        pop->button(QStringLiteral("move.step_forward_one_frame"))->click();
        QCOMPARE(pop->state().position(), std::int64_t(1));
        QVERIFY(pop->perform(QStringLiteral("move.step_forward_10_frames")));
        QCOMPARE(pop->state().position(), std::int64_t(11));
        QVERIFY(std::abs(greyAt(pop->frameImage(QSize(64, 36))) - 44) <= 2);
        QVERIFY(pop->perform(QStringLiteral("edit.mark_in")));
        QVERIFY(pop->perform(QStringLiteral("move.step_forward_10_frames")));
        pop->button(QStringLiteral("edit.mark_out"))->click();
        QCOMPARE(pop->state().in(), std::optional<std::int64_t>(11));
        QCOMPARE(pop->state().out(), std::optional<std::int64_t>(21));
        // The Source monitor is not touched.
        QCOMPARE(window.composer().state(MonitorId::Source).position(), std::int64_t(0));
        QVERIFY(!pop->perform(QStringLiteral("edit.splice_in")));

        // Play IN to OUT plays and stops at the OUT.
        QVERIFY(pop->perform(QStringLiteral("play.play_in_to_out")));
        QVERIFY(pop->isPlaying());
        QTRY_VERIFY_WITH_TIMEOUT(!pop->isPlaying(), 5000);
        QCOMPARE(pop->state().position(), std::int64_t(21));
        // J-K-L: L twice is twice normal speed (p.400); K stops.
        pop->perform(QStringLiteral("move.go_to_start"));
        pop->perform(QStringLiteral("play.play_forward"));
        pop->perform(QStringLiteral("play.play_forward"));
        QCOMPARE(pop->speed(), 2);
        pop->perform(QStringLiteral("play.pause"));
        QVERIFY(!pop->isPlaying());
        // The Composer playing stops it (one sound output).
        pop->perform(QStringLiteral("play.play"));
        QVERIFY(pop->isPlaying());
        window.composer().load(MonitorId::Source, binId, clip);
        window.composer().play(1);
        QVERIFY(!pop->isPlaying());
        window.composer().stop();

        // "Popup monitors always resize to the image size" (p.381).
        pop->resize(480, 600);
        settle();
        QTRY_VERIFY(std::abs(pop->picture()->pictureRect().height() - pop->picture()->height()) <= 2);
        QVERIFY(std::abs(pop->picture()->pictureRect().width() - pop->picture()->width()) <= 2);
        // "Popup monitor timelines will also be green" (p.383).
        window.settings().setValue(QStringLiteral("Interface"), QStringLiteral("composerColors"), true);
        QVERIFY(pop->sourceColors());

        // Gang (p.495): a ganged pop-up monitor moves with the Record monitor, and moves it.
        auto seg = [&](std::int64_t length) {
            model::Segment s;
            s.binId = binId;
            s.clipId = clip.id;
            s.name = clip.name;
            s.sourceTrack = QStringLiteral("V1");
            s.length = length;
            return s;
        };
        model::Sequence seq = model::Sequence::withDefaultTracks();
        seq.splice(QStringLiteral("V1"), 0, {seg(50)});
        model::BinItem cut;
        cut.id = model::newItemId();
        cut.name = QStringLiteral("Cut 1");
        cut.kind = model::BinItemKind::Sequence;
        cut.editRate = Rational(25);
        seq.storeIn(cut);
        bin->addItem(cut);
        window.composer().load(MonitorId::Record, binId, cut);
        window.composer().moveTo(MonitorId::Record, 10);
        settle();
        pop->perform(QStringLiteral("move.go_to_start"));
        pop->button(QStringLiteral("other.gang"))->click();
        QVERIFY(pop->isGanged());
        window.composer().moveTo(MonitorId::Record, 15);
        settle();
        QCOMPARE(pop->state().position(), std::int64_t(5));
        pop->perform(QStringLiteral("move.step_forward_10_frames"));
        QCOMPARE(window.composer().state(MonitorId::Record).position(), std::int64_t(25));
        QCOMPARE(pop->state().position(), std::int64_t(15));
        // Not ganged: they move apart.
        pop->perform(QStringLiteral("other.gang"));
        window.composer().moveTo(MonitorId::Record, 30);
        settle();
        QCOMPARE(pop->state().position(), std::int64_t(15));

        // Tools > Clipboard Monitor: the Clipboard in a pop-up monitor (p.480); empty, it says so.
        QStringList said;
        setFailureObserver([&](const QString& title, const QString& text) { said << title + QStringLiteral(": ") + text; });
        QVERIFY(!window.openClipboardMonitor());
        QCOMPARE(said, QStringList{QStringLiteral("Clipboard Monitor: the Clipboard is empty.")});
        setFailureObserver({});
        // A sequence's marks copied to the Clipboard (p.479).
        window.composer().moveTo(MonitorId::Record, 5);
        window.composer().perform(QStringLiteral("edit.mark_in"));
        window.composer().moveTo(MonitorId::Record, 14);
        window.composer().perform(QStringLiteral("edit.mark_out"));
        window.timeline().perform(QStringLiteral("edit.copy_to_clipboard"));
        QVERIFY(window.timeline().clipboard());
        commands.action(QStringLiteral("tools.clipboard_monitor"))->trigger();
        QCOMPARE(window.popUpMonitors().size(), qsizetype(2));
        PopUpMonitor* board = window.popUpMonitors().last();
        QCOMPARE(board->state().current()->item.name, QStringLiteral("Clipboard Contents"));
        QCOMPARE(board->state().duration(), std::int64_t(10));

        // Windows > Close All But Active: the pop-up monitors close but the active window (p.296).
        window.activateWindow();
        QTRY_VERIFY(window.isActiveWindow());
        commands.action(QStringLiteral("windows.close_all_but_active"))->trigger();
        settle();
        QTRY_COMPARE(window.popUpMonitors().size(), qsizetype(0));
    }

    // Resize Monitor to Image (p.381, p.1161): the Composer menu's check item and the Viewer tab's option are one; a
    // floating Composer's window fits its pictures.
    void resizeMonitorToImage() {
        QTemporaryDir dir;
        ext::ProviderRegistry providers;
        CommandRegistry commands;
        commands.loadBuiltin();
        MainWindow window(commands, providers);
        window.resize(1200, 760);
        window.settings().setUser(dir.filePath(QStringLiteral("Users")), QStringLiteral("ed"));
        model::ProjectEntry project;
        project.folder = dir.filePath(QStringLiteral("Film"));
        project.settings.name = QStringLiteral("Film");
        project.settings.format.editRate = Rational(25);
        QDir().mkpath(project.folder);
        window.setProject(project);
        window.show();
        QAction* action = commands.action(QStringLiteral("composer.resize_monitor_to_image"));
        QVERIFY(action->isCheckable());
        QVERIFY(!action->isChecked());
        action->trigger();
        QVERIFY(window.settings().flag(QStringLiteral("Composer"), QStringLiteral("resizeToImage")));
        QVERIFY(window.composer().resizeToImage());
        QVERIFY(action->isChecked());
        // The right-click menu has it too.
        QMenu* menu = window.composer().contextMenu();
        QAction* item = menu->findChild<QAction*>(QStringLiteral("resizeMonitorToImage"));
        QVERIFY(item && item->isChecked());
        delete menu;
        // A floating Composer: its window fits the pictures.
        Panel* panel = window.panels().panel(QStringLiteral("Composer"));
        window.panels().showPanel(panel);
        window.panels().floatPanel(panel);
        settle();
        QWidget* w = window.composer().window();
        QVERIFY(w != &window);
        w->resize(1400, 400);
        settle();
        QTRY_COMPARE(window.composer().sizeForImage(w->size()), w->size());
        // A wide window lost its width beside the pictures.
        QVERIFY(w->width() < 1400);
        action->trigger();
        QVERIFY(!window.composer().resizeToImage());
    }
};

QTEST_MAIN(TestPopUpMonitor)
#include "tst_popup_monitor.moc"
