#pragma once

#include <QByteArray>
#include <QHash>
#include <QList>
#include <QString>

#include <cstdint>

// The Bento container (ROADMAP 16.9; docs/spec/omf.md "The container"): the file format OMF Interchange files are
// stored in (OMF Interchange Specification 2.1 p.2, "OMF uses the Bento software to define and access the container
// format"). A Bento file is a set of objects, each with properties, each with values of named types; the values' bytes
// lie anywhere in the file, and a table of contents (TOC) near the end, found through a 24-byte label that ends the
// file, says where. Apple's Bento Specification 1.0d5 could not be reached (2027-01-02); the layout here is as
// Deck2OMF's documentation of it names it (a 2004 GPLv2 tool, read for the format's facts only, no code taken) and
// as the OMF specification describes its use.
namespace lumenis::interop::bento {

// Reserved object IDs below kFirstUserId: the TOC's own object and its properties, and the standard types and
// properties, with the numbers Bento 1.0d5 gives them.
constexpr std::uint32_t kTocObject = 1;           // the TOC object (OMF files also keep the OMF header's properties on it)
constexpr std::uint32_t kTocSeed = 2;             // the next free object ID
constexpr std::uint32_t kTocMinSeed = 3;          // the first user object ID
constexpr std::uint32_t kTocToc = 4;              // the TOC's place: (offset, length)
constexpr std::uint32_t kTocContainer = 5;        // the whole container: (0, length)
constexpr std::uint32_t kTocDeleted = 6;          // bytes deleted
constexpr std::uint32_t kTocType = 19;            // the type of the TOC object's values
constexpr std::uint32_t k7BitAscii = 21;          // a name's text
constexpr std::uint32_t k8BitAscii = 22;
constexpr std::uint32_t kGlobalTypeName = 23;     // an object naming a type ("omfi:String")
constexpr std::uint32_t kGlobalPropertyName = 24; // an object naming a property ("OMFI:MOBJ:Name")
constexpr std::uint32_t kReferencedObjects = 31;  // a reference list's property
constexpr std::uint32_t kReferenceData = 32;      // its type: pairs of a 4-byte key and the object ID it stands for
constexpr std::uint32_t kFirstUserId = 0x10000;

// One value of a property: its type's ID and its bytes (put together from all its pieces), and the object holding
// the list that turns the references in its bytes into object IDs (0 for none).
struct Value {
    std::uint32_t type = 0;
    QByteArray data;
    std::uint32_t references = 0;
};

struct Property {
    std::uint32_t id = 0;
    QList<Value> values;
};

struct Object {
    std::uint32_t id = 0;
    QList<Property> properties;
    const Property* property(std::uint32_t id) const;
};

// A Bento container read from a file or bytes.
class Container {
public:
    bool open(const QString& path, QString* error = nullptr);
    bool openData(const QByteArray& data, QString* error = nullptr);

    // The byte order of the label and the TOC (Bento's own numbers; an OMF file's values follow its header's
    // ByteOrder instead).
    bool bigEndian() const { return bigEndian_; }
    const QList<Object>& objects() const { return objects_; }
    const Object* object(std::uint32_t id) const;
    // The name an object of kGlobalTypeName or kGlobalPropertyName gives its ID, and back (0 when none).
    QString name(std::uint32_t id) const { return names_.value(id); }
    std::uint32_t nameId(const QString& name) const { return ids_.value(name); }
    // The object a 4-byte reference key in `value` stands for: through the value's reference list, else the key
    // itself (writers that number references by their objects).
    std::uint32_t resolve(const Value& value, std::uint32_t key) const;

    // Whether `data` ends with a Bento label.
    static bool isBento(const QByteArray& tail);

private:
    bool parse(QString* error);
    QByteArray bytes_;
    bool bigEndian_ = true;
    QList<Object> objects_;
    QHash<std::uint32_t, qsizetype> index_;
    QHash<std::uint32_t, QString> names_;
    QHash<QString, std::uint32_t> ids_;
    QHash<std::uint32_t, QHash<std::uint32_t, std::uint32_t>> refLists_;
};

// Writes a Bento container: the values' bytes first, then the TOC in 1 KB blocks, then the label, all big-endian.
class Writer {
public:
    Writer();
    // The ID of a global type or property name, made the first time it is asked for.
    std::uint32_t typeId(const QString& name) { return nameId(name, kGlobalTypeName); }
    std::uint32_t propertyId(const QString& name) { return nameId(name, kGlobalPropertyName); }
    // A new object (kTocObject is there already, for properties the caller keeps on it).
    std::uint32_t newObject();
    // Adds a value to an object's property. `references` are the objects the value's 4-byte keys stand for, in
    // the order they occur; the keys written are the objects' own IDs, with a reference list saying so.
    void add(std::uint32_t object, std::uint32_t property, std::uint32_t type, const QByteArray& data,
             const QList<std::uint32_t>& references = {});

    QByteArray toBytes() const;
    bool save(const QString& path, QString* error = nullptr) const;

private:
    struct Piece {
        std::uint32_t type = 0;
        QByteArray data;
        QList<std::uint32_t> references;
    };
    struct Prop {
        std::uint32_t id = 0;
        QList<Piece> values;
    };
    struct Obj {
        std::uint32_t id = 0;
        QList<Prop> properties;
    };
    std::uint32_t nameId(const QString& name, std::uint32_t kind);
    Obj* find(std::uint32_t id);
    QList<Obj> objects_;
    QHash<std::uint32_t, qsizetype> index_;
    QHash<QString, std::uint32_t> names_;
    std::uint32_t next_ = kFirstUserId;
};

} // namespace lumenis::interop::bento
