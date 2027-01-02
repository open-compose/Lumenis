// OMF Interchange compositions in and out through AAF (omf_interchange.h; docs/spec/omf.md "Through AAF").
//
// OMF 2 and AAF describe the same things with different names: mobs (CMOB, MMOB, SMOB: CompositionMob, MasterMob,
// SourceMob), their slots (MSLT with a TRKD track description: TimelineMobSlot), and the segments in them (SCLP, FILL,
// SEQU, TRAN, TCCP, EFFE, NEST, SREF, SLCT, MGRP: SourceClip, Filler, Sequence, Transition, Timecode, OperationGroup,
// NestedScope, ScopeReference, Selector, EssenceGroup). Data kinds are DDEF objects naming "omfi:data:Picture" and the
// like where AAF has DataDefinitions, and effects EDEF objects naming "omfi:effect:VideoDissolve" and the like where
// AAF has OperationDefinitions.
#include "lumenis/interop/omf_interchange.h"

#include "lumenis/core/branding.h"
#include "lumenis/interop/aaf_writer.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSet>
#include <QTemporaryDir>
#include <QTimeZone>
#include <QUrl>

#include <algorithm>
#include <stdexcept>

namespace lumenis::interop::omf {

namespace {

using aaf::auidFromText;

const QUuid kPicture = auidFromText("01030202-0100-0000-060e-2b3404010101");
const QUuid kSound = auidFromText("01030202-0200-0000-060e-2b3404010101");
const QUuid kTimecode = auidFromText("01030201-0100-0000-060e-2b3404010101");
const QUuid kEdgecode = auidFromText("01030201-0200-0000-060e-2b3404010101");
const QUuid kMatte = auidFromText("05cba731-1daa-11d3-80ad-006008143e6f");
const QUuid kPictureWithMatte = auidFromText("05cba732-1daa-11d3-80ad-006008143e6f");
const QUuid kVideoDissolve = auidFromText("0c3bea40-fc05-11d2-8a29-0050040ef7d2");
const QUuid kAudioDissolve = auidFromText("0c3bea41-fc05-11d2-8a29-0050040ef7d2");
// The namespace of the AUIDs made for OMF's other effects, from their effect IDs.
const QUuid kEffectNamespace(QStringLiteral("{8a0e3c52-6f14-4b7d-9e21-3c5d7a4f0b96}"));
// Our private property keeping a mob's full UMID (ours; other readers skip properties they do not know).
const QString kUmidProperty = QStringLiteral("CUTT:MOBJ:UMID");
// And the AAF UsageCode of composition mobs (subclips, lower-level mobs), which OMF 2 has no property for.
const QString kUsageProperty = QStringLiteral("CUTT:MOBJ:UsageCode");

// Data kinds, OMF's names and AAF's definitions.
QUuid kindAuid(const QString& kind) {
    if (kind == QLatin1String("omfi:data:Picture")) return kPicture;
    if (kind == QLatin1String("omfi:data:PictureWithMatte")) return kPictureWithMatte;
    if (kind == QLatin1String("omfi:data:Matte")) return kMatte;
    if (kind == QLatin1String("omfi:data:Sound") || kind == QLatin1String("omfi:data:StereoSound")) return kSound;
    if (kind == QLatin1String("omfi:data:Timecode") || kind == QLatin1String("omfi:data:TimeCode")) return kTimecode;
    if (kind == QLatin1String("omfi:data:Edgecode") || kind == QLatin1String("omfi:data:EdgeCode")) return kEdgecode;
    return {};
}

QString kindName(const QUuid& auid) {
    static const QHash<QUuid, QString> names{
        {kPicture, QStringLiteral("omfi:data:Picture")},
        {auidFromText("6f3c8ce1-6cef-11d2-807d-006008143e6f"), QStringLiteral("omfi:data:Picture")},
        {kMatte, QStringLiteral("omfi:data:Matte")},
        {kPictureWithMatte, QStringLiteral("omfi:data:PictureWithMatte")},
        {kSound, QStringLiteral("omfi:data:Sound")},
        {auidFromText("78e1ebe1-6cef-11d2-807d-006008143e6f"), QStringLiteral("omfi:data:Sound")},
        {kTimecode, QStringLiteral("omfi:data:Timecode")},
        {auidFromText("01030201-0300-0000-060e-2b3404010101"), QStringLiteral("omfi:data:Timecode")},
        {auidFromText("7f275e81-77e5-11d2-807f-006008143e6f"), QStringLiteral("omfi:data:Timecode")},
        {kEdgecode, QStringLiteral("omfi:data:Edgecode")},
        {auidFromText("d2bb2af0-d234-11d2-89ee-006097116212"), QStringLiteral("omfi:data:Edgecode")},
    };
    return names.value(auid);
}

QVariantMap aafRational(const Rational& r) {
    return {{QStringLiteral("Numerator"), static_cast<qint64>(r.num())}, {QStringLiteral("Denominator"), static_cast<qint64>(r.den())}};
}

std::optional<Rational> rationalOf(const QVariant& v) {
    const QVariantMap m = v.toMap();
    const qint64 num = m.value(QStringLiteral("Numerator")).toLongLong();
    const qint64 den = m.value(QStringLiteral("Denominator")).toLongLong();
    if (den == 0) return std::nullopt;
    return Rational(num, den);
}

QVariantMap aafTimestamp(const QDateTime& when) {
    const QDateTime t = when.toUTC();
    return {{QStringLiteral("date"), QVariantMap{{QStringLiteral("year"), t.date().year()},
                                                 {QStringLiteral("month"), t.date().month()},
                                                 {QStringLiteral("day"), t.date().day()}}},
            {QStringLiteral("time"), QVariantMap{{QStringLiteral("hour"), t.time().hour()},
                                                 {QStringLiteral("minute"), t.time().minute()},
                                                 {QStringLiteral("second"), t.time().second()},
                                                 {QStringLiteral("fraction"), 0}}}};
}

QDateTime timeOf(const QVariant& v) {
    const QVariantMap m = v.toMap();
    const QVariantMap d = m.value(QStringLiteral("date")).toMap();
    const QVariantMap t = m.value(QStringLiteral("time")).toMap();
    const QDate date(d.value(QStringLiteral("year")).toInt(), d.value(QStringLiteral("month")).toInt(), d.value(QStringLiteral("day")).toInt());
    const QTime time(t.value(QStringLiteral("hour")).toInt(), t.value(QStringLiteral("minute")).toInt(), t.value(QStringLiteral("second")).toInt());
    return date.isValid() && time.isValid() ? QDateTime(date, time, QTimeZone::utc()) : QDateTime();
}

// A locator's path as a file URL; Windows paths with their backslashes turned.
QString urlOfPath(QString path) {
    path.replace(QLatin1Char('\\'), QLatin1Char('/'));
    return QUrl::fromLocalFile(path).toString();
}

quint32 be32(const QByteArray& b, qsizetype at) {
    quint32 v = 0;
    for (int i = 0; i < 4; ++i) v = (v << 8) | static_cast<std::uint8_t>(b.at(at + i));
    return v;
}
quint32 le32(const QByteArray& b, qsizetype at) {
    quint32 v = 0;
    for (int i = 3; i >= 0; --i) v = (v << 8) | static_cast<std::uint8_t>(b.at(at + i));
    return v;
}
quint16 be16(const QByteArray& b, qsizetype at) {
    return static_cast<quint16>((static_cast<std::uint8_t>(b.at(at)) << 8) | static_cast<std::uint8_t>(b.at(at + 1)));
}
quint16 le16(const QByteArray& b, qsizetype at) {
    return static_cast<quint16>((static_cast<std::uint8_t>(b.at(at + 1)) << 8) | static_cast<std::uint8_t>(b.at(at)));
}

// What a WAVE or AIFC summary (the file's header, OMF's WAVD and AIFD Summary) says of its sound.
struct SoundFormat {
    int channels = 1;
    int bits = 16;
    int rate = 48000;
};

SoundFormat soundOfSummary(const QByteArray& s) {
    SoundFormat f;
    if (s.startsWith("RIFF")) {
        for (qsizetype at = 12; at + 8 <= s.size();) {
            const quint32 size = le32(s, at + 4);
            if (s.mid(at, 4) == "fmt " && at + 8 + 16 <= s.size()) {
                f.channels = std::max(1, int{le16(s, at + 10)});
                f.rate = static_cast<int>(le32(s, at + 12));
                f.bits = std::max(1, int{le16(s, at + 22)});
                break;
            }
            if (size > static_cast<quint32>(s.size())) break;
            at += 8 + static_cast<qsizetype>(size) + (size & 1);
        }
    } else if (s.startsWith("FORM")) {
        for (qsizetype at = 12; at + 8 <= s.size();) {
            const quint32 size = be32(s, at + 4);
            if (s.mid(at, 4) == "COMM" && at + 8 + 18 <= s.size()) {
                f.channels = std::max(1, int{be16(s, at + 8)});
                f.bits = std::max(1, int{be16(s, at + 14)});
                // An 80-bit extended float: sign and exponent, then the 64-bit mantissa.
                const int exponent = (be16(s, at + 16) & 0x7FFF) - 16383;
                const quint64 mantissa = (quint64{be32(s, at + 18)} << 32) | be32(s, at + 22);
                if (exponent >= 0 && exponent < 63) f.rate = static_cast<int>(mantissa >> (63 - exponent));
                break;
            }
            if (size > static_cast<quint32>(s.size())) break;
            at += 8 + static_cast<qsizetype>(size) + (size & 1);
        }
    }
    if (f.rate <= 0) f.rate = 48000;
    return f;
}

// A WAVE header describing PCM sound (WAVD's Summary).
QByteArray waveSummary(int channels, int rate, int bits) {
    QByteArray h;
    auto le = [&](quint32 v, int size) {
        for (int i = 0; i < size; ++i) h.append(static_cast<char>((v >> (8 * i)) & 0xFF));
    };
    const int block = channels * ((bits + 7) / 8);
    h.append("RIFF");
    le(36, 4);
    h.append("WAVEfmt ");
    le(16, 4);
    le(1, 2);
    le(static_cast<quint32>(channels), 2);
    le(static_cast<quint32>(rate), 4);
    le(static_cast<quint32>(rate * block), 4);
    le(static_cast<quint32>(block), 2);
    le(static_cast<quint32>(bits), 2);
    h.append("data");
    le(0, 4);
    return h;
}

// --- OMF to AAF ---

class ToAaf {
public:
    ToAaf(const File& f, QStringList* warnings, const QString& folder) : f_(f), warnings_(warnings), folder_(folder) {}

    std::optional<QByteArray> run(QString* error) {
        if (f_.majorVersion() < 2) {
            if (error) *error = QStringLiteral("OMF %1.%2 files are not read; export OMF 2.0 or AAF instead").arg(f_.majorVersion()).arg(f_.minorVersion());
            return std::nullopt;
        }
        header();
        // The header's mobs, then any mob it leaves out: some writers list only the source and master mobs there,
        // not their compositions.
        QList<std::uint32_t> mobs = f_.objects(f_.head(), QStringLiteral("OMFI:HEAD:Mobs"));
        const QSet<std::uint32_t> listed(mobs.cbegin(), mobs.cend());
        for (const std::uint32_t id : f_.objectIds()) {
            if (!listed.contains(id) && f_.isA(id, QStringLiteral("MOBJ"))) mobs << id;
        }
        // Every mob's MobID first: source clips name mobs by UID.
        for (const std::uint32_t m : std::as_const(mobs)) {
            const Uid uid = f_.uid(m, QStringLiteral("OMFI:MOBJ:MobID"));
            const QByteArray umid = f_.data(m, kUmidProperty);
            ids_.insert(key(uid), umid.size() == 32 ? aaf::mobIdFromBytes(umid.constData()) : mobIdOf(uid));
        }
        for (const std::uint32_t m : std::as_const(mobs)) mob(m);
        for (auto it = notes_.cbegin(); it != notes_.cend(); ++it) {
            if (warnings_) *warnings_ << (it.value() > 1 ? QStringLiteral("%1 (%2 times)").arg(it.key()).arg(it.value()) : it.key());
        }
        QString why;
        const QByteArray bytes = b_.toBytes(&why);
        if (bytes.isEmpty()) {
            if (error) *error = why;
            return std::nullopt;
        }
        return bytes;
    }

private:
    using Ref = aaf::Builder::Ref;

    static QString key(const Uid& u) { return QStringLiteral("%1.%2.%3").arg(u.prefix).arg(u.major).arg(u.minor); }
    MobId mobOf(const Uid& u) const { return u.isNull() ? MobId() : ids_.value(key(u), mobIdOf(u)); }
    void note(const QString& what) { ++notes_[what]; }

    void header() {
        const Ref h = b_.header();
        const QDateTime when = f_.timeStamp(f_.head(), QStringLiteral("OMFI:HEAD:LastModified"));
        const QDateTime stamp = when.isValid() ? when : QDateTime::currentDateTimeUtc();
        b_.set(h, QStringLiteral("ByteOrder"), 0x4949);
        b_.set(h, QStringLiteral("LastModified"), aafTimestamp(stamp));
        b_.set(h, QStringLiteral("Version"), QVariantMap{{QStringLiteral("major"), 1}, {QStringLiteral("minor"), 1}});
        b_.set(h, QStringLiteral("ObjectModelVersion"), 1);
        const QList<std::uint32_t> ids = f_.objects(f_.head(), QStringLiteral("OMFI:HEAD:IdentificationList"));
        const std::uint32_t idnt = ids.isEmpty() ? 0 : ids.last();
        const Ref id = b_.create(QStringLiteral("Identification"));
        b_.set(id, QStringLiteral("CompanyName"), idnt ? f_.string(idnt, QStringLiteral("OMFI:IDNT:CompanyName")) : QString());
        b_.set(id, QStringLiteral("ProductName"), idnt ? f_.string(idnt, QStringLiteral("OMFI:IDNT:ProductName"), QStringLiteral("OMF")) : QStringLiteral("OMF"));
        b_.set(id, QStringLiteral("ProductVersionString"), QString());
        b_.set(id, QStringLiteral("ProductID"), QUuid());
        b_.set(id, QStringLiteral("Date"), aafTimestamp(stamp));
        b_.set(id, QStringLiteral("GenerationAUID"), QUuid::createUuid());
        b_.append(h, QStringLiteral("IdentificationList"), id);
    }

    QUuid dataDef(const QUuid& auid, const QString& name) {
        if (!defined_.contains(auid)) {
            const Ref d = b_.create(QStringLiteral("DataDefinition"));
            b_.set(d, QStringLiteral("Identification"), auid);
            b_.set(d, QStringLiteral("Name"), name);
            b_.set(d, QStringLiteral("Description"), QString());
            b_.append(b_.dictionary(), QStringLiteral("DataDefinitions"), d);
            defined_.insert(auid);
        }
        return auid;
    }

    // The component's data kind as an AAF definition (Picture for kinds AAF's import has no use for, noted).
    QUuid kindOf(std::uint32_t c) {
        const std::uint32_t ddef = f_.object(c, QStringLiteral("OMFI:CPNT:DataKind"));
        const QString name = ddef ? f_.string(ddef, QStringLiteral("OMFI:DDEF:DataKindID")) : QString();
        const QUuid auid = kindAuid(name);
        if (auid.isNull()) return dataDef(kPicture, QStringLiteral("Picture"));
        const QString shown = name.mid(name.lastIndexOf(QLatin1Char(':')) + 1);
        return dataDef(auid, auid == kSound ? QStringLiteral("Sound") : shown);
    }

    QUuid operation(std::uint32_t edef, const QUuid& kind, bool transition) {
        const QString id = edef ? f_.string(edef, QStringLiteral("OMFI:EDEF:EffectID")) : QString();
        QString name = edef ? f_.string(edef, QStringLiteral("OMFI:EDEF:EffectName")) : QString();
        QUuid auid;
        if (id == QLatin1String("omfi:effect:VideoDissolve") || id == QLatin1String("omfi:effect:SimpleVideoDissolve")) {
            auid = kVideoDissolve;
            name = QStringLiteral("VideoDissolve");
        } else if (id == QLatin1String("omfi:effect:MonoAudioDissolve") || id == QLatin1String("omfi:effect:SimpleMonoAudioDissolve") ||
                   id == QLatin1String("omfi:effect:StereoAudioDissolve")) {
            auid = kAudioDissolve;
            name = QStringLiteral("Audio Dissolve");
        } else {
            if (name.isEmpty()) name = id.isEmpty() ? QStringLiteral("Unknown effect") : id;
            auid = QUuid::createUuidV5(kEffectNamespace, id.isEmpty() ? name : id);
        }
        if (!defined_.contains(auid)) {
            const Ref d = b_.create(QStringLiteral("OperationDefinition"));
            b_.set(d, QStringLiteral("Identification"), auid);
            b_.set(d, QStringLiteral("Name"), name);
            b_.set(d, QStringLiteral("Description"), edef ? f_.string(edef, QStringLiteral("OMFI:EDEF:EffectDescription")) : QString());
            b_.setWeak(d, QStringLiteral("DataDefinition"), kind);
            b_.set(d, QStringLiteral("IsTimeWarp"), edef && f_.integer(edef, QStringLiteral("OMFI:EDEF:IsTimeWarp")) != 0);
            b_.set(d, QStringLiteral("NumberInputs"), transition ? 2 : 1);
            b_.set(d, QStringLiteral("OperationCategory"), QStringLiteral("OperationCategory_Effect"));
            b_.append(b_.dictionary(), QStringLiteral("OperationDefinitions"), d);
            defined_.insert(auid);
        }
        return auid;
    }

    Ref component(const QString& cls, const QUuid& kind, qint64 length) {
        const Ref c = b_.create(cls);
        b_.setWeak(c, QStringLiteral("DataDefinition"), kind);
        b_.set(c, QStringLiteral("Length"), length);
        return c;
    }

    // An effect invocation: its inputs (the effect slots with negative ArgIDs, A = -1 first) as input segments.
    Ref effect(std::uint32_t e, const QUuid& kind, qint64 length, bool transition) {
        const Ref g = component(QStringLiteral("OperationGroup"), kind, length);
        b_.setWeak(g, QStringLiteral("Operation"), operation(f_.object(e, QStringLiteral("OMFI:EFFE:EffectKind")), kind, transition));
        QList<std::pair<qint64, std::uint32_t>> inputs;
        bool parameters = false;
        for (const std::uint32_t slot : f_.objects(e, QStringLiteral("OMFI:EFFE:EffectSlots"))) {
            const qint64 arg = f_.integer(slot, QStringLiteral("OMFI:ESLT:ArgID"));
            const std::uint32_t value = f_.object(slot, QStringLiteral("OMFI:ESLT:ArgValue"));
            if (arg < 0 && value) {
                inputs << std::pair{-arg, value};
            } else {
                parameters = true;
            }
        }
        std::sort(inputs.begin(), inputs.end());
        if (!transition) {
            for (const auto& [arg, value] : inputs) b_.append(g, QStringLiteral("InputSegments"), segment(value));
        }
        if (parameters) note(QStringLiteral("effect parameters are not read"));
        return g;
    }

    Ref segment(std::uint32_t c) {
        const QUuid kind = kindOf(c);
        const qint64 length = f_.integer(c, QStringLiteral("OMFI:CPNT:Length"));
        const QString cls = f_.classOf(c);
        if (f_.isA(c, QStringLiteral("SCLP"))) {
            const Ref s = component(QStringLiteral("SourceClip"), kind, length);
            const Uid source = f_.uid(c, QStringLiteral("OMFI:SCLP:SourceID"));
            b_.set(s, QStringLiteral("SourceID"), QVariant::fromValue(mobOf(source)));
            b_.set(s, QStringLiteral("SourceMobSlotID"), source.isNull() ? 0 : f_.integer(c, QStringLiteral("OMFI:SCLP:SourceTrackID")));
            b_.set(s, QStringLiteral("StartTime"), f_.integer(c, QStringLiteral("OMFI:SCLP:StartTime")));
            return s;
        }
        if (f_.isA(c, QStringLiteral("SEQU"))) {
            const Ref s = component(QStringLiteral("Sequence"), kind, length);
            for (const std::uint32_t part : f_.objects(c, QStringLiteral("OMFI:SEQU:Components"))) {
                if (f_.isA(part, QStringLiteral("TRAN"))) {
                    const QUuid k = kindOf(part);
                    const qint64 len = f_.integer(part, QStringLiteral("OMFI:CPNT:Length"));
                    const Ref t = component(QStringLiteral("Transition"), k, len);
                    b_.set(t, QStringLiteral("CutPoint"), f_.integer(part, QStringLiteral("OMFI:TRAN:CutPoint")));
                    const std::uint32_t e = f_.object(part, QStringLiteral("OMFI:TRAN:Effect"));
                    Ref g;
                    if (e) {
                        g = effect(e, k, len, true);
                    } else {
                        g = component(QStringLiteral("OperationGroup"), k, len);
                        b_.setWeak(g, QStringLiteral("Operation"), operation(0, k, true));
                    }
                    b_.setObject(t, QStringLiteral("OperationGroup"), g);
                    b_.append(s, QStringLiteral("Components"), t);
                } else {
                    b_.append(s, QStringLiteral("Components"), segment(part));
                }
            }
            return s;
        }
        if (f_.isA(c, QStringLiteral("TCCP"))) {
            const Ref t = component(QStringLiteral("Timecode"), dataDef(kTimecode, QStringLiteral("Timecode")), length);
            b_.set(t, QStringLiteral("Start"), f_.integer(c, QStringLiteral("OMFI:TCCP:Start")));
            b_.set(t, QStringLiteral("FPS"), static_cast<int>(f_.integer(c, QStringLiteral("OMFI:TCCP:FPS"), 30)));
            b_.set(t, QStringLiteral("Drop"), f_.integer(c, QStringLiteral("OMFI:TCCP:Drop")) != 0);
            return t;
        }
        if (f_.isA(c, QStringLiteral("EFFE"))) {
            // Audio gain and pan (and private effects of one input, as Pro Tools' exports carry on every clip): the
            // input, the effect noted.
            const std::uint32_t edef = f_.object(c, QStringLiteral("OMFI:EFFE:EffectKind"));
            const QString id = edef ? f_.string(edef, QStringLiteral("OMFI:EDEF:EffectID")) : QString();
            if (id == QLatin1String("omfi:effect:MonoAudioGain") || id == QLatin1String("omfi:effect:MonoAudioPan") ||
                id == QLatin1String("omfi:effect:StereoAudioGain") || id == QLatin1String("omfi:effect:Media100private")) {
                for (const std::uint32_t slot : f_.objects(c, QStringLiteral("OMFI:EFFE:EffectSlots"))) {
                    if (f_.integer(slot, QStringLiteral("OMFI:ESLT:ArgID")) != -1) continue;
                    if (const std::uint32_t input = f_.object(slot, QStringLiteral("OMFI:ESLT:ArgValue"))) {
                        note(QStringLiteral("%1 effects are read as their input").arg(id.mid(id.lastIndexOf(QLatin1Char(':')) + 1)));
                        return segment(input);
                    }
                }
            }
            return effect(c, kind, length, false);
        }
        if (f_.isA(c, QStringLiteral("NEST"))) {
            // A nest's result is its last slot; the slots before it are what its scope references name (OMF 2.1,
            // the Nested Scope class). Picture nests stay nests (AAF's import reads Media Composer's video layers from them).
            const QList<std::uint32_t> inner = f_.objects(c, QStringLiteral("OMFI:NEST:Slots"));
            if (inner.isEmpty()) return component(QStringLiteral("Filler"), kind, length);
            if (kind != kPicture || inner.size() == 1) {
                scopes_.append({inner, inner.size() - 1});
                const Ref r = segment(inner.last());
                scopes_.removeLast();
                return r;
            }
            // Kept as a nest: its references stay references (to the layer below).
            const Ref n = component(QStringLiteral("NestedScope"), kind, length);
            const auto saved = scopes_;
            scopes_.clear();
            for (const std::uint32_t layer : inner) b_.append(n, QStringLiteral("Slots"), segment(layer));
            scopes_ = saved;
            return n;
        }
        if (f_.isA(c, QStringLiteral("SREF"))) {
            // A reference to an earlier slot of a nest being read: that slot's segment.
            const qint64 scope = f_.integer(c, QStringLiteral("OMFI:SREF:RelativeScope"));
            const qint64 back = f_.integer(c, QStringLiteral("OMFI:SREF:RelativeSlot"));
            if (scope >= 0 && scope < scopes_.size()) {
                const auto [inner, at] = scopes_.at(scopes_.size() - 1 - scope);
                const qsizetype target = at - back;
                if (back > 0 && target >= 0 && target < inner.size()) {
                    const auto saved = scopes_;
                    scopes_.resize(scopes_.size() - scope);
                    scopes_.last().second = target;
                    const Ref r = segment(inner.at(target));
                    scopes_ = saved;
                    return r;
                }
            }
            const Ref r = component(QStringLiteral("ScopeReference"), kind, length);
            b_.set(r, QStringLiteral("RelativeScope"), f_.integer(c, QStringLiteral("OMFI:SREF:RelativeScope")));
            b_.set(r, QStringLiteral("RelativeSlot"), f_.integer(c, QStringLiteral("OMFI:SREF:RelativeSlot")));
            return r;
        }
        if (f_.isA(c, QStringLiteral("SLCT"))) {
            const Ref s = component(QStringLiteral("Selector"), kind, length);
            if (const std::uint32_t selected = f_.object(c, QStringLiteral("OMFI:SLCT:Selected"))) {
                b_.setObject(s, QStringLiteral("Selected"), segment(selected));
            }
            for (const std::uint32_t a : f_.objects(c, QStringLiteral("OMFI:SLCT:Alternates"))) b_.append(s, QStringLiteral("Alternates"), segment(a));
            return s;
        }
        if (f_.isA(c, QStringLiteral("MGRP"))) {
            const Ref g = component(QStringLiteral("EssenceGroup"), kind, length);
            for (const std::uint32_t a : f_.objects(c, QStringLiteral("OMFI:MGRP:Choices"))) b_.append(g, QStringLiteral("Choices"), segment(a));
            return g;
        }
        if (f_.isA(c, QStringLiteral("PDWN"))) {
            // Pulldown changes the rate its input is at: the input is read as it is, noted.
            if (const std::uint32_t input = f_.object(c, QStringLiteral("OMFI:PDWN:InputSegment"))) {
                note(QStringLiteral("pulldown objects are read as their input"));
                return segment(input);
            }
        }
        if (!f_.isA(c, QStringLiteral("FILL")) && !f_.isA(c, QStringLiteral("ECCP"))) {
            note(QStringLiteral("%1 objects are read as filler").arg(cls));
        }
        return component(QStringLiteral("Filler"), kind, length);
    }

    Ref descriptor(std::uint32_t d) {
        Ref out = -1;
        const bool file = f_.isA(d, QStringLiteral("MDFL"));
        if (f_.isA(d, QStringLiteral("MDTP"))) {
            out = b_.create(QStringLiteral("TapeDescriptor"));
        } else if (f_.isA(d, QStringLiteral("MDFM"))) {
            out = b_.create(QStringLiteral("FilmDescriptor"));
        } else if (f_.isA(d, QStringLiteral("WAVD")) || f_.isA(d, QStringLiteral("AIFD"))) {
            const SoundFormat s = soundOfSummary(f_.data(d, f_.isA(d, QStringLiteral("WAVD")) ? QStringLiteral("OMFI:WAVD:Summary") : QStringLiteral("OMFI:AIFD:Summary")));
            out = b_.create(QStringLiteral("PCMDescriptor"));
            const int block = s.channels * ((s.bits + 7) / 8);
            b_.set(out, QStringLiteral("AudioSamplingRate"), aafRational(Rational(s.rate)));
            b_.set(out, QStringLiteral("Channels"), s.channels);
            b_.set(out, QStringLiteral("QuantizationBits"), s.bits);
            b_.set(out, QStringLiteral("BlockAlign"), block);
            b_.set(out, QStringLiteral("AverageBPS"), s.rate * block);
        } else if (file) {
            // Pictures (DIDD, CDCI, RGBA, TIFD, JPEG) and media of other kinds, as CDCI pictures.
            const bool didd = f_.isA(d, QStringLiteral("DIDD"));
            out = b_.create(QStringLiteral("CDCIDescriptor"));
            b_.set(out, QStringLiteral("StoredHeight"), didd ? f_.integer(d, QStringLiteral("OMFI:DIDD:StoredHeight"), 486) : 486);
            b_.set(out, QStringLiteral("StoredWidth"), didd ? f_.integer(d, QStringLiteral("OMFI:DIDD:StoredWidth"), 720) : 720);
            static const QStringList layouts{QStringLiteral("FullFrame"), QStringLiteral("SeparateFields"), QStringLiteral("OneField"),
                                             QStringLiteral("MixedFields")};
            const qint64 layout = didd ? f_.integer(d, QStringLiteral("OMFI:DIDD:FrameLayout")) : 0;
            b_.set(out, QStringLiteral("FrameLayout"), layouts.value(static_cast<int>(layout), layouts.first()));
            b_.set(out, QStringLiteral("VideoLineMap"), QVariantList{0, 0});
            const auto aspect = didd ? f_.rational(d, QStringLiteral("OMFI:DIDD:ImageAspectRatio")) : std::nullopt;
            b_.set(out, QStringLiteral("ImageAspectRatio"), aafRational(aspect && aspect->num() > 0 ? *aspect : Rational(4, 3)));
            b_.set(out, QStringLiteral("ComponentWidth"), f_.integer(d, QStringLiteral("OMFI:CDCI:ComponentWidth"), 8));
            b_.set(out, QStringLiteral("HorizontalSubsampling"), f_.integer(d, QStringLiteral("OMFI:CDCI:HorizontalSubsampling"), 2));
        } else {
            // A media descriptor of no file: the media was imported from somewhere the locators say.
            out = b_.create(QStringLiteral("ImportDescriptor"));
        }
        if (file) {
            b_.set(out, QStringLiteral("SampleRate"), aafRational(f_.rational(d, QStringLiteral("OMFI:MDFL:SampleRate")).value_or(Rational(25))));
            b_.set(out, QStringLiteral("Length"), f_.integer(d, QStringLiteral("OMFI:MDFL:Length")));
        }
        for (const std::uint32_t l : f_.objects(d, QStringLiteral("OMFI:MDES:Locator"))) {
            QString url;
            if (f_.isA(l, QStringLiteral("NETL"))) {
                url = f_.string(l, QStringLiteral("OMFI:NETL:URLString"));
            } else {
                for (const QString& p : {QStringLiteral("OMFI:UNXL:PathName"), QStringLiteral("OMFI:DOSL:PathName"), QStringLiteral("OMFI:WINL:PathName"),
                                         QStringLiteral("OMFI:MACL:PathName"), QStringLiteral("OMFI:MACL:FileName")}) {
                    if (const QString path = f_.string(l, p); !path.isEmpty()) {
                        url = urlOfPath(located(path));
                        break;
                    }
                }
            }
            if (url.isEmpty()) continue;
            const Ref n = b_.create(QStringLiteral("NetworkLocator"));
            b_.set(n, QStringLiteral("URLString"), url);
            b_.append(out, QStringLiteral("Locator"), n);
        }
        return out;
    }

    void mob(std::uint32_t m) {
        QString cls;
        if (f_.isA(m, QStringLiteral("CMOB"))) {
            cls = QStringLiteral("CompositionMob");
        } else if (f_.isA(m, QStringLiteral("MMOB"))) {
            cls = QStringLiteral("MasterMob");
        } else if (f_.isA(m, QStringLiteral("SMOB"))) {
            cls = QStringLiteral("SourceMob");
        } else {
            note(QStringLiteral("%1 mobs are not read").arg(f_.classOf(m)));
            return;
        }
        const Ref r = b_.create(cls);
        const QDateTime now = QDateTime::currentDateTimeUtc();
        const QDateTime created = f_.timeStamp(m, QStringLiteral("OMFI:MOBJ:CreationTime"));
        const QDateTime modified = f_.timeStamp(m, QStringLiteral("OMFI:MOBJ:LastModified"));
        b_.set(r, QStringLiteral("MobID"), QVariant::fromValue(mobOf(f_.uid(m, QStringLiteral("OMFI:MOBJ:MobID")))));
        b_.set(r, QStringLiteral("Name"), f_.string(m, QStringLiteral("OMFI:MOBJ:Name")));
        b_.set(r, QStringLiteral("CreationTime"), aafTimestamp(created.isValid() ? created : now));
        b_.set(r, QStringLiteral("LastModified"), aafTimestamp(modified.isValid() ? modified : now));
        if (const QString usage = f_.string(m, kUsageProperty); !usage.isEmpty()) b_.set(r, QStringLiteral("UsageCode"), usage);
        // User attributes with text or numbers: the AAF user comments the bins' columns come from.
        if (const std::uint32_t attrs = f_.object(m, QStringLiteral("OMFI:MOBJ:UserAttributes"))) {
            for (const std::uint32_t a : f_.objects(attrs, QStringLiteral("OMFI:ATTR:AttrRefs"))) {
                const QString name = f_.string(a, QStringLiteral("OMFI:ATTB:Name"));
                const qint64 kind = f_.integer(a, QStringLiteral("OMFI:ATTB:Kind"));
                if (name.isEmpty() || (kind != 1 && kind != 2)) continue;
                const QString value = kind == 2 ? f_.string(a, QStringLiteral("OMFI:ATTB:StringAttribute"))
                                                : QString::number(f_.integer(a, QStringLiteral("OMFI:ATTB:IntAttribute")));
                const Ref c = b_.create(QStringLiteral("TaggedValue"));
                b_.set(c, QStringLiteral("Name"), name);
                b_.setIndirect(c, QStringLiteral("Value"), QStringLiteral("aafString"), value);
                b_.append(r, QStringLiteral("UserComments"), c);
            }
        }
        for (const std::uint32_t s : f_.objects(m, QStringLiteral("OMFI:MOBJ:Slots"))) {
            const std::uint32_t track = f_.object(s, QStringLiteral("OMFI:MSLT:TrackDesc"));
            const std::uint32_t seg = f_.object(s, QStringLiteral("OMFI:MSLT:Segment"));
            if (!track || !seg) continue; // slots inside the mob (effect arguments) have no track description
            const Ref slot = b_.create(QStringLiteral("TimelineMobSlot"));
            b_.set(slot, QStringLiteral("SlotID"), f_.integer(track, QStringLiteral("OMFI:TRKD:TrackID")));
            b_.set(slot, QStringLiteral("SlotName"), f_.string(track, QStringLiteral("OMFI:TRKD:TrackName")));
            if (f_.has(track, QStringLiteral("OMFI:TRKD:PhysicalTrack"))) {
                b_.set(slot, QStringLiteral("PhysicalTrackNumber"), f_.integer(track, QStringLiteral("OMFI:TRKD:PhysicalTrack")));
            }
            b_.set(slot, QStringLiteral("EditRate"), aafRational(f_.rational(s, QStringLiteral("OMFI:MSLT:EditRate")).value_or(Rational(25))));
            b_.set(slot, QStringLiteral("Origin"), f_.integer(track, QStringLiteral("OMFI:TRKD:Origin")));
            b_.setObject(slot, QStringLiteral("Segment"), segment(seg));
            b_.append(r, QStringLiteral("Slots"), slot);
        }
        if (cls == QLatin1String("SourceMob")) {
            const std::uint32_t d = f_.object(m, QStringLiteral("OMFI:SMOB:MediaDescription"));
            b_.setObject(r, QStringLiteral("EssenceDescription"), d ? descriptor(d) : b_.create(QStringLiteral("ImportDescriptor")));
        }
        b_.append(b_.content(), QStringLiteral("Mobs"), r);
    }

    // A locator's file with no folder (Mac locators name a directory by an ID no other computer can follow): beside the
    // OMF file, where OMF exports put their media, or in its "Audio Files" folder; beside it when in neither.
    QString located(const QString& path) const {
        if (folder_.isEmpty() || path.contains(QLatin1Char('/')) || path.contains(QLatin1Char('\\')) || path.contains(QLatin1Char(':'))) return path;
        const QDir dir(folder_);
        for (const QString& candidate : {dir.filePath(path), dir.filePath(QStringLiteral("Audio Files/") + path)}) {
            if (QFileInfo::exists(candidate)) return candidate;
        }
        return dir.filePath(path);
    }

    const File& f_;
    QStringList* warnings_;
    QString folder_;
    aaf::Builder b_;
    QHash<QString, MobId> ids_;
    QSet<QUuid> defined_;
    QMap<QString, int> notes_;
    // The nests being read, innermost last: their slots and the one being read.
    QList<std::pair<QList<std::uint32_t>, qsizetype>> scopes_;
};

// --- AAF to OMF ---

class FromAaf {
public:
    FromAaf(const aaf::File& a, Builder& o, QStringList* warnings) : a_(a), o_(o), warnings_(warnings) {}

    bool run(QString* error) {
        Q_UNUSED(error);
        QList<std::uint32_t> mobs;
        QList<std::uint32_t> primary;
        for (const aaf::Object& m : a_.mobs()) {
            const std::uint32_t id = mob(m);
            if (!id) continue;
            mobs << id;
            if (m.isA(QStringLiteral("CompositionMob"))) primary << id;
        }
        const std::uint32_t h = o_.head();
        o_.setObjects(h, QStringLiteral("OMFI:HEAD:Mobs"), mobs);
        o_.setObjects(h, QStringLiteral("OMFI:HEAD:PrimaryMobs"), primary);
        o_.setObjects(h, QStringLiteral("OMFI:HEAD:MediaData"), {});
        o_.setObjects(h, QStringLiteral("OMFI:HEAD:ClassDictionary"), {});
        o_.setObjects(h, QStringLiteral("OMFI:HEAD:DefinitionObjects"), definitions_);
        o_.setTimeStamp(h, QStringLiteral("OMFI:HEAD:LastModified"), QDateTime::currentDateTimeUtc());
        const std::uint32_t id = o_.create(QStringLiteral("IDNT"));
        o_.setString(id, QStringLiteral("OMFI:IDNT:CompanyName"), QString::fromLatin1(branding::kOrganization));
        o_.setString(id, QStringLiteral("OMFI:IDNT:ProductName"), QString::fromLatin1(branding::kProductName));
        QByteArray version;
        const QStringList parts = QString::fromLatin1(branding::kVersion).split(QLatin1Char('.'));
        for (int i = 0; i < 5; ++i) {
            const int v = i < 4 ? parts.value(i).toInt() : 1; // kVersionReleased
            version.append(static_cast<char>((v >> 8) & 0xFF));
            version.append(static_cast<char>(v & 0xFF));
        }
        o_.setData(id, QStringLiteral("OMFI:IDNT:ProductVersion"), QStringLiteral("omfi:ProductVersion"), version);
        o_.setInteger(id, QStringLiteral("OMFI:IDNT:ProductID"), QStringLiteral("omfi:Int32"), 0);
        o_.setTimeStamp(id, QStringLiteral("OMFI:IDNT:Date"), QDateTime::currentDateTimeUtc());
        o_.setObjects(h, QStringLiteral("OMFI:HEAD:IdentificationList"), {id});
        for (auto it = notes_.cbegin(); it != notes_.cend(); ++it) {
            if (warnings_) *warnings_ << (it.value() > 1 ? QStringLiteral("%1 (%2 times)").arg(it.key()).arg(it.value()) : it.key());
        }
        return true;
    }

private:
    void note(const QString& what) { ++notes_[what]; }

    std::uint32_t dataKind(const aaf::Object& c) {
        const auto key = c.weakKey(QStringLiteral("DataDefinition"));
        QString name = key && key->key.size() == 16 ? kindName(aaf::auidFromBytes(key->key.constData())) : QString();
        if (name.isEmpty()) name = QStringLiteral("omfi:data:Picture");
        if (const auto it = kinds_.constFind(name); it != kinds_.constEnd()) return *it;
        const std::uint32_t d = o_.create(QStringLiteral("DDEF"));
        o_.setString(d, QStringLiteral("OMFI:DDEF:DataKindID"), name, QStringLiteral("omfi:UniqueName"));
        kinds_.insert(name, d);
        definitions_ << d;
        return d;
    }

    std::uint32_t effectDef(const aaf::Object& group) {
        const auto key = group.weakKey(QStringLiteral("Operation"));
        const QUuid auid = key && key->key.size() == 16 ? aaf::auidFromBytes(key->key.constData()) : QUuid();
        QString name;
        for (const aaf::Object& d : a_.dictionary().objects(QStringLiteral("OperationDefinitions"))) {
            if (d.auid(QStringLiteral("Identification")) == auid) name = d.string(QStringLiteral("Name"));
        }
        const bool video = auid == kVideoDissolve;
        const bool audio = auid == kAudioDissolve;
        // Dissolves are OMF's own; other effects keep their names under our prefix.
        const QString id = video ? QStringLiteral("omfi:effect:VideoDissolve")
                           : audio ? QStringLiteral("omfi:effect:SimpleMonoAudioDissolve")
                                   : QStringLiteral("cutthulhu:effect:") + (name.isEmpty() ? auid.toString(QUuid::WithoutBraces) : name);
        if (const auto it = effects_.constFind(id); it != effects_.constEnd()) return *it;
        const std::uint32_t e = o_.create(QStringLiteral("EDEF"));
        o_.setString(e, QStringLiteral("OMFI:EDEF:EffectID"), id, QStringLiteral("omfi:UniqueName"));
        o_.setString(e, QStringLiteral("OMFI:EDEF:EffectName"), video ? QStringLiteral("Video Dissolve") : audio ? QStringLiteral("Mono Audio Dissolve") : name);
        o_.setInteger(e, QStringLiteral("OMFI:EDEF:IsTimeWarp"), QStringLiteral("omfi:Boolean"), 0);
        effects_.insert(id, e);
        definitions_ << e;
        return e;
    }

    std::uint32_t component(const QString& cls, const aaf::Object& c) {
        const std::uint32_t o = o_.create(cls);
        o_.setObject(o, QStringLiteral("OMFI:CPNT:DataKind"), dataKind(c));
        o_.setInteger(o, QStringLiteral("OMFI:CPNT:Length"), QStringLiteral("omfi:Length32"), c.integer(QStringLiteral("Length")));
        return o;
    }

    std::uint32_t effect(const aaf::Object& g, bool transition) {
        const std::uint32_t e = component(QStringLiteral("EFFE"), g);
        o_.setObject(e, QStringLiteral("OMFI:EFFE:EffectKind"), effectDef(g));
        QList<std::uint32_t> effectSlots;
        if (!transition) {
            qint64 arg = -1;
            for (const aaf::Object& input : g.objects(QStringLiteral("InputSegments"))) {
                const std::uint32_t slot = o_.create(QStringLiteral("ESLT"));
                o_.setInteger(slot, QStringLiteral("OMFI:ESLT:ArgID"), QStringLiteral("omfi:ArgIDType"), arg--);
                o_.setObject(slot, QStringLiteral("OMFI:ESLT:ArgValue"), segment(input));
                effectSlots << slot;
            }
        }
        if (!g.objects(QStringLiteral("Parameters")).isEmpty()) note(QStringLiteral("effect parameters are not written"));
        o_.setObjects(e, QStringLiteral("OMFI:EFFE:EffectSlots"), effectSlots);
        return e;
    }

    std::uint32_t segment(const aaf::Object& c) {
        if (c.isA(QStringLiteral("SourceClip"))) {
            const std::uint32_t s = component(QStringLiteral("SCLP"), c);
            const MobId source = c.mobId(QStringLiteral("SourceID"));
            o_.setUid(s, QStringLiteral("OMFI:SCLP:SourceID"), source.isNull() ? Uid{} : uidOf(source));
            o_.setInteger(s, QStringLiteral("OMFI:SCLP:SourceTrackID"), QStringLiteral("omfi:UInt32"), c.integer(QStringLiteral("SourceMobSlotID")));
            o_.setInteger(s, QStringLiteral("OMFI:SCLP:StartTime"), QStringLiteral("omfi:Position32"), c.integer(QStringLiteral("StartTime")));
            return s;
        }
        if (c.isA(QStringLiteral("Sequence"))) {
            const std::uint32_t s = component(QStringLiteral("SEQU"), c);
            QList<std::uint32_t> parts;
            for (const aaf::Object& part : c.objects(QStringLiteral("Components"))) {
                if (part.isA(QStringLiteral("Transition"))) {
                    const std::uint32_t t = component(QStringLiteral("TRAN"), part);
                    o_.setInteger(t, QStringLiteral("OMFI:TRAN:CutPoint"), QStringLiteral("omfi:Position32"), part.integer(QStringLiteral("CutPoint")));
                    if (const aaf::Object g = part.object(QStringLiteral("OperationGroup"))) o_.setObject(t, QStringLiteral("OMFI:TRAN:Effect"), effect(g, true));
                    parts << t;
                } else {
                    parts << segment(part);
                }
            }
            o_.setObjects(s, QStringLiteral("OMFI:SEQU:Components"), parts);
            return s;
        }
        if (c.isA(QStringLiteral("Timecode"))) {
            const std::uint32_t t = component(QStringLiteral("TCCP"), c);
            o_.setInteger(t, QStringLiteral("OMFI:TCCP:Start"), QStringLiteral("omfi:Position32"), c.integer(QStringLiteral("Start")));
            o_.setInteger(t, QStringLiteral("OMFI:TCCP:FPS"), QStringLiteral("omfi:UInt16"), c.integer(QStringLiteral("FPS")));
            o_.setInteger(t, QStringLiteral("OMFI:TCCP:Drop"), QStringLiteral("omfi:Boolean"), c.value(QStringLiteral("Drop")).toBool() ? 1 : 0);
            return t;
        }
        if (c.isA(QStringLiteral("OperationGroup"))) return effect(c, false);
        if (c.isA(QStringLiteral("NestedScope"))) {
            const std::uint32_t n = component(QStringLiteral("NEST"), c);
            QList<std::uint32_t> inner;
            for (const aaf::Object& s : c.objects(QStringLiteral("Slots"))) inner << segment(s);
            o_.setObjects(n, QStringLiteral("OMFI:NEST:Slots"), inner);
            return n;
        }
        if (c.isA(QStringLiteral("ScopeReference"))) {
            const std::uint32_t r = component(QStringLiteral("SREF"), c);
            o_.setInteger(r, QStringLiteral("OMFI:SREF:RelativeScope"), QStringLiteral("omfi:UInt32"), c.integer(QStringLiteral("RelativeScope")));
            o_.setInteger(r, QStringLiteral("OMFI:SREF:RelativeSlot"), QStringLiteral("omfi:UInt32"), c.integer(QStringLiteral("RelativeSlot")));
            return r;
        }
        if (c.isA(QStringLiteral("Selector"))) {
            const std::uint32_t s = component(QStringLiteral("SLCT"), c);
            if (const aaf::Object sel = c.object(QStringLiteral("Selected"))) o_.setObject(s, QStringLiteral("OMFI:SLCT:Selected"), segment(sel));
            QList<std::uint32_t> alternates;
            for (const aaf::Object& a : c.objects(QStringLiteral("Alternates"))) alternates << segment(a);
            o_.setObjects(s, QStringLiteral("OMFI:SLCT:Alternates"), alternates);
            return s;
        }
        if (c.isA(QStringLiteral("EssenceGroup"))) {
            const std::uint32_t g = component(QStringLiteral("MGRP"), c);
            QList<std::uint32_t> choices;
            for (const aaf::Object& a : c.objects(QStringLiteral("Choices"))) choices << segment(a);
            o_.setObjects(g, QStringLiteral("OMFI:MGRP:Choices"), choices);
            return g;
        }
        if (!c.isA(QStringLiteral("Filler"))) note(QStringLiteral("%1 objects are written as filler").arg(c.className()));
        return component(QStringLiteral("FILL"), c);
    }

    void locators(std::uint32_t d, const aaf::Object& descriptor) {
        QList<std::uint32_t> out;
        for (const aaf::Object& l : descriptor.objects(QStringLiteral("Locator"))) {
            const QString url = l.string(QStringLiteral("URLString"));
            if (url.isEmpty()) continue;
            const std::uint32_t n = o_.create(QStringLiteral("NETL"));
            o_.setString(n, QStringLiteral("OMFI:NETL:URLString"), url);
            out << n;
            // The path too, for readers that know only the platforms' locators.
            const QString path = QUrl(url).isLocalFile() ? QUrl(url).toLocalFile() : QString();
            if (path.isEmpty()) continue;
            const bool windows = path.size() > 2 && path.at(1) == QLatin1Char(':');
            const std::uint32_t p = o_.create(windows ? QStringLiteral("DOSL") : QStringLiteral("UNXL"));
            o_.setString(p, windows ? QStringLiteral("OMFI:DOSL:PathName") : QStringLiteral("OMFI:UNXL:PathName"),
                         windows ? QDir::toNativeSeparators(path).replace(QLatin1Char('/'), QLatin1Char('\\')) : path);
            out << p;
        }
        o_.setObjects(d, QStringLiteral("OMFI:MDES:Locator"), out);
    }

    std::uint32_t descriptor(const aaf::Object& d) {
        std::uint32_t out = 0;
        if (d.isA(QStringLiteral("TapeDescriptor"))) {
            out = o_.create(QStringLiteral("MDTP"));
        } else if (d.isA(QStringLiteral("FilmDescriptor"))) {
            out = o_.create(QStringLiteral("MDFM"));
        } else if (d.isA(QStringLiteral("ImportDescriptor")) || !d.isA(QStringLiteral("FileDescriptor"))) {
            out = o_.create(QStringLiteral("MDES"));
        } else {
            const bool sound = d.isA(QStringLiteral("SoundDescriptor"));
            out = o_.create(sound ? QStringLiteral("WAVD") : QStringLiteral("CDCI"));
            o_.setRational(out, QStringLiteral("OMFI:MDFL:SampleRate"), rationalOf(d.value(QStringLiteral("SampleRate"))).value_or(Rational(25)));
            o_.setInteger(out, QStringLiteral("OMFI:MDFL:Length"), QStringLiteral("omfi:Length32"), d.integer(QStringLiteral("Length")));
            o_.setInteger(out, QStringLiteral("OMFI:MDFL:IsOMFI"), QStringLiteral("omfi:Boolean"), 0);
            if (sound) {
                const auto rate = rationalOf(d.value(QStringLiteral("AudioSamplingRate"))).value_or(Rational(48000));
                const int hz = rate.den() ? static_cast<int>(rate.num() / rate.den()) : 48000;
                o_.setData(out, QStringLiteral("OMFI:WAVD:Summary"), QStringLiteral("omfi:DataValue"),
                           waveSummary(static_cast<int>(d.integer(QStringLiteral("Channels"), 1)), hz,
                                       static_cast<int>(d.integer(QStringLiteral("QuantizationBits"), 16))));
            } else {
                o_.setInteger(out, QStringLiteral("OMFI:DIDD:StoredHeight"), QStringLiteral("omfi:UInt32"), d.integer(QStringLiteral("StoredHeight"), 486));
                o_.setInteger(out, QStringLiteral("OMFI:DIDD:StoredWidth"), QStringLiteral("omfi:UInt32"), d.integer(QStringLiteral("StoredWidth"), 720));
                static const QStringList layouts{QStringLiteral("FullFrame"), QStringLiteral("SeparateFields"), QStringLiteral("OneField"),
                                                 QStringLiteral("MixedFields")};
                const qsizetype layout = layouts.indexOf(d.value(QStringLiteral("FrameLayout")).toString());
                o_.setInteger(out, QStringLiteral("OMFI:DIDD:FrameLayout"), QStringLiteral("omfi:LayoutType"), std::max<qsizetype>(0, layout));
                o_.setRational(out, QStringLiteral("OMFI:DIDD:ImageAspectRatio"),
                               rationalOf(d.value(QStringLiteral("ImageAspectRatio"))).value_or(Rational(4, 3)));
                o_.setInteger(out, QStringLiteral("OMFI:CDCI:ComponentWidth"), QStringLiteral("omfi:Int32"), d.integer(QStringLiteral("ComponentWidth"), 8));
                o_.setInteger(out, QStringLiteral("OMFI:CDCI:HorizontalSubsampling"), QStringLiteral("omfi:UInt32"),
                              d.integer(QStringLiteral("HorizontalSubsampling"), 2));
            }
        }
        locators(out, d);
        return out;
    }

    std::uint32_t mob(const aaf::Object& m) {
        QString cls;
        if (m.isA(QStringLiteral("CompositionMob"))) {
            cls = QStringLiteral("CMOB");
        } else if (m.isA(QStringLiteral("MasterMob"))) {
            cls = QStringLiteral("MMOB");
        } else if (m.isA(QStringLiteral("SourceMob"))) {
            cls = QStringLiteral("SMOB");
        } else {
            note(QStringLiteral("%1 mobs are not written").arg(m.className()));
            return 0;
        }
        const std::uint32_t o = o_.create(cls);
        const MobId id = m.mobId(QStringLiteral("MobID"));
        o_.setUid(o, QStringLiteral("OMFI:MOBJ:MobID"), uidOf(id));
        o_.setData(o, kUmidProperty, QStringLiteral("omfi:DataValue"), aaf::mobIdBytes(id));
        o_.setString(o, QStringLiteral("OMFI:MOBJ:Name"), m.string(QStringLiteral("Name")));
        const QDateTime created = timeOf(m.value(QStringLiteral("CreationTime")));
        const QDateTime modified = timeOf(m.value(QStringLiteral("LastModified")));
        if (created.isValid()) o_.setTimeStamp(o, QStringLiteral("OMFI:MOBJ:CreationTime"), created);
        if (modified.isValid()) o_.setTimeStamp(o, QStringLiteral("OMFI:MOBJ:LastModified"), modified);
        if (const QString usage = m.string(QStringLiteral("UsageCode")); !usage.isEmpty()) {
            o_.setString(o, kUsageProperty, usage, QStringLiteral("omfi:UniqueName"));
        }
        // User comments as string attributes.
        QList<std::uint32_t> attrs;
        for (const aaf::Object& c : m.objects(QStringLiteral("UserComments"))) {
            const std::uint32_t a = o_.create(QStringLiteral("ATTB"));
            o_.setInteger(a, QStringLiteral("OMFI:ATTB:Kind"), QStringLiteral("omfi:AttrKind"), 2);
            o_.setString(a, QStringLiteral("OMFI:ATTB:Name"), c.string(QStringLiteral("Name")));
            o_.setString(a, QStringLiteral("OMFI:ATTB:StringAttribute"), c.value(QStringLiteral("Value")).toString());
            attrs << a;
        }
        if (!attrs.isEmpty()) {
            const std::uint32_t list = o_.create(QStringLiteral("ATTR"));
            o_.setObjects(list, QStringLiteral("OMFI:ATTR:AttrRefs"), attrs);
            o_.setObject(o, QStringLiteral("OMFI:MOBJ:UserAttributes"), list);
        }
        QList<std::uint32_t> mobSlots;
        for (const aaf::Object& s : m.objects(QStringLiteral("Slots"))) {
            if (!s.isA(QStringLiteral("TimelineMobSlot"))) {
                note(QStringLiteral("%1 slots are not written").arg(s.className()));
                continue;
            }
            const aaf::Object seg = s.object(QStringLiteral("Segment"));
            if (!seg) continue;
            const std::uint32_t slot = o_.create(QStringLiteral("MSLT"));
            o_.setRational(slot, QStringLiteral("OMFI:MSLT:EditRate"), rationalOf(s.value(QStringLiteral("EditRate"))).value_or(Rational(25)));
            o_.setObject(slot, QStringLiteral("OMFI:MSLT:Segment"), segment(seg));
            const std::uint32_t track = o_.create(QStringLiteral("TRKD"));
            o_.setInteger(track, QStringLiteral("OMFI:TRKD:Origin"), QStringLiteral("omfi:Position32"), s.integer(QStringLiteral("Origin")));
            o_.setInteger(track, QStringLiteral("OMFI:TRKD:TrackID"), QStringLiteral("omfi:UInt32"), s.integer(QStringLiteral("SlotID")));
            if (const QString name = s.string(QStringLiteral("SlotName")); !name.isEmpty()) o_.setString(track, QStringLiteral("OMFI:TRKD:TrackName"), name);
            if (s.has(QStringLiteral("PhysicalTrackNumber"))) {
                o_.setInteger(track, QStringLiteral("OMFI:TRKD:PhysicalTrack"), QStringLiteral("omfi:UInt32"), s.integer(QStringLiteral("PhysicalTrackNumber")));
            }
            o_.setObject(slot, QStringLiteral("OMFI:MSLT:TrackDesc"), track);
            mobSlots << slot;
        }
        o_.setObjects(o, QStringLiteral("OMFI:MOBJ:Slots"), mobSlots);
        if (cls == QLatin1String("SMOB")) {
            if (const aaf::Object d = m.object(QStringLiteral("EssenceDescription"))) o_.setObject(o, QStringLiteral("OMFI:SMOB:MediaDescription"), descriptor(d));
        }
        return o;
    }

    const aaf::File& a_;
    Builder& o_;
    QStringList* warnings_;
    QHash<QString, std::uint32_t> kinds_;
    QHash<QString, std::uint32_t> effects_;
    QList<std::uint32_t> definitions_;
    QMap<QString, int> notes_;
};

} // namespace

bool isOmfFile(const QString& path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly) || f.size() < 24) return false;
    f.seek(f.size() - 24);
    if (!bento::Container::isBento(f.read(24))) return false;
    // A Bento container could hold other things: OMF's files name OMF's class property.
    File file;
    return file.open(path);
}

MobId mobIdOf(const Uid& uid) {
    MobId::Bytes b{0x06, 0x0A, 0x2B, 0x34, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x0F, 0x00, 0x13, 0x00, 0x00, 0x00};
    auto put = [&](int at, std::int32_t v) {
        const auto u = static_cast<std::uint32_t>(v);
        for (int i = 0; i < 4; ++i) b[static_cast<size_t>(at + i)] = static_cast<std::uint8_t>(u >> (24 - 8 * i));
    };
    put(16, uid.prefix);
    put(20, uid.major);
    put(24, uid.minor);
    b[28] = 'O';
    b[29] = 'M';
    b[30] = 'F';
    b[31] = 'I';
    return MobId(b);
}

Uid uidOf(const MobId& mob) {
    const MobId::Bytes& b = mob.bytes();
    auto get = [&](const std::uint8_t* p) {
        return static_cast<std::int32_t>((std::uint32_t{p[0]} << 24) | (std::uint32_t{p[1]} << 16) | (std::uint32_t{p[2]} << 8) | p[3]);
    };
    if (b[28] == 'O' && b[29] == 'M' && b[30] == 'F' && b[31] == 'I' && b[0] == 0x06 && b[10] == 0x0F) {
        return Uid{get(&b[16]), get(&b[20]), get(&b[24])};
    }
    const QByteArray hash = QCryptographicHash::hash(QByteArray(reinterpret_cast<const char*>(b.data()), 32), QCryptographicHash::Sha1);
    const auto* h = reinterpret_cast<const std::uint8_t*>(hash.constData());
    return Uid{get(h), get(h + 4), get(h + 8)};
}

std::optional<QByteArray> toAaf(const File& file, QStringList* warnings, QString* error, const QString& folder) {
    return ToAaf(file, warnings, folder).run(error);
}

bool fromAaf(const aaf::File& file, Builder& out, QStringList* warnings, QString* error) {
    return FromAaf(file, out, warnings).run(error);
}

std::optional<aaf::ImportResult> importFile(const QString& path, const aaf::ImportOptions& options, QString* error) {
    File file;
    QString why;
    if (!file.open(path, &why)) {
        if (error) *error = QStringLiteral("%1: %2").arg(path, why);
        return std::nullopt;
    }
    QStringList warnings;
    const auto bytes = toAaf(file, &warnings, &why, QFileInfo(path).absolutePath());
    aaf::File aafFile;
    if (!bytes || !aafFile.openData(*bytes, path, &why)) {
        if (error) *error = QStringLiteral("%1: %2").arg(path, why);
        return std::nullopt;
    }
    try {
        aaf::ImportResult result = aaf::importMobs(aafFile, options);
        result.warnings = warnings + result.warnings;
        return result;
    } catch (const std::exception& e) {
        if (error) *error = QStringLiteral("%1: %2").arg(path, QString::fromUtf8(e.what()));
        return std::nullopt;
    }
}

aaf::ExportResult exportItems(const QList<model::BinItem>& items, const QString& path, const aaf::ExportOptions& options) {
    aaf::ExportResult result;
    QTemporaryDir dir;
    if (!dir.isValid()) {
        result.error = QStringLiteral("no temporary folder for the export");
        return result;
    }
    aaf::ExportOptions plain = options;
    plain.embed = {}; // OMF media data is not written
    const QString temp = dir.filePath(QStringLiteral("export.aaf"));
    aaf::ExportResult made = aaf::exportItems(items, temp, plain);
    if (!made.ok) return made;
    aaf::File file;
    if (!file.open(temp, &result.error)) return result;
    Builder out;
    result.warnings = made.warnings;
    if (!fromAaf(file, out, &result.warnings, &result.error)) return result;
    file.close();
    result.ok = out.save(path, &result.error);
    return result;
}

} // namespace lumenis::interop::omf
