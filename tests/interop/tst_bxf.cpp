// BXF schedules (16.8; docs/spec/bxf.md): a schedule in the ST 2021 2023 schema read into events, made into a sequence
// with primary and non-primary event tracks, the events read back from the sequence after an edit, and written and read
// again.
#include "lumenis/interop/bxf.h"
#include "lumenis/model/sequence.h"

#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <QtTest>

using namespace lumenis;
using namespace lumenis::interop;

namespace {

QString scheduled(const QString& type, const QString& id, const QString& title, const QString& start, const QString& duration,
              const QString& extra, const QString& content) {
    QString startXml;
    if (!start.isEmpty()) {
        startXml = QStringLiteral("<StartDateTime><SmpteDateTime frameRate=\"25\" broadcastDate=\"2027-01-02\"><SmpteTimeCode>%1</SmpteTimeCode>"
                                  "</SmpteDateTime></StartDateTime>").arg(start);
    }
    return QStringLiteral("<ScheduledEvent><EventData eventType=\"%1\"><EventId><EventId>%2</EventId></EventId><EventTitle>%3</EventTitle>%4%5"
                          "<LengthOption><Duration><SmpteDuration frameRate=\"25\"><SmpteTimeCode>%6</SmpteTimeCode></SmpteDuration>"
                          "</Duration></LengthOption><StartMode>Follow</StartMode><EndMode>Duration</EndMode></EventData>%7</ScheduledEvent>")
        .arg(type, id, title, extra, startXml, duration, content);
}

const char* kPrimary = "<PrimaryEvent><ProgramEvent/></PrimaryEvent>";

} // namespace

class TestBxf : public QObject {
    Q_OBJECT
private slots:
    void readMakeAndWrite() {
        QTemporaryDir dir;
        const QString path = dir.filePath(QStringLiteral("Tonight.ssh"));
        const QString xml = QStringLiteral(
            "<?xml version=\"1.0\"?><BxfMessage xmlns=\"http://smpte-ra.org/schemas/2021/2023/BXF\" id=\"m1\" dateTime=\"2027-01-02T10:00:00Z\" "
            "messageType=\"Information\" origin=\"Traffic\" originType=\"Traffic\" userName=\"t\"><BxfData action=\"add\">"
            "<Schedule type=\"Primary\" scheduleId=\"s-1\"><ScheduleName>Tonight</ScheduleName>%1%2%3%4</Schedule></BxfData></BxfMessage>")
            .arg(scheduled(QStringLiteral("Primary"), QStringLiteral("P1"), QStringLiteral("News Open"), QStringLiteral("18:00:00:00"),
                       QStringLiteral("00:00:10:00"), QString::fromLatin1(kPrimary),
                       QStringLiteral("<Content><ContentId><HouseNumber>H100</HouseNumber></ContentId><Name>Open</Name></Content>")),
                 scheduled(QStringLiteral("Primary"), QStringLiteral("P2"), QStringLiteral("Weather"), QStringLiteral("18:00:10:00"),
                       QStringLiteral("00:00:20:00"), QString::fromLatin1(kPrimary), QString()),
                 scheduled(QStringLiteral("NonPrimary"), QStringLiteral("N1"), QStringLiteral("Bug"), QString(), QStringLiteral("00:00:05:00"),
                       QStringLiteral("<NonPrimaryEvent><NonPrimaryEventName>Key</NonPrimaryEventName><PrimaryEventId>P2</PrimaryEventId></NonPrimaryEvent>"),
                       QString()),
                 scheduled(QStringLiteral("NonPrimary"), QStringLiteral("N2"), QStringLiteral("Lower third"), QStringLiteral("18:00:12:00"),
                       QStringLiteral("00:00:04:00"), QStringLiteral("<NonPrimaryEvent><NonPrimaryEventName>Key</NonPrimaryEventName></NonPrimaryEvent>"),
                       QString()));
        QFile f(path);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(xml.toUtf8());
        f.close();
        QVERIFY(bxf::isBxf(path));
        QString error;
        const auto s = bxf::readSchedule(path, &error);
        QVERIFY2(s, qPrintable(error));
        QCOMPARE(s->name, QStringLiteral("Tonight"));
        QCOMPARE(s->rate, Rational(25));
        QCOMPARE(s->events.size(), 4);
        QCOMPARE(s->events.at(0).houseNumber, QStringLiteral("H100"));
        QCOMPARE(s->events.at(0).name, QStringLiteral("Open"));
        QCOMPARE(s->events.at(0).start, std::int64_t(18 * 3600 * 25));
        QCOMPARE(s->events.at(1).duration, std::int64_t(500));
        QCOMPARE(s->events.at(2).type, bxf::Event::Type::NonPrimary);
        QCOMPARE(s->events.at(2).start, std::int64_t(-1));
        QCOMPARE(s->events.at(2).primaryEventId, QStringLiteral("P2"));

        // The sequence: starting at 18:00:00:00, the primary events on "BXF Primary", the overlapping non-primary events
        // on two tracks (N1 from 10 s with its primary event, N2 from 12 s).
        model::Bin bin;
        const model::BinItem item = bxf::scheduleSequence(*s, bin, QStringLiteral("Tonight"), QDateTime::currentDateTimeUtc());
        QCOMPARE(item.name, QStringLiteral("Tonight"));
        QCOMPARE(item.fields.value(QStringLiteral("Start")), QStringLiteral("18:00:00:00"));
        const model::Sequence seq = model::Sequence::fromItem(item);
        QCOMPARE(bxf::bxfTracks(item), (QStringList{QStringLiteral("V2"), QStringLiteral("V3"), QStringLiteral("V4")}));
        QCOMPARE(seq.track(QStringLiteral("V2"))->customName, bxf::primaryTrackName());
        QCOMPARE(seq.track(QStringLiteral("V2"))->segments.size(), 2);
        QCOMPARE(seq.track(QStringLiteral("V3"))->customName, bxf::nonPrimaryTrackName());
        QCOMPARE(seq.track(QStringLiteral("V4"))->customName, QStringLiteral("BXF Non-Primary 2"));
        QCOMPARE(seq.duration(), std::int64_t(750));

        // A frame spliced in on every track before them: the events start a frame later.
        model::Sequence edited = seq;
        for (const model::Track& t : seq.tracks()) edited.splice(t.name(), 0, {model::Segment::filler(25)});
        model::BinItem later = item;
        edited.storeIn(later);
        const bxf::Schedule back = bxf::sequenceSchedule(later, {}, {{QStringLiteral("P1"), QStringLiteral("H100-new")}});
        QCOMPARE(back.events.size(), 4);
        QCOMPARE(back.events.first().id, QStringLiteral("P1"));
        QCOMPARE(back.events.first().start, std::int64_t(18 * 3600 * 25 + 25));
        QCOMPARE(back.events.first().houseNumber, QStringLiteral("H100-new"));
        // Only the primary track.
        QCOMPARE(bxf::sequenceSchedule(later, {QStringLiteral("V2")}).events.size(), 2);

        // Written and read again.
        const QString out = dir.filePath(QStringLiteral("out.xml"));
        QVERIFY2(bxf::writeSchedule(out, back, &error), qPrintable(error));
        const auto again = bxf::readSchedule(out, &error);
        QVERIFY2(again, qPrintable(error));
        QCOMPARE(again->events.size(), 4);
        // The IDs become urn:uuid ones, the non-primary event still pointing at its primary event.
        QVERIFY(again->events.at(0).id.startsWith(QStringLiteral("urn:uuid:")));
        QCOMPARE(again->events.at(0).id.size(), 45);
        for (const bxf::Event& e : again->events) {
            if (e.title == QLatin1String("Bug")) {
                QVERIFY(std::any_of(again->events.begin(), again->events.end(),
                                    [&](const bxf::Event& p) { return p.title == QLatin1String("Weather") && p.id == e.primaryEventId; }));
            }
        }
        for (int i = 0; i < 4; ++i) {
            QCOMPARE(again->events.at(i).start, back.events.at(i).start);
            QCOMPARE(again->events.at(i).duration, back.events.at(i).duration);
            QCOMPARE(again->events.at(i).type, back.events.at(i).type);
        }
        QCOMPARE(again->events.first().houseNumber, QStringLiteral("H100-new"));
        // Not BXF.
        QFile other(dir.filePath(QStringLiteral("x.xml")));
        QVERIFY(other.open(QIODevice::WriteOnly));
        other.write("<xmeml/>");
        other.close();
        QVERIFY(!bxf::isBxf(other.fileName()));
        QVERIFY(!bxf::readSchedule(other.fileName(), &error));
        // Kept for the schema check by hand (docs/spec/bxf.md).
        if (const QByteArray keep = qgetenv("LUMENIS_BXF_KEEP"); !keep.isEmpty()) QFile::copy(out, QString::fromLocal8Bit(keep));
    }
};

QTEST_GUILESS_MAIN(TestBxf)
#include "tst_bxf.moc"
