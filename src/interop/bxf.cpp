// BXF schedules (lumenis/interop/bxf.h). Element and attribute names are the ST 2021 2023 schemas' (bxfschema.xsd,
// schedule.xsd, scheduledevent.xsd, eventdata.xsd, primaryevent.xsd, nonprimaryevent.xsd, contentmetadata.xsd,
// bxfcontentid.xsd, bxftypes.xsd).
#include "lumenis/interop/bxf.h"

#include "lumenis/core/timecode.h"
#include "lumenis/model/sequence.h"

#include <QDateTime>
#include <QFile>
#include <QJsonObject>

#include <algorithm>
#include <QObject>
#include <QSaveFile>
#include <QRegularExpression>
#include <QUuid>
#include <QXmlStreamReader>
#include <QXmlStreamWriter>

#include <cmath>

namespace lumenis::interop::bxf {

namespace {

const QString kNamespace = QStringLiteral("http://smpte-ra.org/schemas/2021/2023/BXF");

struct Node {
    QString name;
    QString text;
    QMap<QString, QString> attributes;
    QList<Node> children;
    const Node* child(const QString& n) const {
        for (const Node& c : children) {
            if (c.name == n) return &c;
        }
        return nullptr;
    }
    // The first descendant of that name, depth first.
    const Node* find(const QString& n) const {
        for (const Node& c : children) {
            if (c.name == n) return &c;
            if (const Node* d = c.find(n)) return d;
        }
        return nullptr;
    }
    QList<const Node*> all(const QString& n) const {
        QList<const Node*> out;
        for (const Node& c : children) {
            if (c.name == n) out << &c;
        }
        return out;
    }
};

void readNode(QXmlStreamReader& r, Node& node) {
    for (const QXmlStreamAttribute& a : r.attributes()) node.attributes.insert(a.name().toString(), a.value().toString());
    while (!r.atEnd()) {
        r.readNext();
        if (r.isStartElement()) {
            Node c;
            c.name = r.name().toString();
            readNode(r, c);
            node.children << c;
        } else if (r.isCharacters()) {
            node.text += r.text().toString();
        } else if (r.isEndElement()) {
            return;
        }
    }
}

std::optional<Node> parseFile(const QString& path, QString* error) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        if (error) *error = QObject::tr("%1 cannot be read.").arg(path);
        return std::nullopt;
    }
    QXmlStreamReader r(&f);
    while (!r.atEnd()) {
        r.readNext();
        if (r.isStartElement()) {
            Node root;
            root.name = r.name().toString();
            readNode(r, root);
            if (r.hasError()) {
                if (error) *error = QObject::tr("%1 is not well-formed XML: %2").arg(path, r.errorString());
                return std::nullopt;
            }
            return root;
        }
    }
    if (error) *error = QObject::tr("%1 is empty.").arg(path);
    return std::nullopt;
}

// A BxfSmpteTime's SmpteTimeCode (Smpte258MTimeCode, "hh:mm:ss;ff" or with colons) in frames.
std::optional<std::int64_t> frames(const Node* smpte, const Rational& rate, bool* drop) {
    if (!smpte) return std::nullopt;
    const Node* tc = smpte->child(QStringLiteral("SmpteTimeCode"));
    const QString text = tc ? tc->text.trimmed() : QString();
    if (text.isEmpty()) return std::nullopt;
    const bool d = text.contains(QLatin1Char(';'));
    if (drop) *drop = d;
    const auto parsed = Timecode::parse(text.toStdString(), TimecodeFormat::forRate(rate, d));
    if (!parsed) return std::nullopt;
    return parsed->frameCount();
}

Rational rateOf(const QString& text) {
    const double v = text.toDouble();
    if (std::abs(v - 29.97) < 0.01) return Rational(30000, 1001);
    if (std::abs(v - 59.94) < 0.01) return Rational(60000, 1001);
    if (std::abs(v - 23.976) < 0.01 || std::abs(v - 23.98) < 0.01) return Rational(24000, 1001);
    if (v > 0) return Rational(static_cast<std::int64_t>(std::lround(v)), 1);
    return Rational(30000, 1001);
}

} // namespace

bool isBxf(const QString& path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) return false;
    QXmlStreamReader r(&f);
    while (!r.atEnd()) {
        r.readNext();
        if (r.isStartElement()) return r.name() == QLatin1String("BxfMessage");
    }
    return false;
}

std::optional<Schedule> readSchedule(const QString& path, QString* error) {
    const auto root = parseFile(path, error);
    if (!root) return std::nullopt;
    const Node* schedule = root->name == QLatin1String("Schedule") ? &*root : root->find(QStringLiteral("Schedule"));
    if (!schedule) {
        if (error) *error = QObject::tr("%1 holds no BXF schedule.").arg(path);
        return std::nullopt;
    }
    Schedule out;
    out.id = schedule->attributes.value(QStringLiteral("scheduleId"));
    if (const Node* n = schedule->child(QStringLiteral("ScheduleName"))) out.name = n->text.trimmed();
    // The rate: the first SmpteDateTime or SmpteDuration's frameRate.
    if (const Node* first = schedule->find(QStringLiteral("SmpteDateTime"))) {
        out.rate = rateOf(first->attributes.value(QStringLiteral("frameRate")));
        out.broadcastDate = first->attributes.value(QStringLiteral("broadcastDate"));
    } else if (const Node* d = schedule->find(QStringLiteral("SmpteDuration"))) {
        out.rate = rateOf(d->attributes.value(QStringLiteral("frameRate")));
    }
    for (const Node* e : schedule->all(QStringLiteral("ScheduledEvent"))) {
        const Node* data = e->child(QStringLiteral("EventData"));
        if (!data) continue;
        Event ev;
        ev.type = data->attributes.value(QStringLiteral("eventType")) == QLatin1String("NonPrimary") || data->child(QStringLiteral("NonPrimaryEvent"))
                      ? Event::Type::NonPrimary
                      : Event::Type::Primary;
        if (const Node* id = data->child(QStringLiteral("EventId"))) {
            const Node* uuid = id->child(QStringLiteral("EventId"));
            ev.id = (uuid ? uuid->text : id->text).trimmed();
        }
        if (const Node* t = data->child(QStringLiteral("EventTitle"))) ev.title = t->text.trimmed();
        if (const Node* np = data->child(QStringLiteral("NonPrimaryEvent"))) {
            if (const Node* n = np->child(QStringLiteral("NonPrimaryEventName"))) ev.nonPrimaryName = n->text.trimmed();
            if (const Node* p = np->child(QStringLiteral("PrimaryEventId"))) ev.primaryEventId = p->text.trimmed();
        }
        bool drop = false;
        const Node* start = data->child(QStringLiteral("StartDateTime"));
        ev.start = frames(start ? start->child(QStringLiteral("SmpteDateTime")) : nullptr, out.rate, &drop).value_or(-1);
        if (start && start->child(QStringLiteral("SmpteDateTime"))) out.dropFrame = out.dropFrame || drop;
        const Node* length = data->child(QStringLiteral("LengthOption"));
        const Node* duration = length ? length->child(QStringLiteral("Duration")) : nullptr;
        ev.duration = frames(duration ? duration->child(QStringLiteral("SmpteDuration")) : nullptr, out.rate, nullptr).value_or(0);
        if (const Node* content = e->child(QStringLiteral("Content"))) {
            if (const Node* n = content->child(QStringLiteral("Name"))) ev.name = n->text.trimmed();
            if (const Node* h = content->find(QStringLiteral("HouseNumber"))) ev.houseNumber = h->text.trimmed();
        }
        out.events << ev;
    }
    if (out.events.isEmpty()) {
        if (error) *error = QObject::tr("%1's schedule has no events.").arg(path);
        return std::nullopt;
    }
    return out;
}

namespace {
// "A universal unique identifier ... urn:uuid:" (bxftypes.xsd, Uuid): a bare UUID takes the prefix; anything else, such as
// an ID another system made, is given a new one, the same for every reference to it in the message.
QString uuidOf(const QString& id, QMap<QString, QString>& made) {
    static const QRegularExpression urn(QStringLiteral("^urn:uuid:[a-fA-F0-9]{8}(-[a-fA-F0-9]{4}){3}-[a-fA-F0-9]{12}$"));
    if (urn.match(id).hasMatch()) return id;
    const QUuid parsed(id);
    if (!id.isEmpty() && !parsed.isNull()) return QStringLiteral("urn:uuid:") + parsed.toString(QUuid::WithoutBraces);
    if (!id.isEmpty() && made.contains(id)) return made.value(id);
    const QString fresh = QStringLiteral("urn:uuid:") + QUuid::createUuid().toString(QUuid::WithoutBraces);
    if (!id.isEmpty()) made.insert(id, fresh);
    return fresh;
}
} // namespace

bool writeSchedule(const QString& path, const Schedule& s, QString* error) {
    QMap<QString, QString> made;
    QSaveFile f(path);
    if (!f.open(QIODevice::WriteOnly)) {
        if (error) *error = QObject::tr("%1 cannot be written.").arg(path);
        return false;
    }
    const double fps = s.rate.toDouble();
    const QString rate = QString::number(std::abs(fps - std::round(fps)) < 0.001 ? std::round(fps) : std::round(fps * 100) / 100.0);
    const TimecodeFormat format = TimecodeFormat::forRate(s.rate, s.dropFrame);
    auto tc = [&](std::int64_t frame) { return QString::fromStdString(Timecode(frame, format).toString()); };
    QXmlStreamWriter w(&f);
    w.setAutoFormatting(true);
    w.writeStartDocument();
    w.writeStartElement(QStringLiteral("BxfMessage"));
    w.writeDefaultNamespace(kNamespace);
    w.writeAttribute(QStringLiteral("id"), uuidOf(QString(), made));
    w.writeAttribute(QStringLiteral("dateTime"), QDateTime::currentDateTimeUtc().toString(Qt::ISODate));
    w.writeAttribute(QStringLiteral("messageType"), QStringLiteral("Information"));
    w.writeAttribute(QStringLiteral("origin"), QStringLiteral("Cutthulhu"));
    w.writeAttribute(QStringLiteral("originType"), QStringLiteral("Automation"));
    w.writeAttribute(QStringLiteral("userName"), QStringLiteral("Cutthulhu"));
    w.writeStartElement(QStringLiteral("BxfData"));
    w.writeAttribute(QStringLiteral("action"), QStringLiteral("add"));
    w.writeStartElement(QStringLiteral("Schedule"));
    w.writeAttribute(QStringLiteral("type"), QStringLiteral("Primary"));
    w.writeAttribute(QStringLiteral("scheduleId"), uuidOf(s.id, made));
    if (!s.name.isEmpty()) w.writeTextElement(QStringLiteral("ScheduleName"), s.name);
    const QString date = s.broadcastDate.isEmpty() ? QDate::currentDate().toString(Qt::ISODate) : s.broadcastDate;
    for (const Event& e : s.events) {
        w.writeStartElement(QStringLiteral("ScheduledEvent"));
        w.writeStartElement(QStringLiteral("EventData"));
        w.writeAttribute(QStringLiteral("eventType"), e.type == Event::Type::Primary ? QStringLiteral("Primary") : QStringLiteral("NonPrimary"));
        w.writeStartElement(QStringLiteral("EventId"));
        w.writeTextElement(QStringLiteral("EventId"), uuidOf(e.id, made));
        w.writeEndElement();
        if (!e.title.isEmpty()) w.writeTextElement(QStringLiteral("EventTitle"), e.title);
        if (e.type == Event::Type::Primary) {
            w.writeStartElement(QStringLiteral("PrimaryEvent"));
            // ProgramEvent: SegmentNumber is required (programevent.xsd).
            w.writeStartElement(QStringLiteral("ProgramEvent"));
            w.writeTextElement(QStringLiteral("SegmentNumber"), QStringLiteral("1"));
            if (!e.name.isEmpty() || !e.title.isEmpty()) w.writeTextElement(QStringLiteral("ProgramName"), e.name.isEmpty() ? e.title : e.name);
            w.writeEndElement();
            w.writeEndElement();
        } else {
            w.writeStartElement(QStringLiteral("NonPrimaryEvent"));
            w.writeTextElement(QStringLiteral("NonPrimaryEventName"), e.nonPrimaryName.isEmpty() ? QStringLiteral("Key") : e.nonPrimaryName);
            if (!e.primaryEventId.isEmpty()) w.writeTextElement(QStringLiteral("PrimaryEventId"), uuidOf(e.primaryEventId, made));
            w.writeEndElement();
        }
        if (e.start >= 0) {
            w.writeStartElement(QStringLiteral("StartDateTime"));
            w.writeStartElement(QStringLiteral("SmpteDateTime"));
            w.writeAttribute(QStringLiteral("frameRate"), rate);
            w.writeAttribute(QStringLiteral("broadcastDate"), date);
            w.writeTextElement(QStringLiteral("SmpteTimeCode"), tc(e.start));
            w.writeEndElement();
            w.writeEndElement();
        }
        w.writeStartElement(QStringLiteral("LengthOption"));
        w.writeStartElement(QStringLiteral("Duration"));
        w.writeStartElement(QStringLiteral("SmpteDuration"));
        w.writeAttribute(QStringLiteral("frameRate"), rate);
        w.writeTextElement(QStringLiteral("SmpteTimeCode"), tc(e.duration));
        w.writeEndElement();
        w.writeEndElement();
        w.writeEndElement();
        w.writeTextElement(QStringLiteral("StartMode"), QStringLiteral("Follow"));
        w.writeTextElement(QStringLiteral("EndMode"), QStringLiteral("Duration"));
        w.writeEndElement(); // EventData
        if (!e.name.isEmpty() || !e.houseNumber.isEmpty()) {
            w.writeStartElement(QStringLiteral("Content"));
            if (!e.houseNumber.isEmpty()) {
                w.writeStartElement(QStringLiteral("ContentId"));
                w.writeTextElement(QStringLiteral("HouseNumber"), e.houseNumber);
                w.writeEndElement();
            }
            if (!e.name.isEmpty()) w.writeTextElement(QStringLiteral("Name"), e.name);
            w.writeEndElement();
        }
        w.writeEndElement(); // ScheduledEvent
    }
    w.writeEndElement();
    w.writeEndElement();
    w.writeEndElement();
    w.writeEndDocument();
    if (!f.commit()) {
        if (error) *error = QObject::tr("%1 cannot be written.").arg(path);
        return false;
    }
    return true;
}

QString primaryTrackName() { return QStringLiteral("BXF Primary"); }
QString nonPrimaryTrackName() { return QStringLiteral("BXF Non-Primary"); }

namespace {
QJsonObject eventJson(const Event& e) {
    QJsonObject o{{QStringLiteral("type"), e.type == Event::Type::Primary ? QStringLiteral("Primary") : QStringLiteral("NonPrimary")},
                  {QStringLiteral("id"), e.id}};
    auto put = [&](const char* key, const QString& v) {
        if (!v.isEmpty()) o.insert(QLatin1String(key), v);
    };
    put("title", e.title);
    put("houseNumber", e.houseNumber);
    put("name", e.name);
    put("nonPrimaryName", e.nonPrimaryName);
    put("primaryEventId", e.primaryEventId);
    return o;
}
Event eventOf(const QJsonObject& o) {
    Event e;
    e.type = o.value(QStringLiteral("type")).toString() == QLatin1String("NonPrimary") ? Event::Type::NonPrimary : Event::Type::Primary;
    e.id = o.value(QStringLiteral("id")).toString();
    e.title = o.value(QStringLiteral("title")).toString();
    e.houseNumber = o.value(QStringLiteral("houseNumber")).toString();
    e.name = o.value(QStringLiteral("name")).toString();
    e.nonPrimaryName = o.value(QStringLiteral("nonPrimaryName")).toString();
    e.primaryEventId = o.value(QStringLiteral("primaryEventId")).toString();
    return e;
}
// Puts `length` frames of event filler at `at` on a track of filler only (cutting into the filler there).
bool place(model::Track& t, std::int64_t at, std::int64_t length, const QJsonObject& bxf) {
    std::int64_t pos = 0;
    for (int i = 0; i < t.segments.size(); ++i) {
        const model::Segment s = t.segments.at(i);
        if (at < pos + s.length) {
            if (!s.bxf.isEmpty() || at + length > pos + s.length) return false; // taken
            QList<model::Segment> parts;
            if (at > pos) parts << model::Segment::filler(at - pos);
            model::Segment ev = model::Segment::filler(length);
            ev.bxf = bxf;
            parts << ev;
            if (pos + s.length > at + length) parts << model::Segment::filler(pos + s.length - at - length);
            t.segments.removeAt(i);
            for (int k = 0; k < parts.size(); ++k) t.segments.insert(i + k, parts.at(k));
            return true;
        }
        pos += s.length;
    }
    if (at > pos) t.segments << model::Segment::filler(at - pos);
    model::Segment ev = model::Segment::filler(length);
    ev.bxf = bxf;
    t.segments << ev;
    return true;
}
} // namespace

QStringList bxfTracks(const model::BinItem& sequence) {
    QStringList out;
    const model::Sequence seq = model::Sequence::fromItem(sequence);
    for (const model::Track& t : seq.tracks()) {
        for (const model::Segment& s : t.segments) {
            if (!s.bxf.isEmpty()) {
                out << t.name();
                break;
            }
        }
    }
    return out;
}

model::BinItem scheduleSequence(const Schedule& schedule, const model::Bin& bin, const QString& name, const QDateTime& when) {
    const TimecodeFormat format = TimecodeFormat::forRate(schedule.rate, schedule.dropFrame);
    std::int64_t origin = -1;
    for (const Event& e : schedule.events) {
        if (e.type == Event::Type::Primary && e.start >= 0 && (origin < 0 || e.start < origin)) origin = e.start;
    }
    if (origin < 0) origin = 0;
    model::BinItem item = model::newSequence(bin, schedule.rate, when, QString::fromStdString(Timecode(origin, format).toString()));
    item.name = name;
    model::Sequence seq = model::Sequence::fromItem(item);
    const auto primaryName = seq.addTrack(model::TrackKind::Video);
    model::Track* primary = primaryName ? seq.track(*primaryName) : nullptr;
    if (primary) primary->customName = primaryTrackName();
    // Primary events without a start follow the one before ("StartMode ... Follow").
    QMap<QString, std::int64_t> startOf;
    std::int64_t next = 0;
    for (const Event& e : schedule.events) {
        if (e.type != Event::Type::Primary) continue;
        const std::int64_t at = e.start >= 0 ? e.start - origin : next;
        if (primary && e.duration > 0) place(*primary, at, e.duration, eventJson(e));
        startOf.insert(e.id, at);
        next = at + e.duration;
    }
    QList<model::Track*> others;
    for (const Event& e : schedule.events) {
        if (e.type != Event::Type::NonPrimary || e.duration <= 0) continue;
        const std::int64_t at = e.start >= 0 ? e.start - origin : startOf.value(e.primaryEventId, 0);
        bool placed = false;
        for (model::Track* t : others) placed = placed || place(*t, at, e.duration, eventJson(e));
        if (!placed) {
            const auto n = seq.addTrack(model::TrackKind::Video);
            if (!n) continue;
            model::Track* t = seq.track(*n);
            t->customName = others.isEmpty() ? nonPrimaryTrackName() : QStringLiteral("%1 %2").arg(nonPrimaryTrackName()).arg(others.size() + 1);
            others << t;
            place(*t, at, e.duration, eventJson(e));
        }
    }
    seq.storeIn(item);
    item.fields.insert(QStringLiteral("BXF Schedule"), schedule.name.isEmpty() ? schedule.id : schedule.name);
    return item;
}

Schedule sequenceSchedule(const model::BinItem& sequence, const QStringList& tracks, const QMap<QString, QString>& houseNumbers) {
    Schedule out;
    out.rate = sequence.editRate;
    const TimecodeFormat format = model::timecodeFormatOf(sequence);
    out.dropFrame = format.dropFrame;
    out.name = sequence.fields.value(QStringLiteral("BXF Schedule"), sequence.name);
    const std::int64_t origin = model::startFrameOf(sequence);
    const model::Sequence seq = model::Sequence::fromItem(sequence);
    for (const model::Track& t : seq.tracks()) {
        if (!tracks.isEmpty() && !tracks.contains(t.name())) continue;
        std::int64_t at = 0;
        for (const model::Segment& s : t.segments) {
            if (!s.bxf.isEmpty()) {
                Event e = eventOf(s.bxf);
                e.start = origin + at;
                e.duration = s.length;
                if (houseNumbers.contains(e.id)) e.houseNumber = houseNumbers.value(e.id);
                out.events << e;
            }
            at += s.length;
        }
    }
    std::stable_sort(out.events.begin(), out.events.end(), [](const Event& a, const Event& b) { return a.start < b.start; });
    return out;
}

} // namespace lumenis::interop::bxf
