#pragma once

// The Custom Media Paths window (2026.12 guide p.135-137; What's New 2026.12 p.7-9; docs/spec/custom-media-paths.md):
// the project's folders with their Name, Folder and Status; Add..., Remove, Rescan, Rescan All Drives and Close, as in
// the picture on What's New p.8. Each change is told at once (pathsChanged) for MainWindow to keep in the Media Creation
// setting.

#include "lumenis/media/custom_media_paths.h"

#include <QDialog>

#include <functional>

class QPushButton;
class QTableWidget;

namespace lumenis::ui {

class CustomMediaPathsDialog : public QDialog {
    Q_OBJECT

public:
    enum Column { NameColumn, FolderColumn, StatusColumn, ColumnCount };
    explicit CustomMediaPathsDialog(const QList<media::CustomMediaPath>& paths, QWidget* parent = nullptr);

    QList<media::CustomMediaPath> paths() const { return paths_; }
    QTableWidget* table() const { return table_; }
    QPushButton* removeButton() const { return remove_; }
    // The Status column's words.
    static QString statusText(media::CustomPathStatus status);

    // Add...: the folder chosen (by `chooser`, a folder dialog unless a test sets one), refused with a message by the
    // guide's rules (media::customPathRefusal). False when nothing was added.
    using FolderChooser = std::function<QString()>;
    void setFolderChooser(FolderChooser chooser) { chooser_ = std::move(chooser); }
    bool add();
    bool addFolder(const QString& folder);
    // Remove: the selected row.
    bool removeSelected();
    // Rescan: the selected row's status again; Rescan All Drives: every status, and rescanAllRequested.
    void rescan();
    void rescanAll();

signals:
    void pathsChanged(const QList<media::CustomMediaPath>& paths);
    // "Rescan All Drives to rescan all media locations".
    void rescanAllRequested();

private:
    void fill();

    QList<media::CustomMediaPath> paths_;
    QTableWidget* table_ = nullptr;
    QPushButton* remove_ = nullptr;
    FolderChooser chooser_;
};

} // namespace lumenis::ui
