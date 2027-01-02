// BXF (ROADMAP 16.8; docs/spec/bxf.md; Editing Guide p.906-908 "Working with BXF Files"): a schedule imported as a
// sequence of primary and non-primary events (interop::bxf::scheduleSequence), and a BXF Send To template exporting the
// sequence's schedule again with, for each primary event, a movie of its part of the sequence.
#include "lumenis/ui/main_window.h"

#include "lumenis/interop/bxf.h"
#include "lumenis/model/sequence.h"
#include "lumenis/ui/bin_container.h"
#include "lumenis/ui/tool_windows.h"

#include <QDir>
#include <QFileInfo>
#include <QRegularExpression>

namespace lumenis::ui {

QStringList MainWindow::importBxf(const QString& binId, const QStringList& paths) {
    QStringList made;
    BinDocument* doc = binContainer_ ? binContainer_->document(binId) : nullptr;
    if (!doc && binContainer_) doc = binContainer_->openBin(binId);
    if (!doc) return made;
    for (const QString& path : paths) {
        QString why;
        const auto schedule = interop::bxf::readSchedule(path, &why);
        if (!schedule) {
            reportFailure(this, tr("Import: %1").arg(why));
            continue;
        }
        if (project_ && !(schedule->rate == project_->settings.format.editRate)) {
            // Console only: the events are placed at the schedule's rate, which the sequence keeps.
            ConsoleLog::instance().append(tr("Import: %1's schedule is at another rate than the project's.").arg(QFileInfo(path).fileName()));
        }
        // "A sequence with primary and non primary events with the same name as the .ssh file is created in the bin" (p.907).
        const model::BinItem item =
            interop::bxf::scheduleSequence(*schedule, doc->bin(), QFileInfo(path).completeBaseName(), QDateTime::currentDateTimeUtc());
        doc->addItem(item);
        made << item.id;
    }
    return made;
}

QList<QPair<QString, QString>> MainWindow::bxfTrackLabels(const model::BinItem& item) const {
    QList<QPair<QString, QString>> out;
    const model::Sequence seq = model::Sequence::fromItem(item);
    for (const QString& name : interop::bxf::bxfTracks(item)) {
        const model::Track* t = seq.track(name);
        out << qMakePair(name, t && !t->customName.isEmpty() ? QStringLiteral("%1 (%2)").arg(t->customName, name) : name);
    }
    return out;
}

bool MainWindow::sendBxf(const ExportSelection& chosen, const model::SendToTemplate& t, const QString& fileName, QStringList* written) {
    const model::BinItem& item = chosen.selected.first();
    const QStringList available = interop::bxf::bxfTracks(item);
    if (item.kind != model::BinItemKind::Sequence || available.isEmpty()) {
        reportFailure(this, tr("Send To: %1 has no BXF events. Import a BXF schedule to make a sequence of them.").arg(item.name));
        return false;
    }
    QStringList tracks;
    for (const QString& name : t.bxfTracks) {
        if (available.contains(name)) tracks << name;
    }
    if (tracks.isEmpty()) tracks = available;
    const interop::bxf::Schedule events = interop::bxf::sequenceSchedule(item, tracks);
    const std::int64_t origin = model::startFrameOf(item);
    QMap<QString, QString> houseNumbers;
    if (t.includeMedia) {
        // "You will see an export for each primary event covering the start and duration described by each primary event"
        // (p.908), with the template's Export values.
        const QString exportAs = t.exportValues.value(QStringLiteral("exportAs")).toString();
        static const QStringList movies{QStringLiteral("mov"), QStringLiteral("mp4"), QStringLiteral("op1a"), QStringLiteral("xdcam"),
                                        QStringLiteral("op1aLegacy"), QStringLiteral("avi"), QStringLiteral("windowsMedia")};
        if (!movies.contains(exportAs)) {
            reportFailure(this, tr("Send To: Include Media makes movies of the primary events; choose a movie format in the template's Options."));
            return false;
        }
        for (const interop::bxf::Event& e : events.events) {
            if (e.type != interop::bxf::Event::Type::Primary) continue;
            QString base = !e.houseNumber.isEmpty() ? e.houseNumber : !e.title.isEmpty() ? e.title : e.id;
            base.replace(QRegularExpression(QStringLiteral("[\\\\/:*?\"<>|]")), QStringLiteral("_"));
            const QString path = QDir(t.folder).filePath(base + QLatin1Char('.') + exportSuffix(exportAs));
            QJsonObject values = t.exportValues;
            values.insert(QStringLiteral("useMarks"), false);
            values.insert(QStringLiteral("rangeStart"), static_cast<double>(e.start - origin));
            values.insert(QStringLiteral("rangeEnd"), static_cast<double>(e.start - origin + e.duration));
            exportOverride_ = values;
            ExportSelection one = chosen;
            one.selected = {item};
            const qsizetype before = ConsoleLog::instance().lines().size();
            const bool ok = writeExport(one, path);
            exportOverride_ = {};
            if (!ok) {
                QStringList why = ConsoleLog::instance().lines().mid(before);
                if (why.isEmpty()) why << tr("Nothing was exported.");
                showFailure(this, tr("Send To"), why.join(QLatin1Char('\n')));
                return false;
            }
            houseNumbers.insert(e.id, QFileInfo(path).completeBaseName());
            if (written) *written << path;
        }
    }
    const interop::bxf::Schedule schedule = interop::bxf::sequenceSchedule(item, tracks, houseNumbers);
    const QString path = QDir(t.folder).filePath(fileName + QStringLiteral(".xml"));
    QString why;
    if (!interop::bxf::writeSchedule(path, schedule, &why)) {
        reportFailure(this, tr("Send To: %1").arg(why));
        return false;
    }
    if (written) written->prepend(path);
    // Console only: where the schedule was written.
    ConsoleLog::instance().append(tr("Send To: %1").arg(QDir::toNativeSeparators(path)));
    return true;
}

} // namespace lumenis::ui
