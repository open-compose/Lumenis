// OMF Interchange 2.x objects (omf.h; docs/spec/omf.md).
#include "lumenis/interop/omf.h"

#include <QTimeZone>

namespace lumenis::interop::omf {

namespace {

const QString kObjClass = QStringLiteral("OMFI:OOBJ:ObjClass");

// Each class's parent, from the class descriptions of the OMF Interchange Specification 2.1's Appendix A ("Is-a-Kind-of").
const QHash<QString, QString>& parentClasses() {
    static const QHash<QString, QString> parents{
        {QStringLiteral("AIFC"), QStringLiteral("MDAT")}, {QStringLiteral("AIFD"), QStringLiteral("MDFL")},
        {QStringLiteral("ATTB"), QStringLiteral("OOBJ")}, {QStringLiteral("ATTR"), QStringLiteral("OOBJ")},
        {QStringLiteral("CLSD"), QStringLiteral("OOBJ")}, {QStringLiteral("CDCI"), QStringLiteral("DIDD")},
        {QStringLiteral("CPNT"), QStringLiteral("OOBJ")}, {QStringLiteral("CMOB"), QStringLiteral("MOBJ")},
        {QStringLiteral("CVAL"), QStringLiteral("SEGM")}, {QStringLiteral("CTLP"), QStringLiteral("OOBJ")},
        {QStringLiteral("DDEF"), QStringLiteral("OOBJ")}, {QStringLiteral("DIDD"), QStringLiteral("MDFL")},
        {QStringLiteral("DOSL"), QStringLiteral("LOCR")}, {QStringLiteral("ECCP"), QStringLiteral("SEGM")},
        {QStringLiteral("ERAT"), QStringLiteral("SEGM")}, {QStringLiteral("EDEF"), QStringLiteral("OOBJ")},
        {QStringLiteral("EFFE"), QStringLiteral("SEGM")}, {QStringLiteral("ESLT"), QStringLiteral("OOBJ")},
        {QStringLiteral("FILL"), QStringLiteral("SEGM")}, {QStringLiteral("HEAD"), QStringLiteral("OOBJ")},
        {QStringLiteral("IDNT"), QStringLiteral("OOBJ")}, {QStringLiteral("IDAT"), QStringLiteral("MDAT")},
        {QStringLiteral("JPEG"), QStringLiteral("IDAT")}, {QStringLiteral("LOCR"), QStringLiteral("OOBJ")},
        {QStringLiteral("MACL"), QStringLiteral("LOCR")}, {QStringLiteral("MMOB"), QStringLiteral("MOBJ")},
        {QStringLiteral("MDAT"), QStringLiteral("OOBJ")}, {QStringLiteral("MDES"), QStringLiteral("OOBJ")},
        {QStringLiteral("MDFL"), QStringLiteral("MDES")}, {QStringLiteral("MDFM"), QStringLiteral("MDES")},
        {QStringLiteral("MGRP"), QStringLiteral("SEGM")}, {QStringLiteral("MDTP"), QStringLiteral("MDES")},
        {QStringLiteral("MOBJ"), QStringLiteral("OOBJ")}, {QStringLiteral("MSLT"), QStringLiteral("OOBJ")},
        {QStringLiteral("NEST"), QStringLiteral("SEGM")}, {QStringLiteral("NETL"), QStringLiteral("LOCR")},
        {QStringLiteral("PDWN"), QStringLiteral("SEGM")}, {QStringLiteral("RGBA"), QStringLiteral("DIDD")},
        {QStringLiteral("SREF"), QStringLiteral("SEGM")}, {QStringLiteral("SEGM"), QStringLiteral("CPNT")},
        {QStringLiteral("SLCT"), QStringLiteral("SEGM")}, {QStringLiteral("SEQU"), QStringLiteral("SEGM")},
        {QStringLiteral("SCLP"), QStringLiteral("SEGM")}, {QStringLiteral("SMOB"), QStringLiteral("MOBJ")},
        {QStringLiteral("TXTL"), QStringLiteral("LOCR")}, {QStringLiteral("TIFF"), QStringLiteral("MDAT")},
        {QStringLiteral("TIFD"), QStringLiteral("MDFL")}, {QStringLiteral("TCCP"), QStringLiteral("SEGM")},
        {QStringLiteral("TRKD"), QStringLiteral("OOBJ")}, {QStringLiteral("TRAN"), QStringLiteral("CPNT")},
        {QStringLiteral("UNXL"), QStringLiteral("LOCR")}, {QStringLiteral("VVAL"), QStringLiteral("SEGM")},
        {QStringLiteral("WAVE"), QStringLiteral("MDAT")}, {QStringLiteral("WAVD"), QStringLiteral("MDFL")},
        {QStringLiteral("WINL"), QStringLiteral("LOCR")},
    };
    return parents;
}

QString classText(const QByteArray& data) {
    QByteArray text = data.left(4);
    if (const qsizetype nul = text.indexOf('\0'); nul >= 0) text.truncate(nul);
    return QString::fromLatin1(text);
}

} // namespace

bool File::open(const QString& path, QString* error) {
    if (!bento_.open(path, error)) return false;
    return load(error);
}

bool File::openData(const QByteArray& data, QString* error) {
    if (!bento_.openData(data, error)) return false;
    return load(error);
}

bool File::load(QString* error) {
    head_ = 0;
    parents_.clear();
    const std::uint32_t classId = bento_.nameId(kObjClass);
    if (!classId) {
        if (error) *error = QStringLiteral("the container holds no OMF objects");
        return false;
    }
    // The header: the TOC object where writers keep it, else the first object of class HEAD.
    auto classOfObject = [&](const bento::Object& o) {
        const bento::Property* p = o.property(classId);
        return p && !p->values.isEmpty() ? classText(p->values.first().data) : QString();
    };
    if (const bento::Object* toc = bento_.object(bento::kTocObject); toc && classOfObject(*toc) == QLatin1String("HEAD")) {
        head_ = toc->id;
    } else {
        for (const bento::Object& o : bento_.objects()) {
            if (classOfObject(o) == QLatin1String("HEAD")) {
                head_ = o.id;
                break;
            }
        }
    }
    if (!head_) {
        if (error) *error = QStringLiteral("the file has no OMF header");
        return false;
    }
    const QByteArray order = data(head_, QStringLiteral("OMFI:HEAD:ByteOrder"));
    big_ = !order.startsWith("II");
    major_ = 1;
    minor_ = 0;
    const QByteArray version = data(head_, QStringLiteral("OMFI:HEAD:Version"));
    if (version.size() >= 2) {
        major_ = static_cast<std::uint8_t>(version.at(0));
        minor_ = static_cast<std::uint8_t>(version.at(1));
    }
    // Classes the file adds (Class Dictionary Entries: the class and a reference to its parent's entry).
    const QList<std::uint32_t> entries = objects(head_, QStringLiteral("OMFI:HEAD:ClassDictionary"));
    for (const std::uint32_t e : entries) {
        const QString cls = classText(data(e, QStringLiteral("OMFI:CLSD:Class")));
        const std::uint32_t parent = object(e, QStringLiteral("OMFI:CLSD:ParentClass"));
        if (!cls.isEmpty() && parent) parents_.insert(cls, classText(data(parent, QStringLiteral("OMFI:CLSD:Class"))));
    }
    return true;
}

quint64 File::number(const QByteArray& bytes, qsizetype at, int size) const {
    quint64 v = 0;
    for (int i = 0; i < size; ++i) {
        const auto b = static_cast<quint64>(static_cast<std::uint8_t>(bytes.at(at + (big_ ? i : size - 1 - i))));
        v = (v << 8) | b;
    }
    return v;
}

QList<std::uint32_t> File::objectIds() const {
    QList<std::uint32_t> ids;
    const std::uint32_t classId = bento_.nameId(kObjClass);
    for (const bento::Object& o : bento_.objects()) {
        if (o.property(classId)) ids << o.id;
    }
    return ids;
}

QString File::classOf(std::uint32_t o) const {
    return classText(data(o, kObjClass));
}

bool File::isA(std::uint32_t o, const QString& cls) const {
    QString c = classOf(o);
    for (int guard = 0; !c.isEmpty() && guard < 32; ++guard) {
        if (c == cls) return true;
        const QString next = parents_.value(c, parentClasses().value(c));
        if (next == c) break;
        c = next;
    }
    return false;
}

QStringList File::propertyNames(std::uint32_t o) const {
    QStringList names;
    if (const bento::Object* obj = bento_.object(o)) {
        for (const bento::Property& p : obj->properties) {
            const QString n = bento_.name(p.id);
            if (!n.isEmpty()) names << n;
        }
    }
    return names;
}

std::optional<bento::Value> File::value(std::uint32_t o, const QString& property) const {
    const bento::Object* obj = bento_.object(o);
    const std::uint32_t pid = bento_.nameId(property);
    if (!obj || !pid) return std::nullopt;
    const bento::Property* p = obj->property(pid);
    if (!p || p->values.isEmpty()) return std::nullopt;
    return p->values.first();
}

QString File::typeOf(std::uint32_t o, const QString& property) const {
    const auto v = value(o, property);
    return v ? bento_.name(v->type) : QString();
}

qint64 File::integer(std::uint32_t o, const QString& property, qint64 fallback) const {
    const auto v = value(o, property);
    if (!v) return fallback;
    const int size = static_cast<int>(v->data.size());
    if (size != 1 && size != 2 && size != 4 && size != 8) return fallback;
    const quint64 raw = number(v->data, 0, size);
    const QString type = bento_.name(v->type);
    const bool isUnsigned = type.startsWith(QLatin1String("omfi:UInt")) || type == QLatin1String("omfi:Boolean");
    if (isUnsigned || size == 8) return static_cast<qint64>(raw);
    const quint64 sign = quint64{1} << (size * 8 - 1);
    return (raw & sign) ? static_cast<qint64>(raw) - static_cast<qint64>(sign << 1) : static_cast<qint64>(raw);
}

QString File::string(std::uint32_t o, const QString& property, const QString& fallback) const {
    const auto v = value(o, property);
    if (!v) return fallback;
    QByteArray text = v->data;
    if (const qsizetype nul = text.indexOf('\0'); nul >= 0) text.truncate(nul);
    // OMF strings are 8-bit: UTF-8 where they decode as it, else Latin-1.
    const QString utf8 = QString::fromUtf8(text);
    return utf8.contains(QChar::ReplacementCharacter) ? QString::fromLatin1(text) : utf8;
}

std::optional<Rational> File::rational(std::uint32_t o, const QString& property) const {
    const auto v = value(o, property);
    if (!v || v->data.size() < 8) return std::nullopt;
    const auto num = static_cast<std::int32_t>(number(v->data, 0, 4));
    const auto den = static_cast<std::int32_t>(number(v->data, 4, 4));
    if (den == 0) return std::nullopt;
    return Rational(num, den);
}

Uid File::uid(std::uint32_t o, const QString& property) const {
    const auto v = value(o, property);
    if (!v || v->data.size() < 12) return {};
    return Uid{static_cast<std::int32_t>(number(v->data, 0, 4)), static_cast<std::int32_t>(number(v->data, 4, 4)),
               static_cast<std::int32_t>(number(v->data, 8, 4))};
}

QDateTime File::timeStamp(std::uint32_t o, const QString& property) const {
    const auto v = value(o, property);
    if (!v || v->data.size() < 4) return {};
    const auto seconds = static_cast<qint64>(number(v->data, 0, 4));
    const bool gmt = v->data.size() >= 5 && v->data.at(4) != 0;
    return gmt ? QDateTime::fromSecsSinceEpoch(seconds, QTimeZone::utc()) : QDateTime::fromSecsSinceEpoch(seconds);
}

QByteArray File::data(std::uint32_t o, const QString& property) const {
    const auto v = value(o, property);
    return v ? v->data : QByteArray();
}

std::uint32_t File::object(std::uint32_t o, const QString& property) const {
    const auto v = value(o, property);
    if (!v || v->data.size() < 4) return 0;
    const auto key = static_cast<std::uint32_t>(number(v->data, 0, 4));
    return bento_.resolve(*v, key);
}

QList<std::uint32_t> File::objects(std::uint32_t o, const QString& property) const {
    QList<std::uint32_t> out;
    const auto v = value(o, property);
    if (!v || v->data.size() < 2) return out;
    const auto count = static_cast<qsizetype>(number(v->data, 0, 2));
    for (qsizetype i = 0; i < count && 2 + (i + 1) * 4 <= v->data.size(); ++i) {
        out << bento_.resolve(*v, static_cast<std::uint32_t>(number(v->data, 2 + i * 4, 4)));
    }
    return out;
}

QString File::dump() const {
    QString out;
    out += QStringLiteral("OMF %1.%2, %3\n").arg(major_).arg(minor_).arg(big_ ? QStringLiteral("MM") : QStringLiteral("II"));
    for (const std::uint32_t id : objectIds()) {
        out += QStringLiteral("%1 %2\n").arg(id, 0, 16).arg(classOf(id));
        for (const QString& name : propertyNames(id)) {
            if (name == kObjClass) continue;
            const QString type = typeOf(id, name);
            QString shown;
            if (type == QLatin1String("omfi:ObjRef")) {
                shown = QString::number(object(id, name), 16);
            } else if (type == QLatin1String("omfi:ObjRefArray")) {
                QStringList ids;
                for (const std::uint32_t r : objects(id, name)) ids << QString::number(r, 16);
                shown = QLatin1Char('[') + ids.join(QLatin1Char(' ')) + QLatin1Char(']');
            } else if (type == QLatin1String("omfi:String") || type == QLatin1String("omfi:UniqueName") || type == QLatin1String("omfi:ClassID")) {
                shown = QLatin1Char('"') + string(id, name) + QLatin1Char('"');
            } else if (type == QLatin1String("omfi:Rational")) {
                const auto r = rational(id, name);
                shown = r ? QStringLiteral("%1/%2").arg(r->num()).arg(r->den()) : QStringLiteral("?");
            } else if (type == QLatin1String("omfi:UID")) {
                const Uid u = uid(id, name);
                shown = QStringLiteral("%1-%2-%3").arg(u.prefix).arg(u.major).arg(u.minor);
            } else if (type == QLatin1String("omfi:TimeStamp")) {
                shown = timeStamp(id, name).toString(Qt::ISODate);
            } else if (Builder::sizeOf(type) > 0) {
                shown = QString::number(integer(id, name));
            } else {
                shown = QStringLiteral("%1 bytes").arg(data(id, name).size());
            }
            out += QStringLiteral("  %1 (%2) %3\n").arg(name, type, shown);
        }
    }
    return out;
}

// --- Builder ---

namespace {

void putNumber(QByteArray& out, quint64 v, int size) {
    for (int i = size - 1; i >= 0; --i) out.append(static_cast<char>((v >> (8 * i)) & 0xFF));
}

} // namespace

int Builder::sizeOf(const QString& type) {
    static const QHash<QString, int> sizes{
        {QStringLiteral("omfi:Boolean"), 1},       {QStringLiteral("omfi:Int8"), 1},         {QStringLiteral("omfi:UInt8"), 1},
        {QStringLiteral("omfi:Char"), 1},          {QStringLiteral("omfi:Int16"), 2},        {QStringLiteral("omfi:UInt16"), 2},
        {QStringLiteral("omfi:EdgeType"), 2},      {QStringLiteral("omfi:FilmType"), 2},     {QStringLiteral("omfi:LayoutType"), 2},
        {QStringLiteral("omfi:ColorSitingType"), 2}, {QStringLiteral("omfi:AttrKind"), 2},  {QStringLiteral("omfi:EditHintType"), 2},
        {QStringLiteral("omfi:InterpKind"), 2},    {QStringLiteral("omfi:TapeCaseType"), 2}, {QStringLiteral("omfi:TapeFormatType"), 2},
        {QStringLiteral("omfi:VideoSignalType"), 2}, {QStringLiteral("omfi:Int32"), 4},     {QStringLiteral("omfi:UInt32"), 4},
        {QStringLiteral("omfi:Position32"), 4},    {QStringLiteral("omfi:Length32"), 4},     {QStringLiteral("omfi:ArgIDType"), 4},
        {QStringLiteral("omfi:FadeType"), 4},      {QStringLiteral("omfi:JPEGTableIDType"), 4}, {QStringLiteral("omfi:Position64"), 8},
        {QStringLiteral("omfi:Length64"), 8},
    };
    return sizes.value(type, 0);
}

Builder::Builder() {
    const std::uint32_t h = head();
    bento_.add(h, bento_.propertyId(kObjClass), bento_.typeId(QStringLiteral("omfi:ClassID")), QByteArrayLiteral("HEAD"));
    bento_.add(h, bento_.propertyId(QStringLiteral("OMFI:HEAD:ByteOrder")), bento_.typeId(QStringLiteral("omfi:Int16")), QByteArrayLiteral("MM"));
    QByteArray version;
    version.append(char{2});
    version.append(char{0});
    bento_.add(h, bento_.propertyId(QStringLiteral("OMFI:HEAD:Version")), bento_.typeId(QStringLiteral("omfi:VersionType")), version);
}

std::uint32_t Builder::create(const QString& cls) {
    const std::uint32_t id = bento_.newObject();
    bento_.add(id, bento_.propertyId(kObjClass), bento_.typeId(QStringLiteral("omfi:ClassID")), cls.toLatin1().leftJustified(4, '\0', true));
    return id;
}

void Builder::setString(std::uint32_t o, const QString& property, const QString& text, const QString& type) {
    QByteArray bytes = text.toUtf8();
    bytes.append('\0');
    bento_.add(o, bento_.propertyId(property), bento_.typeId(type), bytes);
}

void Builder::setInteger(std::uint32_t o, const QString& property, const QString& type, qint64 value) {
    QByteArray bytes;
    putNumber(bytes, static_cast<quint64>(value), std::max(1, sizeOf(type)));
    bento_.add(o, bento_.propertyId(property), bento_.typeId(type), bytes);
}

void Builder::setRational(std::uint32_t o, const QString& property, const Rational& value) {
    QByteArray bytes;
    putNumber(bytes, static_cast<quint64>(static_cast<std::int32_t>(value.num())), 4);
    putNumber(bytes, static_cast<quint64>(static_cast<std::int32_t>(value.den())), 4);
    bento_.add(o, bento_.propertyId(property), bento_.typeId(QStringLiteral("omfi:Rational")), bytes);
}

void Builder::setUid(std::uint32_t o, const QString& property, const Uid& value) {
    QByteArray bytes;
    putNumber(bytes, static_cast<std::uint32_t>(value.prefix), 4);
    putNumber(bytes, static_cast<std::uint32_t>(value.major), 4);
    putNumber(bytes, static_cast<std::uint32_t>(value.minor), 4);
    bento_.add(o, bento_.propertyId(property), bento_.typeId(QStringLiteral("omfi:UID")), bytes);
}

void Builder::setTimeStamp(std::uint32_t o, const QString& property, const QDateTime& when) {
    QByteArray bytes;
    putNumber(bytes, static_cast<quint64>(std::max<qint64>(0, when.toSecsSinceEpoch())), 4);
    bytes.append(char{1}); // GMT
    bento_.add(o, bento_.propertyId(property), bento_.typeId(QStringLiteral("omfi:TimeStamp")), bytes);
}

void Builder::setData(std::uint32_t o, const QString& property, const QString& type, const QByteArray& data) {
    bento_.add(o, bento_.propertyId(property), bento_.typeId(type), data);
}

void Builder::setObject(std::uint32_t o, const QString& property, std::uint32_t child) {
    QByteArray bytes;
    putNumber(bytes, child, 4);
    bento_.add(o, bento_.propertyId(property), bento_.typeId(QStringLiteral("omfi:ObjRef")), bytes, {child});
}

void Builder::setObjects(std::uint32_t o, const QString& property, const QList<std::uint32_t>& children) {
    QByteArray bytes;
    putNumber(bytes, static_cast<quint64>(children.size()), 2);
    for (const std::uint32_t c : children) putNumber(bytes, c, 4);
    bento_.add(o, bento_.propertyId(property), bento_.typeId(QStringLiteral("omfi:ObjRefArray")), bytes, children);
}

} // namespace lumenis::interop::omf
