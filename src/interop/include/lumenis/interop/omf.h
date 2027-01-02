#pragma once

#include "lumenis/core/rational.h"
#include "lumenis/interop/bento.h"

#include <QByteArray>
#include <QDateTime>
#include <QHash>
#include <QList>
#include <QString>
#include <QStringList>

#include <cstdint>
#include <optional>

// OMF Interchange 2.x objects (ROADMAP 16.9; docs/spec/omf.md; OMF Interchange Specification 2.1, 1997): an OMF file
// is a Bento container (bento.h) whose objects each have a 4-character class (OMFI:OOBJ:ObjClass) and properties named
// "OMFI:<class>:<name>" with values of types named "omfi:<type>" (spec Appendix A and B). References between objects
// (omfi:ObjRef, omfi:ObjRefArray) are 4-byte keys turned into objects by each value's reference list. The values'
// numbers are in the header's ByteOrder ('MM' big-endian, 'II' little-endian).
namespace lumenis::interop::omf {

// A Mob ID (omfi:UID): a registered prefix and two numbers the application chooses (spec Appendix B).
struct Uid {
    std::int32_t prefix = 0;
    std::int32_t major = 0;
    std::int32_t minor = 0;
    bool isNull() const { return prefix == 0 && major == 0 && minor == 0; }
    bool operator==(const Uid& o) const = default;
};

// An OMF file read.
class File {
public:
    bool open(const QString& path, QString* error = nullptr);
    bool openData(const QByteArray& data, QString* error = nullptr);

    // The header object (class HEAD), its ByteOrder, and its Version's major and minor numbers (1.0 files have
    // none: 1, 0).
    std::uint32_t head() const { return head_; }
    bool bigEndian() const { return big_; }
    int majorVersion() const { return major_; }
    int minorVersion() const { return minor_; }

    QList<std::uint32_t> objectIds() const;
    // The object's class ("CMOB"), and whether it is `cls` or a class derived from it (the specification's class
    // hierarchy, Appendix F, and the file's Class Dictionary for classes it adds).
    QString classOf(std::uint32_t object) const;
    bool isA(std::uint32_t object, const QString& cls) const;
    // The names of the object's properties, in the file's order.
    QStringList propertyNames(std::uint32_t object) const;
    bool has(std::uint32_t object, const QString& property) const { return value(object, property).has_value(); }
    // A property's first value (a property may hold values of more than one type), and its type's name.
    std::optional<bento::Value> value(std::uint32_t object, const QString& property) const;
    QString typeOf(std::uint32_t object, const QString& property) const;

    // Values by type. Numbers of any size the type stores, unsigned for the UInt types, `fallback` when absent.
    qint64 integer(std::uint32_t object, const QString& property, qint64 fallback = 0) const;
    QString string(std::uint32_t object, const QString& property, const QString& fallback = {}) const;
    std::optional<Rational> rational(std::uint32_t object, const QString& property) const;
    Uid uid(std::uint32_t object, const QString& property) const;
    // omfi:TimeStamp: seconds since 1970 and whether they are GMT; invalid when absent.
    QDateTime timeStamp(std::uint32_t object, const QString& property) const;
    QByteArray data(std::uint32_t object, const QString& property) const;
    // The object an omfi:ObjRef names (0 when none), and the objects of an omfi:ObjRefArray.
    std::uint32_t object(std::uint32_t object, const QString& property) const;
    QList<std::uint32_t> objects(std::uint32_t object, const QString& property) const;

    // A text listing of every object and property (--dump-omf).
    QString dump() const;

    const bento::Container& container() const { return bento_; }

private:
    bool load(QString* error);
    quint64 number(const QByteArray& data, qsizetype at, int size) const;
    bento::Container bento_;
    std::uint32_t head_ = 0;
    bool big_ = true;
    int major_ = 1;
    int minor_ = 0;
    QHash<QString, QString> parents_; // classes the file's Class Dictionary adds, with their parents
};

// Builds an OMF 2.0 file: the header is Bento's TOC object, of class HEAD with ByteOrder 'MM' and Version 2.0.
class Builder {
public:
    Builder();
    std::uint32_t head() const { return bento::kTocObject; }
    // A new object of the class.
    std::uint32_t create(const QString& cls);
    void setString(std::uint32_t object, const QString& property, const QString& text, const QString& type = QStringLiteral("omfi:String"));
    // A number stored in the type's size (omfi:Int32, omfi:UInt16, omfi:Boolean, omfi:Length32 ...).
    void setInteger(std::uint32_t object, const QString& property, const QString& type, qint64 value);
    void setRational(std::uint32_t object, const QString& property, const Rational& value);
    void setUid(std::uint32_t object, const QString& property, const Uid& value);
    void setTimeStamp(std::uint32_t object, const QString& property, const QDateTime& when);
    void setData(std::uint32_t object, const QString& property, const QString& type, const QByteArray& data);
    void setObject(std::uint32_t object, const QString& property, std::uint32_t child);
    void setObjects(std::uint32_t object, const QString& property, const QList<std::uint32_t>& children);

    QByteArray toBytes() const { return bento_.toBytes(); }
    bool save(const QString& path, QString* error = nullptr) const { return bento_.save(path, error); }

    // The size a type's numbers are stored in (1, 2, 4 or 8; 0 for types that are not numbers).
    static int sizeOf(const QString& type);

private:
    bento::Writer bento_;
};

} // namespace lumenis::interop::omf
