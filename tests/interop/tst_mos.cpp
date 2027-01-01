// The MOS Protocol (16.7; docs/spec/nrcs.md): UCS-2 big-endian, messages taken from a byte stream, the running order
// messages of MOS 2.8.5's examples applied with their acknowledgements, story bodies, element actions, and Profile 0.
#include "lumenis/interop/mos.h"

#include <QtTest>

using namespace lumenis::interop;

namespace {

QString wrap(const QString& inner) {
    return QStringLiteral("<mos><mosID>cutthulhu</mosID><ncsID>ncs.newscenter.com</ncsID><messageID>1</messageID>%1</mos>").arg(inner);
}

mos::Message one(const QString& xml) {
    QString buffer = xml;
    const auto messages = mos::takeMessages(buffer);
    return messages.isEmpty() ? mos::Message{} : messages.first();
}

// MOS 2.8.5's roCreate example (3.4.2), shortened.
const char* kCreate = R"(<roCreate>
<roID>96857485</roID><roSlug>5PM RUNDOWN</roSlug><roEdStart>2009-04-17T17:02:00</roEdStart><roEdDur>00:58:25</roEdDur>
<story><storyID>5983A501:0049B924:8390EF2B</storyID><storySlug>COLSTAT MURDER</storySlug><storyNum>A5</storyNum>
<item><itemID>0</itemID><itemSlug>COLSTAT MURDER:VO</itemSlug><objID>M000224</objID><mosID>testmos.enps.com</mosID>
<itemEdDur>645</itemEdDur><itemUserTimingDur>310</itemUserTimingDur><itemTrigger>CHAINED</itemTrigger></item></story>
<story><storyID>3854737F:0003A34D:983A0B28</storyID><storySlug>AIRLINE INSPECTIONS</storySlug><storyNum>A6</storyNum>
<item><itemID>0</itemID><objID>M000133</objID><mosID>testmos.enps.com</mosID><itemEdStart>55</itemEdStart><itemEdDur>310</itemEdDur></item></story>
</roCreate>)";

} // namespace

class TestMos : public QObject {
    Q_OBJECT
private slots:
    void encoding() {
        const QString text = QStringLiteral("<mos>é\u4E2D</mos>");
        const QByteArray bytes = mos::encode(text);
        QCOMPARE(bytes.size(), text.size() * 2);
        QCOMPARE(int(static_cast<unsigned char>(bytes[0])), 0x00); // high byte first
        QCOMPARE(int(static_cast<unsigned char>(bytes[1])), int('<'));
        QCOMPARE(mos::decode(bytes), text);
        // Messages come whole from a stream, in pieces.
        QString buffer = QStringLiteral("junk ") + wrap(QStringLiteral("<heartbeat><time>x</time></heartbeat>")).left(30);
        QVERIFY(mos::takeMessages(buffer).isEmpty());
        buffer += wrap(QStringLiteral("<heartbeat><time>x</time></heartbeat>")).mid(30) + wrap(QStringLiteral("<reqMachInfo/>"));
        const auto messages = mos::takeMessages(buffer);
        QCOMPARE(messages.size(), 2);
        QCOMPARE(messages.at(0).type, QStringLiteral("heartbeat"));
        QCOMPARE(messages.at(0).ncsId, QStringLiteral("ncs.newscenter.com"));
        QCOMPARE(messages.at(1).type, QStringLiteral("reqMachInfo"));
        QVERIFY(buffer.isEmpty());
    }

    void profileZero() {
        mos::Store store;
        store.setIdentity(QStringLiteral("edit1"), QString());
        const QString beat = store.apply(one(wrap(QStringLiteral("<heartbeat><time>2009-04-11T17:20:42</time></heartbeat>"))));
        QVERIFY(beat.contains(QStringLiteral("<heartbeat><time>")));
        QVERIFY(beat.contains(QStringLiteral("<ncsID>ncs.newscenter.com</ncsID>")));
        const QString info = store.apply(one(wrap(QStringLiteral("<reqMachInfo/>"))));
        QVERIFY(info.contains(QStringLiteral("<listMachInfo>")));
        QVERIFY(info.contains(QStringLiteral("<ID>edit1</ID>")));
        QVERIFY(info.contains(QStringLiteral("<mosProfile number=\"2\">YES</mosProfile>")));
    }

    void runningOrders() {
        mos::Store store;
        const QString created = store.apply(one(wrap(QString::fromUtf8(kCreate))));
        QVERIFY(created.contains(QStringLiteral("<roAck><roID>96857485</roID><roStatus>OK</roStatus></roAck>")));
        QCOMPARE(store.runningOrders().size(), 1);
        const mos::RunningOrder* ro = store.runningOrder(QStringLiteral("96857485"));
        QVERIFY(ro);
        QCOMPARE(ro->slug, QStringLiteral("5PM RUNDOWN"));
        QCOMPARE(ro->editorialStart, QStringLiteral("2009-04-17T17:02:00"));
        QCOMPARE(ro->stories.size(), 2);
        QCOMPARE(ro->stories.at(0).slug, QStringLiteral("COLSTAT MURDER"));
        QCOMPARE(ro->stories.at(0).number, QStringLiteral("A5"));
        QCOMPARE(ro->stories.at(0).items.at(0).objectId, QStringLiteral("M000224"));
        QCOMPARE(ro->stories.at(0).items.at(0).editorialDuration, std::int64_t(645));
        QCOMPARE(ro->stories.at(1).items.at(0).editorialStart, std::int64_t(55));
        QVERIFY(!ro->stories.at(0).hasBody);

        // MOS 2.8.5's roStorySend example (3.8.1): presenters with read rates, an instruction, text and an item among it.
        const int before = store.revision();
        const QString sent = store.apply(one(wrap(QStringLiteral(
            "<roStorySend><roID>96857485</roID><storyID>5983A501:0049B924:8390EF2B</storyID><storySlug>Show Open</storySlug>"
            "<storyNum>C8</storyNum><storyBody><storyPresenter>Suzie</storyPresenter><storyPresenterRR>10</storyPresenterRR>"
            "<p><pi> Smile </pi></p><p> Good Evening, I'm <b>Suzie</b> Humpries </p><storyPresenter>Chet </storyPresenter>"
            "<storyPresenterRR>12</storyPresenterRR><p> - and I'm Chet Daniels, this is the 5PM news.</p>"
            "<storyItem><itemID>1</itemID><itemSlug>Hotel Fire vo</itemSlug><objID>M000705</objID><mosID>testmos</mosID>"
            "<itemEdStart>0</itemEdStart><itemEdDur>800</itemEdDur></storyItem><p>...as you can see, the flames were quite high. </p>"
            "</storyBody></roStorySend>"))));
        QVERIFY(sent.contains(QStringLiteral("<roStatus>OK</roStatus>")));
        QVERIFY(store.revision() > before);
        ro = store.runningOrder(QStringLiteral("96857485"));
        const mos::Story& s = ro->stories.at(0);
        QVERIFY(s.hasBody);
        QCOMPARE(s.slug, QStringLiteral("Show Open"));
        QCOMPARE(s.body.size(), 7);
        QCOMPARE(s.body.at(0).kind, mos::BodyPart::Kind::Presenter);
        QCOMPARE(s.body.at(0).readRate, 10);
        QCOMPARE(s.body.at(1).kind, mos::BodyPart::Kind::Instruction);
        QCOMPARE(s.body.at(2).text, QStringLiteral("Good Evening, I'm Suzie Humpries"));
        QCOMPARE(s.body.at(5).kind, mos::BodyPart::Kind::Item);
        QCOMPARE(s.body.at(5).item.editorialDuration, std::int64_t(800));
        QCOMPARE(s.text(), QStringLiteral("Good Evening, I'm Suzie Humpries\n- and I'm Chet Daniels, this is the 5PM news.\n"
                                          "...as you can see, the flames were quite high."));
        // An unknown story is refused in the acknowledgement.
        QVERIFY(store.apply(one(wrap(QStringLiteral("<roStorySend><roID>96857485</roID><storyID>nope</storyID><storyBody/></roStorySend>"))))
                    .contains(QStringLiteral("Unknown story")));

        // roElementAction: a story inserted before the second, then moved to the end, then deleted.
        store.apply(one(wrap(QStringLiteral(
            "<roElementAction operation=\"INSERT\"><roID>96857485</roID><element_target><storyID>3854737F:0003A34D:983A0B28</storyID>"
            "</element_target><element_source><story><storyID>NEW1</storyID><storySlug>WEATHER</storySlug></story></element_source>"
            "</roElementAction>"))));
        ro = store.runningOrder(QStringLiteral("96857485"));
        QCOMPARE(ro->stories.at(1).slug, QStringLiteral("WEATHER"));
        store.apply(one(wrap(QStringLiteral("<roElementAction operation=\"MOVE\"><roID>96857485</roID><element_target/>"
                                            "<element_source><storyID>NEW1</storyID></element_source></roElementAction>"))));
        QCOMPARE(store.runningOrder(QStringLiteral("96857485"))->stories.last().id, QStringLiteral("NEW1"));
        store.apply(one(wrap(QStringLiteral("<roElementAction operation=\"DELETE\"><roID>96857485</roID>"
                                            "<element_source><storyID>NEW1</storyID></element_source></roElementAction>"))));
        QCOMPARE(store.runningOrder(QStringLiteral("96857485"))->stories.size(), 2);
        // roReplace keeps the bodies already sent; roDelete removes the running order.
        store.apply(one(wrap(QString::fromUtf8(kCreate).replace(QStringLiteral("roCreate"), QStringLiteral("roReplace")))));
        QVERIFY(store.runningOrder(QStringLiteral("96857485"))->stories.at(0).hasBody);
        store.apply(one(wrap(QStringLiteral("<roDelete><roID>96857485</roID></roDelete>"))));
        QVERIFY(store.runningOrders().isEmpty());
    }
};

QTEST_GUILESS_MAIN(TestMos)
#include "tst_mos.moc"
