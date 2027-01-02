// The Bento container (bento.h; docs/spec/omf.md "The container").
//
// The label, the last 24 bytes: the magic bytes A4 43 4D A5 48 64 72 D7, flags (2), the TOC's block size in KB (2),
// the major and minor version (2 each), the TOC's offset and size (4 each), in the file's byte order (little-endian
// files keep the magic bytes as they are, or reversed; parse() tells the order by where the TOC lies). The TOC is a run of entries, each a code byte and its fields:
//   1 new object: object, property and type IDs    2 new property: property and type IDs   3 new type: type ID
//   4 generation (4)                                5 value at a 32-bit offset: offset, length
//   6 a piece of a value at: offset, length         7 value at a 64-bit offset: offset (8), length (4)
//   8 a piece of a value at a 64-bit offset         9-13 a value of 0-4 bytes in the next 4
//   14 a 4-byte piece of a value                    15 the value's reference list: object ID
// A value in pieces is written as "piece" entries (6, 8, 14) and a plain last one (5, 7, 9-13), as the OMF files of
// other applications show.
//   24 end of this block: the TOC goes on at the next block       255 nothing (filler)
// An entry never crosses a block's end.
#include "lumenis/interop/bento.h"

#include <QFile>
#include <QSaveFile>

#include <algorithm>

namespace lumenis::interop::bento {

namespace {

constexpr std::uint8_t kMagic[8] = {0xA4, 0x43, 0x4D, 0xA5, 0x48, 0x64, 0x72, 0xD7};
constexpr int kLabelSize = 24;
constexpr int kBlock = 1024;

enum Code : std::uint8_t {
    NewObject = 1,
    NewProperty = 2,
    NewType = 3,
    ExplicitGen = 4,
    Offset4Len4 = 5,
    ContdOffset4Len4 = 6,
    Offset8Len4 = 7,
    ContdOffset8Len4 = 8,
    Immediate0 = 9,
    Immediate4 = 13,
    ContImmediate4 = 14,
    ReferenceListId = 15,
    EndOfBuffer = 24,
    Nop = 255,
};

quint64 readUInt(const char* p, int size, bool big) {
    quint64 v = 0;
    for (int i = 0; i < size; ++i) {
        const auto b = static_cast<quint64>(static_cast<std::uint8_t>(p[big ? i : size - 1 - i]));
        v = (v << 8) | b;
    }
    return v;
}

void putUInt(QByteArray& out, quint64 v, int size) {
    for (int i = size - 1; i >= 0; --i) out.append(static_cast<char>((v >> (8 * i)) & 0xFF));
}

} // namespace

const Property* Object::property(std::uint32_t pid) const {
    for (const Property& p : properties) {
        if (p.id == pid) return &p;
    }
    return nullptr;
}

bool Container::isBento(const QByteArray& tail) {
    if (tail.size() < kLabelSize) return false;
    const char* label = tail.constData() + tail.size() - kLabelSize;
    bool big = true;
    bool little = true;
    for (int i = 0; i < 8; ++i) {
        big = big && static_cast<std::uint8_t>(label[i]) == kMagic[i];
        little = little && static_cast<std::uint8_t>(label[i]) == kMagic[7 - i];
    }
    return big || little;
}

bool Container::open(const QString& path, QString* error) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        if (error) *error = QStringLiteral("%1 cannot be read: %2").arg(path, f.errorString());
        return false;
    }
    return openData(f.readAll(), error);
}

bool Container::openData(const QByteArray& data, QString* error) {
    bytes_ = data;
    objects_.clear();
    index_.clear();
    names_.clear();
    ids_.clear();
    refLists_.clear();
    const bool ok = parse(error);
    bytes_.clear(); // the values hold their own bytes
    return ok;
}

const Object* Container::object(std::uint32_t id) const {
    const auto it = index_.constFind(id);
    return it == index_.constEnd() ? nullptr : &objects_.at(*it);
}

std::uint32_t Container::resolve(const Value& value, std::uint32_t key) const {
    if (value.references) {
        const auto list = refLists_.constFind(value.references);
        if (list != refLists_.constEnd()) {
            if (const auto it = list->constFind(key); it != list->constEnd()) return *it;
        }
    }
    return key;
}

bool Container::parse(QString* error) {
    auto fail = [&](const QString& why) {
        if (error) *error = why;
        return false;
    };
    if (!isBento(bytes_)) return fail(QStringLiteral("not a Bento container (no label at the end)"));
    const qsizetype size = bytes_.size();
    const char* label = bytes_.constData() + size - kLabelSize;
    // The byte order: files keep the magic bytes in one order and their numbers in their own (Pro Tools-era
    // little-endian files have A4 43 4D A5 ... with little-endian fields), so the order is the one in which the TOC
    // lies in the file, ending right before the label first; a reversed magic says little-endian outright.
    if (static_cast<std::uint8_t>(label[0]) != kMagic[0]) {
        bigEndian_ = false;
    } else {
        auto fits = [&](bool big, bool exact) {
            const auto offset = static_cast<qsizetype>(readUInt(label + 16, 4, big));
            const auto length = static_cast<qsizetype>(readUInt(label + 20, 4, big));
            if (offset < 0 || length < 0 || offset > size - kLabelSize || length > size - kLabelSize - offset) return false;
            return !exact || offset + length == size - kLabelSize;
        };
        bigEndian_ = fits(true, true) || (!fits(false, true) && (fits(true, false) || !fits(false, false)));
    }
    const auto blockKb = static_cast<qsizetype>(readUInt(label + 10, 2, bigEndian_));
    const auto tocOffset = static_cast<qsizetype>(readUInt(label + 16, 4, bigEndian_));
    const auto tocSize = static_cast<qsizetype>(readUInt(label + 20, 4, bigEndian_));
    const qsizetype block = std::max<qsizetype>(1, blockKb) * kBlock;
    if (tocOffset < 0 || tocSize < 0 || tocOffset > size - kLabelSize || tocSize > size - kLabelSize - tocOffset) {
        return fail(QStringLiteral("the table of contents lies outside the file"));
    }
    const char* toc = bytes_.constData() + tocOffset;
    std::uint32_t object = 0;
    std::uint32_t property = 0;
    std::uint32_t type = 0;
    Value* current = nullptr; // the value the entries now describe
    // `current` takes the next value entry too: it was started by its reference list and has no bytes yet, or its
    // last piece was a "continued" one (6, 8, 14: more of the value follows, the last piece a plain 5, 7 or 9-13).
    bool awaiting = false;
    auto u32 = [&](qsizetype at) { return static_cast<std::uint32_t>(readUInt(toc + at, 4, bigEndian_)); };
    auto valueFor = [&]() -> Value* {
        if (!object) return nullptr;
        auto it = index_.find(object);
        if (it == index_.end()) {
            objects_.append(Object{object, {}});
            it = index_.insert(object, objects_.size() - 1);
        }
        Object& o = objects_[*it];
        auto p = std::find_if(o.properties.begin(), o.properties.end(), [&](const Property& x) { return x.id == property; });
        if (p == o.properties.end()) {
            o.properties.append(Property{property, {}});
            p = o.properties.end() - 1;
        }
        p->values.append(Value{type, {}, 0});
        return &p->values.last();
    };
    auto slice = [&](quint64 offset, quint64 length, QByteArray* out) {
        if (offset > static_cast<quint64>(size) || length > static_cast<quint64>(size) - offset) return false;
        out->append(bytes_.constData() + offset, static_cast<qsizetype>(length));
        return true;
    };
    qsizetype at = 0;
    while (at < tocSize) {
        const auto code = static_cast<std::uint8_t>(toc[at]);
        auto need = [&](qsizetype n) { return at + 1 + n <= tocSize; };
        switch (code) {
        case NewObject:
            if (!need(12)) return fail(QStringLiteral("the table of contents ends inside an entry"));
            object = u32(at + 1);
            property = u32(at + 5);
            type = u32(at + 9);
            at += 13;
            awaiting = false;
            continue;
        case NewProperty:
            if (!need(8)) return fail(QStringLiteral("the table of contents ends inside an entry"));
            property = u32(at + 1);
            type = u32(at + 5);
            at += 9;
            awaiting = false;
            continue;
        case NewType:
            if (!need(4)) return fail(QStringLiteral("the table of contents ends inside an entry"));
            type = u32(at + 1);
            at += 5;
            awaiting = false;
            continue;
        case ExplicitGen:
            at += 5;
            continue;
        case ReferenceListId: {
            if (!need(4)) return fail(QStringLiteral("the table of contents ends inside an entry"));
            current = valueFor();
            awaiting = true;
            if (current) current->references = u32(at + 1);
            at += 5;
            continue;
        }
        case Offset4Len4:
        case ContdOffset4Len4:
        case Offset8Len4:
        case ContdOffset8Len4: {
            const bool wide = code == Offset8Len4 || code == ContdOffset8Len4;
            if (!need(wide ? 12 : 8)) return fail(QStringLiteral("the table of contents ends inside an entry"));
            const quint64 offset = readUInt(toc + at + 1, wide ? 8 : 4, bigEndian_);
            const quint64 length = readUInt(toc + at + (wide ? 9 : 5), 4, bigEndian_);
            const bool continued = code == ContdOffset4Len4 || code == ContdOffset8Len4;
            if (!awaiting || !current) current = valueFor();
            awaiting = continued;
            if (current && !slice(offset, length, &current->data)) {
                return fail(QStringLiteral("a value lies outside the file (object %1)").arg(object));
            }
            at += wide ? 13 : 9;
            continue;
        }
        case ContImmediate4:
            if (!need(4)) return fail(QStringLiteral("the table of contents ends inside an entry"));
            if (!awaiting || !current) current = valueFor();
            awaiting = true;
            if (current) current->data.append(toc + at + 1, 4);
            at += 5;
            continue;
        case EndOfBuffer:
            at = (at / block + 1) * block;
            continue;
        case Nop:
            ++at;
            continue;
        default:
            if (code >= Immediate0 && code <= Immediate4) {
                if (!need(4)) return fail(QStringLiteral("the table of contents ends inside an entry"));
                if (!awaiting || !current) current = valueFor();
                awaiting = false;
                if (current) current->data.append(toc + at + 1, code - Immediate0);
                at += 5;
                continue;
            }
            return fail(QStringLiteral("the table of contents holds an unknown entry (%1)").arg(code));
        }
    }
    // Names, and reference lists.
    for (const Object& o : std::as_const(objects_)) {
        for (const Property& p : o.properties) {
            for (const Value& v : p.values) {
                if ((p.id == kGlobalTypeName || p.id == kGlobalPropertyName) && (v.type == k7BitAscii || v.type == k8BitAscii)) {
                    QByteArray text = v.data;
                    if (const qsizetype nul = text.indexOf('\0'); nul >= 0) text.truncate(nul);
                    const QString name = QString::fromLatin1(text);
                    names_.insert(o.id, name);
                    ids_.insert(name, o.id);
                } else if (p.id == kReferencedObjects && v.type == kReferenceData) {
                    auto& list = refLists_[o.id];
                    for (qsizetype i = 0; i + 8 <= v.data.size(); i += 8) {
                        list.insert(static_cast<std::uint32_t>(readUInt(v.data.constData() + i, 4, bigEndian_)),
                                    static_cast<std::uint32_t>(readUInt(v.data.constData() + i + 4, 4, bigEndian_)));
                    }
                }
            }
        }
    }
    return true;
}

Writer::Writer() {
    objects_.append(Obj{kTocObject, {}});
    index_.insert(kTocObject, 0);
}

Writer::Obj* Writer::find(std::uint32_t id) {
    const auto it = index_.constFind(id);
    return it == index_.constEnd() ? nullptr : &objects_[*it];
}

std::uint32_t Writer::nameId(const QString& name, std::uint32_t kind) {
    if (const auto it = names_.constFind(name); it != names_.constEnd()) return *it;
    const std::uint32_t id = newObject();
    names_.insert(name, id);
    QByteArray text = name.toLatin1();
    text.append('\0');
    add(id, kind, k7BitAscii, text);
    return id;
}

std::uint32_t Writer::newObject() {
    const std::uint32_t id = next_++;
    objects_.append(Obj{id, {}});
    index_.insert(id, objects_.size() - 1);
    return id;
}

void Writer::add(std::uint32_t object, std::uint32_t property, std::uint32_t type, const QByteArray& data,
                 const QList<std::uint32_t>& references) {
    Obj* o = find(object);
    if (!o) return;
    auto p = std::find_if(o->properties.begin(), o->properties.end(), [&](const Prop& x) { return x.id == property; });
    if (p == o->properties.end()) {
        o->properties.append(Prop{property, {}});
        p = o->properties.end() - 1;
    }
    p->values.append(Piece{type, data, references});
}

QByteArray Writer::toBytes() const {
    // The values' bytes (those over 4 bytes), each value's place kept by object, property and value index; then
    // the reference lists as objects of their own.
    QList<Obj> objects = objects_;
    std::uint32_t next = next_;
    QHash<const void*, std::uint32_t> listOf; // a piece's reference list object
    QList<Obj> lists;
    for (Obj& o : objects) {
        for (Prop& p : o.properties) {
            for (Piece& v : p.values) {
                if (v.references.isEmpty()) continue;
                QByteArray pairs;
                for (const std::uint32_t r : std::as_const(v.references)) {
                    putUInt(pairs, r, 4);
                    putUInt(pairs, r, 4);
                }
                const std::uint32_t id = next++;
                lists.append(Obj{id, {Prop{kReferencedObjects, {Piece{kReferenceData, pairs, {}}}}}});
                listOf.insert(&v, id);
            }
        }
    }
    QByteArray out;
    QHash<const void*, quint64> placeOf;
    auto placeValues = [&](QList<Obj>& list) {
        for (Obj& o : list) {
            for (Prop& p : o.properties) {
                for (Piece& v : p.values) {
                    if (v.data.size() <= 4) continue;
                    placeOf.insert(&v, static_cast<quint64>(out.size()));
                    out.append(v.data);
                }
            }
        }
    };
    placeValues(objects);
    placeValues(lists);
    while (out.size() % 4) out.append('\0');

    const auto tocOffset = static_cast<quint64>(out.size());
    QByteArray toc;
    auto entry = [&](const QByteArray& e) {
        // An entry never crosses a block's end: the block is closed and filled first.
        if ((toc.size() % kBlock) + e.size() + 1 > kBlock) {
            toc.append(static_cast<char>(EndOfBuffer));
            while (toc.size() % kBlock) toc.append(static_cast<char>(EndOfBuffer));
        }
        toc.append(e);
    };
    auto writeObject = [&](const Obj& o, bool isToc) {
        bool firstProperty = true;
        if (isToc) {
            // The seeds come first, as Bento writes them.
            QByteArray seed;
            putUInt(seed, next, 4);
            QByteArray minSeed;
            putUInt(minSeed, kFirstUserId, 4);
            QByteArray head;
            head.append(static_cast<char>(NewObject));
            putUInt(head, o.id, 4);
            putUInt(head, kTocSeed, 4);
            putUInt(head, kTocType, 4);
            head.append(static_cast<char>(Immediate4));
            head.append(seed);
            entry(head);
            QByteArray more;
            more.append(static_cast<char>(NewProperty));
            putUInt(more, kTocMinSeed, 4);
            putUInt(more, kTocType, 4);
            more.append(static_cast<char>(Immediate4));
            more.append(minSeed);
            entry(more);
            QByteArray deleted;
            deleted.append(static_cast<char>(NewProperty));
            putUInt(deleted, kTocDeleted, 4);
            putUInt(deleted, kTocType, 4);
            deleted.append(static_cast<char>(Immediate4));
            deleted.append(QByteArray(4, '\0'));
            entry(deleted);
            firstProperty = false;
        }
        for (const Prop& p : o.properties) {
            bool firstValue = true;
            for (const Piece& v : p.values) {
                QByteArray head;
                if (firstProperty) {
                    head.append(static_cast<char>(NewObject));
                    putUInt(head, o.id, 4);
                    putUInt(head, p.id, 4);
                    putUInt(head, v.type, 4);
                    firstProperty = false;
                    firstValue = false;
                } else if (firstValue) {
                    head.append(static_cast<char>(NewProperty));
                    putUInt(head, p.id, 4);
                    putUInt(head, v.type, 4);
                    firstValue = false;
                } else {
                    head.append(static_cast<char>(NewType));
                    putUInt(head, v.type, 4);
                }
                entry(head);
                const auto list = listOf.value(&v, 0);
                if (list) {
                    QByteArray r;
                    r.append(static_cast<char>(ReferenceListId));
                    putUInt(r, list, 4);
                    entry(r);
                }
                QByteArray d;
                if (v.data.size() <= 4) {
                    d.append(static_cast<char>(Immediate0 + v.data.size()));
                    d.append(v.data);
                    d.append(QByteArray(4 - v.data.size(), '\0'));
                } else {
                    const quint64 offset = placeOf.value(&v);
                    if (offset > 0xFFFFFFFFu) {
                        d.append(static_cast<char>(Offset8Len4));
                        putUInt(d, offset, 8);
                    } else {
                        d.append(static_cast<char>(Offset4Len4));
                        putUInt(d, offset, 4);
                    }
                    putUInt(d, static_cast<quint64>(v.data.size()), 4);
                }
                entry(d);
            }
        }
    };
    for (qsizetype i = 0; i < objects.size(); ++i) writeObject(objects.at(i), objects.at(i).id == kTocObject);
    for (const Obj& o : std::as_const(lists)) writeObject(o, false);
    toc.append(static_cast<char>(EndOfBuffer));
    while (toc.size() % kBlock) toc.append(static_cast<char>(EndOfBuffer));
    out.append(toc);

    QByteArray label(reinterpret_cast<const char*>(kMagic), 8);
    putUInt(label, 0, 2); // flags
    putUInt(label, 1, 2); // block size: 1 KB
    putUInt(label, 1, 2); // major version
    putUInt(label, 0, 2); // minor version
    putUInt(label, tocOffset, 4);
    putUInt(label, static_cast<quint64>(toc.size()), 4);
    out.append(label);
    return out;
}

bool Writer::save(const QString& path, QString* error) const {
    QSaveFile f(path);
    if (!f.open(QIODevice::WriteOnly) || f.write(toBytes()) < 0 || !f.commit()) {
        if (error) *error = QStringLiteral("%1 cannot be written: %2").arg(path, f.errorString());
        return false;
    }
    return true;
}

} // namespace lumenis::interop::bento
