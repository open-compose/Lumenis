#pragma once

#include "lumenis/model/sequence.h"

#include <QDialog>
#include <QJsonObject>
#include <QWidget>

#include <optional>

class QComboBox;
class QLineEdit;
class QMenu;
class QPlainTextEdit;
class QPushButton;
class QTableWidget;
class QTimer;
class QToolButton;

namespace lumenis::ui {

class Timeline;

// The Edit Timeline Clip Note dialog (2026.12 guide p.482; What's New 2026.12 p.16): Note ID, Note Type, Note Color
// (None, the clip colour palette, or the note's own colour), the note, and Remove, Cancel and OK. Remove accepts the
// dialog with an empty note: "To remove a note, open the dialog again and click Remove."
class ClipNoteDialog : public QDialog {
    Q_OBJECT

public:
    explicit ClipNoteDialog(const model::ClipNote& note, QWidget* parent = nullptr);
    model::ClipNote note() const;
    QLineEdit* idEdit() const { return id_; }
    QLineEdit* typeEdit() const { return type_; }
    QComboBox* colorMenu() const { return color_; }
    QPlainTextEdit* textEdit() const { return text_; }
    QPushButton* removeButton() const { return remove_; }
    bool removed() const { return removed_; }

private:
    QLineEdit* id_ = nullptr;
    QLineEdit* type_ = nullptr;
    QComboBox* color_ = nullptr;
    QPlainTextEdit* text_ = nullptr;
    QPushButton* remove_ = nullptr;
    bool removed_ = false;
};

// The Timeline Clip Notes window (Tools > Timeline Clip Notes; Editing Guide p.483-486; 2026.12 guide p.483-485; What's
// New 2026.12 p.16-17; docs/spec/clip-notes.md): every note added to the clips of the Record monitor's sequence
// (Timeline::setClipNote), one row each. Notes are edited in place, a column at a time for the selected rows, and
// deleted from the window; columns can be chosen, sorted and dragged; Gang mode selects the clips in the Timeline; Quick
// Find shows only the rows containing its text; Export to Text writes a tab-delimited file. Its layout is kept
// (layout(), layoutChanged). MainWindow opens it, one window, kept.
class ClipNotesWindow : public QWidget {
    Q_OBJECT

public:
    // `timeline` must outlive the window.
    explicit ClipNotesWindow(Timeline& timeline, QWidget* parent = nullptr);

    // The columns, as Choose Columns lists them (the picture on p.484, and Frame, p.485).
    // Note Color, Note ID and Note Type are the 2026.12 columns (What's New p.16); they start hidden, as in the picture
    // on p.17.
    enum Column {
        FrameColumn,
        NameColumn,
        StartColumn,
        TrackColumn,
        EndColumn,
        DurationColumn,
        NoteColumn,
        NoteColorColumn,
        NoteIdColumn,
        NoteTypeColumn,
        ColumnCount
    };
    static QString columnName(int column);
    // "Edit Note ID, Note Type, and Timeline Note directly in the table cells" (What's New p.16).
    static bool isEditableColumn(int column) { return column == NoteColumn || column == NoteIdColumn || column == NoteTypeColumn; }

    QTableWidget* table() const { return table_; }
    QToolButton* gangButton() const { return gang_; }
    QLineEdit* quickFind() const { return find_; }
    // Refills the rows from the record sequence, keeping the sort, the columns, Quick Find and the
    // selected rows.
    void refresh();
    // The clip a row stands for; nothing out of range.
    std::optional<model::SegmentRef> segmentAt(int row) const;
    // Deletes the notes of the selected rows (p.484), all their fields.
    void deleteSelected();
    // "Right-click and choose Set [column] column for selected clips... to apply a value to all selected notes, or choose
    // a color from the Note Color submenu" (What's New p.16): `column` is an editable column or Note Color ("#rrggbb",
    // empty for None). False when nothing changed.
    bool setColumnForSelected(int column, const QString& value);
    // "Saved layout — Column order, visibility, and width, sort column and direction, timecode or frame display, and
    // window position are saved" (What's New p.17): as JSON for MainWindow to keep in the Timeline setting.
    QJsonObject layout() const;
    void setLayout(const QJsonObject& layout);
    // Choose Columns (p.484): which columns show.
    void setColumnShown(int column, bool shown);
    bool isColumnShown(int column) const;
    // Show as Frames or Show as Timecode for the Duration column (p.484).
    void setDurationAsFrames(bool frames);
    bool durationAsFrames() const { return durationFrames_; }
    // The Frame column's pictures: Enlarge Frame (+1) and Reduce Frame (-1), Ctrl+L and Ctrl+K
    // (p.485-486). The height is 18 to 144 pixels, doubling or halving (ours).
    void resizeFrames(int steps);
    int frameHeight() const { return frameHeight_; }
    // Export to Text (p.485): the shown rows and columns, in their order on screen, tab-delimited,
    // headings first; the Frame column is left out. False if the file cannot be written.
    bool exportText(const QString& path) const;
    // The right-click and Fast menus (p.484-486); the caller owns them.
    QMenu* contextMenu(int row);
    QMenu* fastMenu();

signals:
    // The layout changed (half a second after the last change of a drag).
    void layoutChanged();

protected:
    void keyPressEvent(QKeyEvent* event) override;
    void moveEvent(QMoveEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;

private:
    void applyFind();
    void chooseColumns();
    void setFont();
    // The selected rows' clips, in Gang mode, become the Timeline's selection (p.485).
    void gangSelection();
    QList<model::SegmentRef> selectedSegments() const;
    void askColumnForSelected(int column);
    // Starts the half-second wait before layoutChanged.
    void layoutTouched();

    Timeline& timeline_;
    QTableWidget* table_ = nullptr;
    QToolButton* fast_ = nullptr;
    QToolButton* gang_ = nullptr;
    QLineEdit* find_ = nullptr;
    bool durationFrames_ = false;
    int frameHeight_ = 36;
    bool filling_ = false;
    bool restoring_ = false;
    QTimer* layoutTimer_ = nullptr;
    // What the rows were made from (the record sequence's id, composition and start), so that a
    // change of position or playback does not refill them.
    QString shownId_;
    QJsonObject shownComposition_;
    std::int64_t shownStart_ = 0;
};

} // namespace lumenis::ui
