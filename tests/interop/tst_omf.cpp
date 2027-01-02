// OMF Interchange (ROADMAP 16.9; docs/spec/omf.md): the Bento container and OMF's objects written and read back, a
// little-endian container, references through reference lists, and damaged files refused.
#include "lumenis/interop/bento.h"
#include "lumenis/interop/omf.h"

#include <QTest>
#include <QTimeZone>

using namespace lumenis;
using namespace lumenis::interop;

class TestOmf : public QObject {
    Q_OBJECT

private slots:
    // Objects, properties of every kind and references, through the container and back.
    void objectsRoundTrip() {
        omf::Builder b;
        const std::uint32_t mob = b.create(QStringLiteral("CMOB"));
        b.setString(mob, QStringLiteral("OMFI:MOBJ:Name"), QStringLiteral("Reel 1 cut"));
        b.setUid(mob, QStringLiteral("OMFI:MOBJ:MobID"), {42, 7, -3});
        b.setTimeStamp(mob, QStringLiteral("OMFI:MOBJ:CreationTime"), QDateTime::fromSecsSinceEpoch(1700000000, QTimeZone::utc()));
        QList<std::uint32_t> mobSlots;
        for (int i = 0; i < 3; ++i) {
            const std::uint32_t slot = b.create(QStringLiteral("MSLT"));
            b.setRational(slot, QStringLiteral("OMFI:MSLT:EditRate"), Rational(30000, 1001));
            const std::uint32_t fill = b.create(QStringLiteral("FILL"));
            b.setInteger(fill, QStringLiteral("OMFI:CPNT:Length"), QStringLiteral("omfi:Length32"), -5 + i);
            b.setObject(slot, QStringLiteral("OMFI:MSLT:Segment"), fill);
            mobSlots << slot;
        }
        b.setObjects(mob, QStringLiteral("OMFI:MOBJ:Slots"), mobSlots);
        b.setObjects(b.head(), QStringLiteral("OMFI:HEAD:Mobs"), {mob});
        b.setData(mob, QStringLiteral("OMFI:MOBJ:UserData"), QStringLiteral("omfi:DataValue"), QByteArray(3000, 'x'));
        const QByteArray bytes = b.toBytes();
        QVERIFY(bento::Container::isBento(bytes));

        omf::File f;
        QString why;
        QVERIFY2(f.openData(bytes, &why), qPrintable(why));
        QCOMPARE(f.majorVersion(), 2);
        QVERIFY(f.bigEndian());
        QCOMPARE(f.classOf(f.head()), QStringLiteral("HEAD"));
        const QList<std::uint32_t> mobs = f.objects(f.head(), QStringLiteral("OMFI:HEAD:Mobs"));
        QCOMPARE(mobs.size(), 1);
        const std::uint32_t m = mobs.first();
        QCOMPARE(f.classOf(m), QStringLiteral("CMOB"));
        QVERIFY(f.isA(m, QStringLiteral("MOBJ")));
        QVERIFY(!f.isA(m, QStringLiteral("SEGM")));
        QCOMPARE(f.string(m, QStringLiteral("OMFI:MOBJ:Name")), QStringLiteral("Reel 1 cut"));
        QCOMPARE(f.uid(m, QStringLiteral("OMFI:MOBJ:MobID")), (omf::Uid{42, 7, -3}));
        QCOMPARE(f.timeStamp(m, QStringLiteral("OMFI:MOBJ:CreationTime")).toSecsSinceEpoch(), 1700000000);
        QCOMPARE(f.data(m, QStringLiteral("OMFI:MOBJ:UserData")).size(), 3000);
        const QList<std::uint32_t> got = f.objects(m, QStringLiteral("OMFI:MOBJ:Slots"));
        QCOMPARE(got.size(), 3);
        for (int i = 0; i < 3; ++i) {
            QCOMPARE(*f.rational(got.at(i), QStringLiteral("OMFI:MSLT:EditRate")), Rational(30000, 1001));
            const std::uint32_t seg = f.object(got.at(i), QStringLiteral("OMFI:MSLT:Segment"));
            QVERIFY(f.isA(seg, QStringLiteral("SEGM")));
            QCOMPARE(f.integer(seg, QStringLiteral("OMFI:CPNT:Length")), -5 + i);
            QCOMPARE(f.typeOf(seg, QStringLiteral("OMFI:CPNT:Length")), QStringLiteral("omfi:Length32"));
        }
        QVERIFY(f.dump().contains(QStringLiteral("\"Reel 1 cut\"")));
    }

    // A TOC of many blocks: entries never cross a block, and every object comes back.
    void manyBlocks() {
        omf::Builder b;
        QList<std::uint32_t> mobs;
        for (int i = 0; i < 400; ++i) {
            const std::uint32_t mob = b.create(QStringLiteral("MMOB"));
            b.setString(mob, QStringLiteral("OMFI:MOBJ:Name"), QStringLiteral("Clip %1").arg(i));
            mobs << mob;
        }
        b.setObjects(b.head(), QStringLiteral("OMFI:HEAD:Mobs"), mobs);
        omf::File f;
        QString why;
        QVERIFY2(f.openData(b.toBytes(), &why), qPrintable(why));
        const QList<std::uint32_t> got = f.objects(f.head(), QStringLiteral("OMFI:HEAD:Mobs"));
        QCOMPARE(got.size(), 400);
        QCOMPARE(f.string(got.at(399), QStringLiteral("OMFI:MOBJ:Name")), QStringLiteral("Clip 399"));
    }

    // A little-endian container ('II' values, little-endian label fields after the magic bytes in their usual order, as
    // Pro Tools-era OMF exports write it) with a reference list whose keys are not the objects' IDs and a reference
    // array in two pieces (a "piece" entry and a plain last one), written by hand as such a file lays it out. The
    // same with the magic reversed reads too.
    void littleEndianAndReferenceLists() {
        auto le = [](QByteArray& out, quint64 v, int size) {
            for (int i = 0; i < size; ++i) out.append(static_cast<char>((v >> (8 * i)) & 0xFF));
        };
        QByteArray data;
        // Values over 4 bytes: names, the reference list's pairs (key 7 -> object 0x10010), and a string.
        auto place = [&](const QByteArray& v) {
            const auto at = static_cast<quint64>(data.size());
            data.append(v);
            return at;
        };
        const QList<QByteArray> names{"OMFI:OOBJ:ObjClass", "omfi:ClassID", "OMFI:HEAD:ByteOrder", "omfi:Int16", "OMFI:HEAD:Mobs",
                                      "omfi:ObjRefArray", "OMFI:MOBJ:Name", "omfi:String"};
        QList<quint64> nameAt;
        for (const QByteArray& n : names) nameAt << place(n + '\0');
        QByteArray pairs;
        le(pairs, 7, 4);
        le(pairs, 0x10010, 4);
        const quint64 pairsAt = place(pairs);
        const quint64 nameValueAt = place(QByteArray("Little\0", 7));
        const auto tocAt = static_cast<quint64>(data.size());
        QByteArray toc;
        auto code = [&](int c) { toc.append(static_cast<char>(c)); };
        for (int i = 0; i < names.size(); ++i) {
            code(1);
            le(toc, 0x10000 + static_cast<quint64>(i), 4);
            le(toc, names.at(i).startsWith("omfi") ? 23 : 24, 4);
            le(toc, 21, 4);
            code(5);
            le(toc, nameAt.at(i), 4);
            le(toc, static_cast<quint64>(names.at(i).size() + 1), 4);
        }
        // The header on object 1: class, byte order, and the mobs (one key, 7).
        code(1);
        le(toc, 1, 4);
        le(toc, 0x10000, 4);
        le(toc, 0x10001, 4);
        code(13);
        toc.append("HEAD", 4);
        code(2);
        le(toc, 0x10002, 4);
        le(toc, 0x10003, 4);
        code(11);
        toc.append("II\0\0", 4);
        code(2);
        le(toc, 0x10004, 4);
        le(toc, 0x10005, 4);
        code(15);
        le(toc, 0x10020, 4);
        code(6);
        QByteArray refs;
        le(refs, 1, 2);
        le(refs, 7, 4);
        const quint64 refsAt = static_cast<quint64>(data.size());
        Q_UNUSED(refsAt);
        // the ObjRefArray's 6 bytes go into the data area: its count, then (a second piece) its key; the offsets are fixed
        // after placing them
        const qsizetype patch = toc.size();
        le(toc, 0, 4);
        le(toc, 2, 4);
        code(5);
        const qsizetype patch2 = toc.size();
        le(toc, 0, 4);
        le(toc, 4, 4);
        // The mob.
        code(1);
        le(toc, 0x10010, 4);
        le(toc, 0x10000, 4);
        le(toc, 0x10001, 4);
        code(13);
        toc.append("MMOB", 4);
        code(2);
        le(toc, 0x10006, 4);
        le(toc, 0x10007, 4);
        code(5);
        le(toc, nameValueAt, 4);
        le(toc, 7, 4);
        // The reference list object.
        code(1);
        le(toc, 0x10020, 4);
        le(toc, 31, 4);
        le(toc, 32, 4);
        code(5);
        le(toc, pairsAt, 4);
        le(toc, 8, 4);
        code(24);
        // Put the array's bytes before the TOC and fix its offset.
        QByteArray file = data;
        const auto arrayAt = static_cast<quint64>(file.size());
        file.append(refs);
        QByteArray fixed;
        le(fixed, arrayAt, 4);
        toc.replace(patch, 4, fixed);
        QByteArray fixed2;
        le(fixed2, arrayAt + 2, 4);
        toc.replace(patch2, 4, fixed2);
        const auto tocOffset = static_cast<quint64>(file.size());
        Q_UNUSED(tocAt);
        file.append(toc);
        QByteArray label;
        const quint8 magic[8] = {0xA4, 0x43, 0x4D, 0xA5, 0x48, 0x64, 0x72, 0xD7};
        for (int i = 0; i < 8; ++i) label.append(static_cast<char>(magic[i]));
        le(label, 0x0101, 2);
        le(label, 1, 2);
        le(label, 1, 2);
        le(label, 0, 2);
        le(label, tocOffset, 4);
        le(label, static_cast<quint64>(toc.size()), 4);
        file.append(label);

        omf::File f;
        QString why;
        QVERIFY2(f.openData(file, &why), qPrintable(why));
        QVERIFY(!f.container().bigEndian());
        QVERIFY(!f.bigEndian());
        const QList<std::uint32_t> mobs = f.objects(f.head(), QStringLiteral("OMFI:HEAD:Mobs"));
        QCOMPARE(mobs, QList<std::uint32_t>{0x10010});
        QCOMPARE(f.string(0x10010, QStringLiteral("OMFI:MOBJ:Name")), QStringLiteral("Little"));

        // The magic reversed.
        for (int i = 0; i < 8; ++i) file[file.size() - 24 + i] = static_cast<char>(magic[7 - i]);
        QVERIFY2(f.openData(file, &why), qPrintable(why));
        QCOMPARE(f.objects(f.head(), QStringLiteral("OMFI:HEAD:Mobs")), QList<std::uint32_t>{0x10010});
    }

    // Damaged files are refused with a reason, never read past their end.
    void damagedFiles() {
        omf::Builder b;
        b.setObjects(b.head(), QStringLiteral("OMFI:HEAD:Mobs"), {b.create(QStringLiteral("CMOB"))});
        const QByteArray good = b.toBytes();
        QString why;
        omf::File f;
        QVERIFY(!f.openData(QByteArray("not an omf file at all, not even close"), &why));
        QVERIFY(!why.isEmpty());
        // Every truncation and a byte changed in each position of the label: refused or read, never a crash.
        for (qsizetype cut = 1; cut < good.size(); cut += 97) f.openData(good.left(cut), &why);
        for (qsizetype i = good.size() - 24; i < good.size(); ++i) {
            QByteArray bad = good;
            bad[i] = static_cast<char>(bad.at(i) ^ 0x5A);
            f.openData(bad, &why);
        }
    }
};

QTEST_GUILESS_MAIN(TestOmf)
#include "tst_omf.moc"
