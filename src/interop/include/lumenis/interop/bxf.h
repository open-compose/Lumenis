#pragma once

#include "lumenis/core/rational.h"
#include "lumenis/model/bin.h"

#include <QDateTime>
#include <QList>
#include <QMap>
#include <QStringList>
#include <QString>

#include <cstdint>
#include <optional>

// The Broadcast Exchange Format's schedules (SMPTE ST 2021; the 2023 schemas, ST 2021-4; ROADMAP 16.8; docs/spec/bxf.md):
// a BxfMessage whose BxfData holds a Schedule of ScheduledEvents, each with its EventData (Primary or NonPrimary, an
// EventId, titles, a StartDateTime and a Duration as SMPTE timecode) and its Content (Name, ContentId's HouseNumber).
// What the editing guide's BXF workflow uses is read and written (p.906-908); the rest of a schedule is not kept.
namespace lumenis::interop::bxf {

struct Event {
    enum class Type { Primary, NonPrimary };
    Type type = Type::Primary;
    QString id;             // EventId (a UUID)
    QString title;          // EventTitle
    QString houseNumber;    // Content/ContentId/HouseNumber
    QString name;           // Content/Name
    QString nonPrimaryName; // NonPrimaryEvent/NonPrimaryEventName ("Key", "GPI" ...)
    QString primaryEventId; // NonPrimaryEvent/PrimaryEventId: the primary event it belongs to
    std::int64_t start = 0;    // StartDateTime's timecode, in frames at `rate`; -1 when the event gives none
    std::int64_t duration = 0; // Duration's timecode, in frames at `rate`
};

struct Schedule {
    QString id;             // scheduleId
    QString name;           // ScheduleName
    QString broadcastDate;  // the SmpteDateTime's broadcastDate ("2027-01-02")
    Rational rate{30000, 1001};
    bool dropFrame = false;
    QList<Event> events;
};

// Reads a BXF file. Nothing, with the reason in `error`, for a file that is not a BXF schedule.
std::optional<Schedule> readSchedule(const QString& path, QString* error = nullptr);
// Whether `path` is a BXF message (its root element), for Import to tell it from other XML.
bool isBxf(const QString& path);
// Writes the schedule as a BxfMessage (messageType Information, origin Cutthulhu). False with `error`.
bool writeSchedule(const QString& path, const Schedule& schedule, QString* error = nullptr);

// The track names the events go on (16.8, ours): "BXF Primary" and "BXF Non-Primary" (and "BXF Non-Primary 2" ... where
// non-primary events overlap), as the tracks' custom names.
QString primaryTrackName();
QString nonPrimaryTrackName();
// Whether a track of the sequence holds BXF events ("Only tracks that contain BXF metadata are available", p.908).
QStringList bxfTracks(const model::BinItem& sequence);

// Import (p.907): "A sequence with primary and non primary events with the same name as the .ssh file". A new sequence in
// `bin` named `name` at the schedule's rate, starting at the first primary event's timecode, with V1, A1 and A2 for the
// editing and, above them, a primary events track and non-primary tracks: each event a piece of filler at its start and
// duration carrying the event (model::Segment::bxf). A non-primary event without a start starts with its primary event.
model::BinItem scheduleSequence(const Schedule& schedule, const model::Bin& bin, const QString& name, const QDateTime& when);
// Export (p.907-908): the events of the sequence's BXF tracks named in `tracks` (all of them when empty) with their starts
// and durations as the sequence now has them; `houseNumbers` replaces primary events' house numbers by event id (the
// media exported for them).
Schedule sequenceSchedule(const model::BinItem& sequence, const QStringList& tracks, const QMap<QString, QString>& houseNumbers = {});

} // namespace lumenis::interop::bxf
