// The NRCS tool over MOS (16.7; docs/spec/nrcs.md; Editing Guide p.1002-1034): a newsroom system connects to the MOS
// listener over TCP and sends a running order and a story's body in UCS-2; the tool lists them, reads the story at its
// presenter's rate, builds a sequence from its first MOS item, marks the Timeline from selected text, finds the sequence,
// associates another, and sizes HeadFrames; Disconnect stops listening.
#include "lumenis/ext/provider.h"
#include "lumenis/interop/mos.h"
#include "lumenis/model/sequence.h"
#include "lumenis/ui/bin_container.h"
#include "lumenis/ui/bin_view.h"
#include "lumenis/ui/command_registry.h"
#include "lumenis/ui/composer.h"
#include "lumenis/ui/main_window.h"
#include "lumenis/ui/mos_server.h"
#include "lumenis/ui/nrcs_tool.h"
#include "lumenis/ui/settings.h"
#include "lumenis/ui/theme.h"

#include <QAction>
#include <QDir>
#include <QSignalSpy>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QTest>

using namespace lumenis;
using namespace lumenis::ui;

namespace {

QString wrap(const QString& inner) {
    return QStringLiteral("<mos><mosID>edit1</mosID><ncsID>enps.station</ncsID><messageID>7</messageID>%1</mos>").arg(inner);
}

// Sends a message as the newsroom system and waits for the MOS device's reply.
QString exchange(QTcpSocket& socket, const QString& xml) {
    socket.write(interop::mos::encode(xml));
    socket.flush();
    QByteArray got;
    for (int i = 0; i < 100 && !got.contains(interop::mos::encode(QStringLiteral("</mos>"))); ++i) {
        QCoreApplication::processEvents();
        socket.waitForReadyRead(20);
        got += socket.readAll();
    }
    QCoreApplication::processEvents();
    return interop::mos::decode(got);
}

} // namespace

class TestNrcs : public QObject {
    Q_OBJECT
private slots:
    void initTestCase() { applyTheme(*qApp); }

    void mosNewsroom() {
        QTemporaryDir dir;
        ext::ProviderRegistry providers;
        CommandRegistry commands;
        commands.loadBuiltin();
        MainWindow window(commands, providers);
        window.resize(1200, 760);
        window.show();
        window.settings().setUser(dir.filePath(QStringLiteral("Users")), QStringLiteral("ed"));
        model::ProjectEntry project;
        project.folder = dir.filePath(QStringLiteral("News"));
        project.settings.name = QStringLiteral("News");
        project.settings.format.editRate = Rational(25);
        QDir().mkpath(project.folder);
        window.setProject(project);
        QCoreApplication::processEvents();
        const QString binId = window.binContainer().newBin();
        BinDocument* bin = window.binContainer().openBin(binId);
        QVERIFY(bin);

        QAction* open = commands.action(QStringLiteral("tools.nrcs_tool"));
        QVERIFY(open && open->isEnabled());
        open->trigger();
        NrcsTool& tool = window.nrcsTool();
        window.setNrcsPortOverride(0);
        QVERIFY(window.nrcsConnect(true));
        QVERIFY(tool.isConnected());
        QVERIFY(window.mosServer().isListening());

        QTcpSocket ncs;
        ncs.connectToHost(QStringLiteral("127.0.0.1"), window.mosServer().port());
        QVERIFY(ncs.waitForConnected(2000));
        QVERIFY(exchange(ncs, wrap(QStringLiteral("<heartbeat><time>2027-01-01T10:00:00</time></heartbeat>"))).contains(QStringLiteral("<heartbeat>")));
        const QString created = exchange(ncs, wrap(QStringLiteral(
            "<roCreate><roID>RO1</roID><roSlug>6PM</roSlug><roEdStart>2027-01-01T18:00:00</roEdStart>"
            "<story><storyID>S1</storyID><storySlug>FIRE</storySlug><storyNum>A1</storyNum>"
            "<item><itemID>0</itemID><itemSlug>FIRE VO</itemSlug><objID>M000705</objID><mosID>video.station</mosID><itemEdDur>100</itemEdDur></item></story>"
            "<story><storyID>S2</storyID><storySlug>WEATHER</storySlug></story></roCreate>")));
        QVERIFY(created.contains(QStringLiteral("<roStatus>OK</roStatus>")));
        // Stories are gray until their text comes; the body then arrives with a read rate of 120 wpm.
        exchange(ncs, wrap(QStringLiteral(
            "<roStorySend><roID>RO1</roID><storyID>S1</storyID><storyBody><storyPresenter>Ann</storyPresenter>"
            "<storyPresenterRR>120</storyPresenterRR><p>One two three four five six seven eight.</p>"
            "<storyItem><itemID>1</itemID><itemSlug>FIRE VO</itemSlug><objID>M000705</objID><mosID>video.station</mosID>"
            "<itemEdDur>100</itemEdDur></storyItem><p>Nine ten eleven twelve.</p></storyBody></roStorySend>")));

        QVERIFY(tool.openStory(QStringLiteral("RO1/S1")));
        const NrcsTool::Story* story = tool.currentStory();
        QVERIFY(story);
        QCOMPARE(story->name, QStringLiteral("FIRE"));
        QCOMPARE(story->paragraphs.size(), 2);
        QCOMPARE(story->wordsPerMinute, 120);
        QCOMPARE(story->items.size(), 1);
        // itemEdDur 100 at PAL's time base of 50: two seconds, 50 frames.
        QCOMPARE(story->items.first().durationFrames, std::int64_t(50));
        // Twelve words at 120 wpm: six seconds.
        QCOMPARE(tool.readTimeText(), QStringLiteral("0:06"));
        tool.selectWords(2, 4);
        QCOMPARE(tool.selectedWords(), (std::pair<int, int>{2, 4}));
        QCOMPARE(tool.readTimeText(), QStringLiteral("0:02"));

        // Build Sequence: named after the story, 50 frames, the Tape ID of the first MOS item; loaded into the Timeline.
        const auto built = window.buildNrcsSequence(false);
        QVERIFY(built);
        const model::BinItem* seq = bin->bin().item(*built);
        QVERIFY(seq);
        QCOMPARE(seq->name, QStringLiteral("FIRE"));
        QCOMPARE(model::Sequence::fromItem(*seq).duration(), std::int64_t(50));
        QCOMPARE(seq->fields.value(QStringLiteral("Tape ID")), QStringLiteral("M000705"));
        QCOMPARE(window.composer().state(MonitorId::Record).current()->item.id, *built);
        // Mark IN/OUT: words 3 to 6 at 120 wpm are one to three seconds: IN 25, OUT at frame 74, held at the 50-frame
        // sequence's end.
        window.markFromNrcs(tool.readSeconds(2), tool.readSeconds(6));
        QCOMPARE(window.composer().state(MonitorId::Record).current()->in.value_or(-1), std::int64_t(25));
        QCOMPARE(window.composer().state(MonitorId::Record).current()->out.value_or(-1), std::int64_t(50));

        // Another sequence associated with the story takes its NrcsID from the first; Find Sequence finds it.
        const QString other = window.binContainer().newSequence(binId);
        BinView* view = window.binContainer().activeView();
        QVERIFY(view);
        view->selectIds({other});
        QAction* associate = commands.action(QStringLiteral("bin.associate_nrcs_story"));
        QVERIFY(associate && associate->isEnabled());
        associate->trigger();
        QCOMPARE(bin->bin().item(other)->fields.value(QStringLiteral("NrcsID")), QStringLiteral("RO1/S1"));
        QVERIFY(bin->bin().item(*built)->fields.value(QStringLiteral("NrcsID")).isEmpty());
        const auto found = window.findNrcsSequence();
        QVERIFY(found);

        // HeadFrames.
        QCOMPARE(tool.headFrameStep(), 1);
        commands.action(QStringLiteral("edit.enlarge_headframes"))->trigger();
        QCOMPARE(tool.headFrameStep(), 2);
        commands.action(QStringLiteral("edit.reduce_headframes"))->trigger();
        commands.action(QStringLiteral("edit.reduce_headframes"))->trigger();
        QCOMPARE(tool.headFrameStep(), 0);

        // A story moved by the newsroom shows at once; Disconnect stops listening.
        QSignalSpy changed(&window.mosServer(), &MosServer::changed);
        exchange(ncs, wrap(QStringLiteral("<roElementAction operation=\"MOVE\"><roID>RO1</roID><element_target><storyID>S1</storyID>"
                                          "</element_target><element_source><storyID>S2</storyID></element_source></roElementAction>")));
        QVERIFY(changed.count() > 0);
        QCOMPARE(window.mosServer().store().runningOrder(QStringLiteral("RO1"))->stories.first().id, QStringLiteral("S2"));
        ncs.disconnectFromHost();
        QVERIFY(window.nrcsConnect(false));
        QVERIFY(!window.mosServer().isListening());
        QVERIFY(!tool.isConnected());
    }
};

QTEST_MAIN(TestNrcs)
#include "tst_nrcs.moc"
