// Custom Media Paths in the main window (2026.12 guide p.135-137; What's New 2026.12 p.7-9; Phase 15.6;
// docs/spec/custom-media-paths.md): File > Media > Set Custom Media Paths and the Media Creation setting's button open
// the window; its list is kept in the project's Media Creation setting ("customMediaPaths") and set process-wide for the
// media drives (media::setCustomMediaPaths); removed folders are kept too ("withdrawnMediaPaths"), so that their media
// stays offline in this project until the folder is added again.
#include "lumenis/ui/main_window.h"

#include "lumenis/media/custom_media_paths.h"
#include "lumenis/ui/bin_container.h"
#include "lumenis/ui/custom_media_paths_dialog.h"
#include "lumenis/ui/media_frames.h"
#include "lumenis/ui/settings.h"
#include "lumenis/ui/timeline.h"
#include "lumenis/ui/tool_windows.h"

#include <QApplication>
#include <QDir>
#include <QJsonArray>

namespace lumenis::ui {

namespace {

const QString kMediaCreation = QStringLiteral("Media Creation");
const QString kPathsKey = QStringLiteral("customMediaPaths");
const QString kWithdrawnKey = QStringLiteral("withdrawnMediaPaths");

QStringList stringsOf(const QJsonArray& a) {
    QStringList out;
    for (const QJsonValue& v : a)
        if (!v.toString().isEmpty()) out << v.toString();
    return out;
}

} // namespace

void MainWindow::applyCustomMediaPaths() {
    // "The list of custom media paths is saved with the project via the Media Creation settings" (What's New p.9).
    const Settings& s = *settings_;
    media::setCustomMediaPaths(project_ ? media::customMediaPathsFromJson(s.value(kMediaCreation, kPathsKey).toArray())
                                        : QList<media::CustomMediaPath>{});
    media::setWithdrawnMediaFolders(project_ ? stringsOf(s.value(kMediaCreation, kWithdrawnKey).toArray()) : QStringList{});
}

void MainWindow::storeCustomMediaPaths(const QList<media::CustomMediaPath>& paths) {
    const QList<media::CustomMediaPath> before = media::customMediaPaths();
    QStringList withdrawn = media::withdrawnMediaFolders();
    // "Media stored in the folder goes offline in the project. No files are deleted from the folder" (What's New p.8).
    for (const media::CustomMediaPath& p : before) {
        if (!paths.contains(p) && p.platform == media::currentPlatform() && !withdrawn.contains(p.folder)) withdrawn << p.folder;
    }
    // A folder added again (or one around it) brings its media back.
    for (const media::CustomMediaPath& p : paths) {
        withdrawn.removeIf([&](const QString& w) { return QDir::cleanPath(w) == p.folder || QDir::cleanPath(w).startsWith(p.folder + QLatin1Char('/')); });
    }
    settings_->setValue(kMediaCreation, kPathsKey, media::customMediaPathsToJson(paths));
    settings_->setValue(kMediaCreation, kWithdrawnKey, QJsonArray::fromStringList(withdrawn));
    applyCustomMediaPaths();
    // "Media Composer searches the location for Avid MediaFiles" (p.137): the media found again, the views redrawn.
    loadMediaDatabase();
    frames_->clear();
    timeline_->binItemsChanged();
}

CustomMediaPathsDialog* MainWindow::setCustomMediaPaths() {
    // "You must have a project open to set custom media paths" (What's New p.9).
    if (!project_) {
        reportFailure(this, tr("Custom Media Paths: Open a project first."));
        return nullptr;
    }
    // Over the Media Creation setting's dialog when it is opened from there (it is modal).
    QWidget* over = QApplication::activeModalWidget();
    auto* dialog = new CustomMediaPathsDialog(media::customMediaPaths(), over ? over : this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    connect(dialog, &CustomMediaPathsDialog::pathsChanged, this, &MainWindow::storeCustomMediaPaths);
    // "Click Rescan All Drives to update all available storage locations" (p.137).
    connect(dialog, &CustomMediaPathsDialog::rescanAllRequested, this, &MainWindow::loadMediaDatabase);
    dialog->open();
    return dialog;
}

} // namespace lumenis::ui
