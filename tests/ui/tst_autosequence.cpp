// AutoSequence (Bin > AutoSequence, Clip > AutoSequence; Editing Guide p.499-500;
// docs/spec/autosequence.md): clips placed by source timecode with filler between, or one after another
// with Alt; Camera groups on their own tracks; related clips; the name and the Record monitor. The AutoSequence dialog's
// options and Spot to Timecode (2026.12 guide p.497-499; What's New 2026.12 p.14-15).
#include "lumenis/ext/provider.h"
#include "lumenis/model/auto_sequence.h"
#include "lumenis/model/bin.h"
#include "lumenis/model/sequence.h"
#include "lumenis/ui/bin_container.h"
#include "lumenis/ui/autosequence_dialogs.h"
#include "lumenis/ui/bin_view.h"
#include "lumenis/ui/command_registry.h"
#include "lumenis/ui/composer.h"
#include "lumenis/ui/main_window.h"
#include "lumenis/ui/settings.h"
#include "lumenis/ui/theme.h"
#include "lumenis/ui/timeline.h"
#include "lumenis/ui/tool_windows.h"

#include <QCheckBox>
#include <QComboBox>
#include <QRadioButton>

#include <QDir>
#include <QTemporaryDir>
#include <QTest>

using namespace lumenis;
using namespace lumenis::model;
using namespace lumenis::ui;

namespace {

BinItem clip(const QString& name, const QString& start, std::int64_t frames, const QString& camera = {}) {
    BinItem c;
    c.id = model::newItemId();
    c.mobId = MobId::generate();
    c.name = name;
    c.kind = BinItemKind::MasterClip;
    c.editRate = Rational(25);
    c.durationFrames = frames;
    c.fields.insert(QStringLiteral("Start"), start);
    c.fields.insert(QStringLiteral("Tape"), QStringLiteral("TAPE1"));
    if (!camera.isEmpty()) c.fields.insert(QStringLiteral("Camera"), camera);
    return c;
}

// "a(50) -50 b(50)" style for a track.
QString layout(const Sequence& seq, const QString& track) {
    QStringList out;
    if (const Track* t = seq.track(track)) {
        for (const Segment& s : t->segments) out << (s.isFiller() ? QStringLiteral("-%1").arg(s.length) : QStringLiteral("%1(%2)").arg(s.name).arg(s.length));
    }
    return out.join(QLatin1Char(' '));
}

} // namespace

class TestAutoSequence : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() { applyTheme(*qApp); }

    void model() {
        const BinItem a = clip(QStringLiteral("a"), QStringLiteral("01:00:00:00"), 50);
        const BinItem b = clip(QStringLiteral("b"), QStringLiteral("01:00:04:00"), 50); // frame 100
        // In timecode order with filler where there are gaps (p.499); the earliest Start begins it.
        AutoSequenceResult r = autoSequence({b, a}, QStringLiteral("bin"), false);
        QVERIFY(r.ok());
        QCOMPARE(layout(r.sequence, QStringLiteral("V1")), QStringLiteral("a(50) -50 b(50)"));
        QCOMPARE(layout(r.sequence, QStringLiteral("A2")), QStringLiteral("a(50) -50 b(50)"));
        QCOMPARE(r.start, 25 * 3600);
        QCOMPARE(r.name, QStringLiteral("TAPE1"));
        // Alt: "a sequence without gaps by placing the clips in ascending timecode order" (p.500).
        r = autoSequence({b, a}, QStringLiteral("bin"), true);
        QCOMPARE(layout(r.sequence, QStringLiteral("V1")), QStringLiteral("a(50) b(50)"));
        // Unrelated overlapping clips are refused.
        const BinItem c = clip(QStringLiteral("c"), QStringLiteral("01:00:01:00"), 50);
        r = autoSequence({a, c}, QStringLiteral("bin"), false);
        QVERIFY(!r.ok());
        // A subclip of `a` that overlaps it: the master is chosen.
        BinItem sub = clip(QStringLiteral("a.sub"), QStringLiteral("01:00:00:10"), 20);
        sub.kind = BinItemKind::Subclip;
        ClipSource master;
        master.kind = ClipSource::Kind::Clip;
        master.mob = a.mobId;
        sub.sources << master;
        r = autoSequence({a, sub, b}, QStringLiteral("bin"), false);
        QVERIFY(r.ok());
        QCOMPARE(r.dropped, QStringList{QStringLiteral("a.sub")});
        QCOMPARE(layout(r.sequence, QStringLiteral("V1")), QStringLiteral("a(50) -50 b(50)"));
        // Camera groups go on their own tracks (p.499).
        const BinItem cam = clip(QStringLiteral("cam b"), QStringLiteral("01:00:01:00"), 25, QStringLiteral("B"));
        r = autoSequence({a, b, cam}, QStringLiteral("bin"), false);
        QVERIFY(r.ok());
        QCOMPARE(layout(r.sequence, QStringLiteral("V1")), QStringLiteral("a(50) -50 b(50)"));
        QCOMPARE(layout(r.sequence, QStringLiteral("V2")), QStringLiteral("-25 cam b(25)"));
        QCOMPARE(layout(r.sequence, QStringLiteral("A3")), QStringLiteral("-25 cam b(25)"));
        // Sequences and effects are not clips.
        BinItem seqItem = a;
        seqItem.kind = BinItemKind::Sequence;
        QVERIFY(!autoSequence({seqItem}, QStringLiteral("bin"), false).ok());
    }

    void options() {
        BinItem a = clip(QStringLiteral("b-roll"), QStringLiteral("01:00:00:00"), 50);
        a.fields.insert(QStringLiteral("Auxiliary TC2"), QStringLiteral("02:00:10:00"));
        BinItem b = clip(QStringLiteral("a-roll"), QStringLiteral("01:00:00:00"), 30); // overlaps a by Start
        b.fields.insert(QStringLiteral("Auxiliary TC2"), QStringLiteral("02:00:00:00"));
        const BinItem c = clip(QStringLiteral("c"), QStringLiteral("01:00:20:00"), 10);
        // Other TC: by Auxiliary TC2; c has none and is left out (What's New 2026.12 p.15).
        AutoSequenceOptions o;
        o.placeBy = AutoSequenceOptions::Using::OtherTimecode;
        o.otherTimecode = QStringLiteral("Auxiliary TC2");
        AutoSequenceResult r = autoSequence({a, b, c}, QStringLiteral("bin"), o);
        QVERIFY2(r.ok(), qPrintable(r.error));
        QCOMPARE(r.skipped, QStringList{QStringLiteral("c")});
        QCOMPARE(r.start, 25 * 7200);
        QCOMPARE(layout(r.sequence, QStringLiteral("V1")), QStringLiteral("a-roll(30) -220 b-roll(50)"));
        o.otherTimecode = QStringLiteral("Film TC");
        QVERIFY(!autoSequence({a, b, c}, QStringLiteral("bin"), o).ok());
        // Sequenced: one after another in the chosen order, starting at 00:00:00:00; overlaps do not matter.
        o.placeBy = AutoSequenceOptions::Using::Sequenced;
        r = autoSequence({a, c, b}, QStringLiteral("bin"), o);
        QVERIFY(r.ok());
        QCOMPARE(r.start, 0);
        QCOMPARE(layout(r.sequence, QStringLiteral("V1")), QStringLiteral("b-roll(50) c(10) a-roll(30)"));
        o.order = AutoSequenceOptions::Order::NameAscending;
        QCOMPARE(layout(autoSequence({a, c, b}, QStringLiteral("bin"), o).sequence, QStringLiteral("V1")),
                 QStringLiteral("a-roll(30) b-roll(50) c(10)"));
        o.order = AutoSequenceOptions::Order::NameDescending;
        QCOMPARE(layout(autoSequence({a, c, b}, QStringLiteral("bin"), o).sequence, QStringLiteral("V1")),
                 QStringLiteral("c(10) b-roll(50) a-roll(30)"));
        // Separate by Camera off: every clip on the same tracks.
        const BinItem cam = clip(QStringLiteral("cam b"), QStringLiteral("01:00:30:00"), 25, QStringLiteral("B"));
        AutoSequenceOptions start;
        start.separateByCamera = false;
        r = autoSequence({c, cam}, QStringLiteral("bin"), start);
        QCOMPARE(layout(r.sequence, QStringLiteral("V1")), QStringLiteral("c(10) -240 cam b(25)"));
        QVERIFY(!r.sequence.track(QStringLiteral("V2")));
    }

    void spotModel() {
        // A sequence starting at 01:00:00:00 with V1, A1 and A2 holding 100 frames of `base`.
        const BinItem base = clip(QStringLiteral("base"), QStringLiteral("10:00:00:00"), 100);
        Sequence seq = autoSequence({base}, QStringLiteral("bin"), false).sequence;
        const std::int64_t start = 25 * 3600;
        const QStringList all{QStringLiteral("V1"), QStringLiteral("A1"), QStringLiteral("A2")};
        // At its Start less the sequence's, on the selected tracks (2026.12 guide p.497).
        SpotSource a{clip(QStringLiteral("a"), QStringLiteral("01:00:01:00"), 20), QStringLiteral("bin")};
        SpotResult r = spotToTimecode(seq, start, {a}, {}, all);
        QVERIFY2(r.ok(), qPrintable(r.error));
        QCOMPARE(r.placed, 1);
        QCOMPARE(layout(seq, QStringLiteral("V1")), QStringLiteral("base(25) a(20) base(55)"));
        QCOMPARE(layout(seq, QStringLiteral("A2")), QStringLiteral("base(25) a(20) base(55)"));
        // Only V1 selected: the audio goes on new tracks after the last ("new tracks will be created as necessary").
        SpotSource b{clip(QStringLiteral("b"), QStringLiteral("01:00:02:00"), 10), QStringLiteral("bin")};
        r = spotToTimecode(seq, start, {b}, {}, {QStringLiteral("V1")});
        QCOMPARE(layout(seq, QStringLiteral("V1")), QStringLiteral("base(25) a(20) base(5) b(10) base(40)"));
        QCOMPARE(layout(seq, QStringLiteral("A3")), QStringLiteral("-50 b(10)"));
        QCOMPARE(layout(seq, QStringLiteral("A4")), QStringLiteral("-50 b(10)"));
        // Create New Tracks: new tracks only, whatever is selected.
        SpotOptions fresh;
        fresh.newTracks = true;
        r = spotToTimecode(seq, start, {b}, fresh, all);
        QCOMPARE(layout(seq, QStringLiteral("V2")), QStringLiteral("-50 b(10)"));
        QCOMPARE(layout(seq, QStringLiteral("A5")), QStringLiteral("-50 b(10)"));
        // Camera groups and overlapping clips get tracks of their own.
        Sequence empty;
        SpotSource cam1{clip(QStringLiteral("cam a"), QStringLiteral("01:00:00:00"), 50, QStringLiteral("A")), QStringLiteral("bin")};
        SpotSource cam2{clip(QStringLiteral("cam b"), QStringLiteral("01:00:00:10"), 50, QStringLiteral("B")), QStringLiteral("bin")};
        SpotSource cam3{clip(QStringLiteral("cam a2"), QStringLiteral("01:00:01:00"), 10, QStringLiteral("A")), QStringLiteral("bin")};
        r = spotToTimecode(empty, start, {cam1, cam2, cam3}, {}, {});
        QCOMPARE(r.placed, 3);
        QCOMPARE(layout(empty, QStringLiteral("V1")), QStringLiteral("cam a(50)"));
        QCOMPARE(layout(empty, QStringLiteral("V2")), QStringLiteral("-25 cam a2(10)"));
        QCOMPARE(layout(empty, QStringLiteral("V3")), QStringLiteral("-10 cam b(50)"));
        QCOMPARE(layout(empty, QStringLiteral("A5")), QStringLiteral("-10 cam b(50)"));
        // Without Separate by Camera, cam b only overlaps cam a: the lanes are by time.
        Sequence one;
        SpotOptions together;
        together.separateByCamera = false;
        spotToTimecode(one, start, {cam1, cam3}, together, {});
        QCOMPARE(layout(one, QStringLiteral("V2")), QStringLiteral("-25 cam a2(10)"));
        // Record marks and the sequence's start cut the material; a clip outside them is told.
        Sequence marked;
        r = spotToTimecode(marked, start, {cam1}, {}, {}, 20, 29);
        QCOMPARE(layout(marked, QStringLiteral("V1")), QStringLiteral("-20 cam a(10)"));
        QCOMPARE(marked.track(QStringLiteral("V1"))->segments.last().sourceIn, 20);
        Sequence early;
        SpotSource before{clip(QStringLiteral("before"), QStringLiteral("00:59:59:00"), 50), QStringLiteral("bin")};
        spotToTimecode(early, start, {before}, {}, {});
        QCOMPARE(layout(early, QStringLiteral("V1")), QStringLiteral("before(25)"));
        r = spotToTimecode(early, start, {before}, {}, {}, 30, std::nullopt);
        QVERIFY(!r.ok());
        QCOMPARE(r.outside, QStringList{QStringLiteral("before")});
        // Other TC: clips without it are skipped (What's New 2026.12 p.15); source marks are the caller's.
        SpotOptions film;
        film.timecode = QStringLiteral("Film TC");
        BinItem filmClip = clip(QStringLiteral("film"), QStringLiteral("05:00:00:00"), 40);
        filmClip.fields.insert(QStringLiteral("Film TC"), QStringLiteral("01:00:02:00"));
        Sequence other;
        r = spotToTimecode(other, start, {{filmClip, QStringLiteral("bin"), 10, 20}, cam1}, film, {});
        QCOMPARE(r.skipped, QStringList{QStringLiteral("cam a")});
        QCOMPARE(layout(other, QStringLiteral("V1")), QStringLiteral("-60 film(10)"));
        // A sequence spots its own material at its Start.
        BinItem sub = clip(QStringLiteral("sub seq"), QStringLiteral("01:00:04:00"), 0);
        sub.kind = BinItemKind::Sequence;
        autoSequence({cam1.item}, QStringLiteral("bin"), false).sequence.storeIn(sub);
        Sequence withSeq;
        r = spotToTimecode(withSeq, start, {{sub, QStringLiteral("bin")}}, {}, {});
        QVERIFY2(r.ok(), qPrintable(r.error));
        QCOMPARE(layout(withSeq, QStringLiteral("V1")), QStringLiteral("-100 cam a(50)"));
    }

    void dialogs() {
        // "By default, Start Timecode and Separate by Camera are selected, and Create New Tracks is not selected."
        SpotToTimecodeDialog spot;
        QVERIFY(spot.startButton()->isChecked());
        QVERIFY(spot.separateByCamera()->isChecked());
        QVERIFY(!spot.createNewTracks()->isChecked());
        QVERIFY(!spot.otherMenu()->isEnabled());
        spot.otherButton()->setChecked(true);
        QVERIFY(spot.otherMenu()->isEnabled());
        QCOMPARE(spot.otherMenu()->count(), 8);
        spot.otherMenu()->setCurrentIndex(spot.otherMenu()->findData(QStringLiteral("Sound TC")));
        QCOMPARE(spot.options().timecode, QStringLiteral("Sound TC"));
        AutoSequenceDialog seq;
        QVERIFY(seq.startButton()->isChecked());
        QVERIFY(!seq.orderMenu()->isEnabled());
        seq.sequencedButton()->setChecked(true);
        seq.orderMenu()->setCurrentIndex(2);
        QCOMPARE(seq.options().placeBy, AutoSequenceOptions::Using::Sequenced);
        QCOMPARE(seq.options().order, AutoSequenceOptions::Order::NameDescending);
        AutoSequenceOptions o;
        o.placeBy = AutoSequenceOptions::Using::OtherTimecode;
        o.otherTimecode = QStringLiteral("Film TC");
        o.separateByCamera = false;
        seq.setOptions(o);
        QCOMPARE(seq.options().otherTimecode, QStringLiteral("Film TC"));
        QVERIFY(!seq.options().separateByCamera);
    }

    void commandsInTheApplication() {
        QTemporaryDir dir;
        ext::ProviderRegistry providers;
        CommandRegistry commands;
        commands.loadBuiltin();
        MainWindow window(commands, providers);
        window.settings().setUser(dir.filePath("Users"), QStringLiteral("ed"));
        model::ProjectEntry project;
        project.folder = dir.filePath("Film");
        project.settings.format.editRate = Rational(25); // the clips' rate, so the Source monitor shows them without adapters
        project.settings.name = QStringLiteral("Film");
        QDir().mkpath(project.folder);
        window.setProject(project);
        QCoreApplication::processEvents();
        QStringList failures;
        setFailureObserver([&](const QString& title, const QString& text) { failures << title + QStringLiteral(": ") + text; });
        const QString binId = window.binContainer().newBin();
        BinDocument* doc = window.binContainer().openBin(binId);
        BinItem a = clip(QStringLiteral("a"), QStringLiteral("01:00:00:00"), 50);
        BinItem b = clip(QStringLiteral("b"), QStringLiteral("01:00:04:00"), 50);
        doc->addItem(a);
        doc->addItem(b);
        BinView* view = window.binContainer().viewFor(doc);
        view->selectIds({a.id, b.id});
        // The dialog's choice is kept in the Timeline setting for Alt (What's New 2026.12 p.15).
        int asked = 0;
        window.setSequenceDialogHook([&](QDialog& d) {
            ++asked;
            auto* dialog = qobject_cast<AutoSequenceDialog*>(&d);
            if (!dialog) return false;
            dialog->sequencedButton()->setChecked(true);
            return true;
        });
        window.runAutoSequence(false);
        QCOMPARE(asked, 1);
        QCOMPARE(window.autoSequenceOptions().placeBy, AutoSequenceOptions::Using::Sequenced);
        const LoadedClip* rec = window.composer().state(MonitorId::Record).current();
        QVERIFY(rec);
        QCOMPARE(rec->item.fields.value(QStringLiteral("Start")), QStringLiteral("00:00:00:00"));
        QCOMPARE(layout(Sequence::fromItem(rec->item), QStringLiteral("V1")), QStringLiteral("a(50) b(50)"));
        // Alt: no dialog.
        view->selectIds({a.id, b.id});
        window.runAutoSequence(true);
        QCOMPARE(asked, 1);
        // Spot to Timecode from the bin into a sequence by Start timecode (made by AutoSequence of `a` and `b`).
        AutoSequenceOptions byStart;
        view->selectIds({a.id, b.id});
        QString error;
        QVERIFY2(!window.autoSequence(byStart, &error).isEmpty(), qPrintable(error));
        BinItem c = clip(QStringLiteral("c"), QStringLiteral("01:00:02:00"), 20);
        BinItem d = clip(QStringLiteral("d"), QStringLiteral("01:00:03:00"), 10);
        d.fields.insert(QStringLiteral("Film TC"), QStringLiteral("01:00:01:00"));
        doc->addItem(c);
        doc->addItem(d);
        view->selectIds({c.id});
        window.setSequenceDialogHook([&](QDialog& dialog) {
            auto* spot = qobject_cast<SpotToTimecodeDialog*>(&dialog);
            if (!spot) return false;
            spot->createNewTracks()->setChecked(true);
            return true;
        });
        window.runSpotToTimecode(false, false);
        QVERIFY(window.spotOptions().newTracks);
        rec = window.composer().state(MonitorId::Record).current();
        Sequence seq = Sequence::fromItem(rec->item);
        QCOMPARE(layout(seq, QStringLiteral("V2")), QStringLiteral("-50 c(20)"));
        // From the Source monitor, within its marks, by Film TC; `c` has none and is told about.
        window.composer().load(MonitorId::Source, binId, d);
        window.composer().state(MonitorId::Source).setPosition(2);
        window.composer().state(MonitorId::Source).markIn();
        window.composer().state(MonitorId::Source).setPosition(5);
        window.composer().state(MonitorId::Source).markOut();
        SpotOptions film;
        film.timecode = QStringLiteral("Film TC");
        QVERIFY2(window.spotToTimecode(true, film, &error), qPrintable(error));
        seq = Sequence::fromItem(window.composer().state(MonitorId::Record).current()->item);
        QCOMPARE(layout(seq, QStringLiteral("V1")), QStringLiteral("a(27) d(4) a(19) -50 b(50)"));
        view->selectIds({c.id, d.id});
        QVERIFY(window.spotToTimecode(false, film, &error));
        QCOMPARE(failures.size(), 1);
        QVERIFY(failures.first().contains(QStringLiteral("don't have a valid Film TC")));
        // Undo takes the spot back.
        window.timeline().perform(QStringLiteral("edit.undo"));
        seq = Sequence::fromItem(window.composer().state(MonitorId::Record).current()->item);
        QCOMPARE(layout(seq, QStringLiteral("V1")), QStringLiteral("a(27) d(4) a(19) -50 b(50)"));
        // Nothing in the Record monitor: refused with a reason.
        window.composer().state(MonitorId::Record).clearMonitor();
        QVERIFY(!window.spotToTimecode(false, {}, &error));
        QVERIFY(!error.isEmpty());
        setFailureObserver({});
    }

    void inTheApplication() {
        QTemporaryDir dir;
        ext::ProviderRegistry providers;
        CommandRegistry commands;
        commands.loadBuiltin();
        MainWindow window(commands, providers);
        window.settings().setUser(dir.filePath("Users"), QStringLiteral("ed"));
        model::ProjectEntry project;
        project.folder = dir.filePath("Film");
        project.settings.name = QStringLiteral("Film");
        QDir().mkpath(project.folder);
        window.setProject(project);
        QCoreApplication::processEvents();
        const QString binId = window.binContainer().newBin();
        BinDocument* doc = window.binContainer().openBin(binId);
        const BinItem a = clip(QStringLiteral("a"), QStringLiteral("01:00:00:00"), 50);
        const BinItem b = clip(QStringLiteral("b"), QStringLiteral("01:00:04:00"), 50);
        doc->addItem(a);
        doc->addItem(b);
        BinView* view = window.binContainer().viewFor(doc);
        QString error;
        QVERIFY(window.autoSequence(false, &error).isEmpty());
        QVERIFY(!error.isEmpty()); // nothing selected
        view->selectIds({a.id, b.id});
        const QString id = window.autoSequence(false, &error);
        QVERIFY2(!id.isEmpty(), qPrintable(error));
        // "The sequence also appears in the bin with the same name as the tape name ... with a .xx (.01,
        // .02, .03) extension", in the Record monitor (p.500), starting at the first clip's timecode.
        const BinItem* made = doc->bin().item(id);
        QVERIFY(made);
        QCOMPARE(made->name, QStringLiteral("TAPE1.01"));
        QCOMPARE(made->fields.value(QStringLiteral("Start")), QStringLiteral("01:00:00:00"));
        QCOMPARE(window.composer().state(MonitorId::Record).current()->item.id, id);
        QCOMPARE(layout(Sequence::fromItem(*made), QStringLiteral("V1")), QStringLiteral("a(50) -50 b(50)"));
        view->selectIds({a.id, b.id});
        const QString second = window.autoSequence(true, &error);
        QCOMPARE(doc->bin().item(second)->name, QStringLiteral("TAPE1.02"));
    }
};

QTEST_MAIN(TestAutoSequence)
#include "tst_autosequence.moc"
