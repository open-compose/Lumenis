#include "lumenis/ui/clip_notes.h"

#include "lumenis/core/timecode.h"
#include "lumenis/ui/clip_color_dialog.h"
#include "lumenis/ui/composer.h"
#include "lumenis/ui/media_frames.h"
#include "lumenis/ui/timeline.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFile>
#include <QFileDialog>
#include <QFontDialog>
#include <QHBoxLayout>
#include <QFormLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QJsonArray>
#include <QKeyEvent>
#include <QLineEdit>
#include <QMenu>
#include <QPainter>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QTableWidget>
#include <QTextStream>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>

// The Edit Timeline Clip Note dialog and the Timeline Clip Notes window (clip_notes.h; Editing Guide p.483-486; 2026.12
// guide p.482-485; What's New 2026.12 p.16-17). The notes live on the record sequence's segments (model::Segment::note,
// noteId, noteType, noteColor); the window lists them and changes them through Timeline::setClipNoteField and
// removeClipNotes, so every change is an undo step and the Timeline redraws its Clip Text.

namespace lumenis::ui {

namespace {

constexpr int kSortRole = Qt::UserRole;
constexpr int kTrackRole = Qt::UserRole + 1;
constexpr int kStartRole = Qt::UserRole + 2;

// A cell that sorts by kSortRole when it has one (timecodes and durations by frame), else by text.
class SortItem : public QTableWidgetItem {
public:
    using QTableWidgetItem::QTableWidgetItem;
    bool operator<(const QTableWidgetItem& other) const override {
        const QVariant a = data(kSortRole);
        const QVariant b = other.data(kSortRole);
        if (a.isValid() && b.isValid()) return a.toLongLong() < b.toLongLong();
        return QString::localeAwareCompare(text(), other.text()) < 0;
    }
};

// A square of the note's colour for menus and the Note Color column; an empty icon for none.
QIcon noteSwatch(const QString& hex) {
    QPixmap pixmap(12, 12);
    pixmap.fill(Qt::transparent);
    if (!hex.isEmpty()) {
        QPainter p(&pixmap);
        p.fillRect(QRect(0, 0, 11, 11), QColor(hex));
        p.setPen(Qt::black);
        p.drawRect(QRect(0, 0, 11, 11));
    }
    return QIcon(pixmap);
}

} // namespace

// The fields in the picture's order (2026.12 guide p.482), the note below them, Remove at the left of Cancel and OK.
ClipNoteDialog::ClipNoteDialog(const model::ClipNote& note, QWidget* parent) : QDialog(parent) {
    setObjectName(QStringLiteral("clipNoteDialog"));
    setWindowTitle(tr("Edit Timeline Clip Note"));
    auto* form = new QFormLayout;
    id_ = new QLineEdit(note.id, this);
    id_->setObjectName(QStringLiteral("noteId"));
    type_ = new QLineEdit(note.type, this);
    type_->setObjectName(QStringLiteral("noteType"));
    color_ = new QComboBox(this);
    color_->setObjectName(QStringLiteral("noteColor"));
    color_->addItem(noteSwatch({}), tr("None"), QString());
    for (const model::ClipColor& c : model::clipColors()) color_->addItem(noteSwatch(c.hex), c.name, c.hex);
    if (!note.color.isEmpty() && color_->findData(note.color, Qt::UserRole, Qt::MatchFixedString) < 0) {
        color_->addItem(noteSwatch(note.color), note.color, note.color); // a colour from outside the palette
    }
    color_->setCurrentIndex(std::max(0, color_->findData(note.color, Qt::UserRole, Qt::MatchFixedString)));
    form->addRow(tr("Note ID:"), id_);
    form->addRow(tr("Note Type:"), type_);
    form->addRow(tr("Note Color:"), color_);
    text_ = new QPlainTextEdit(note.text, this);
    text_->setObjectName(QStringLiteral("noteText"));
    text_->setAccessibleName(tr("Timeline Note"));
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    remove_ = buttons->addButton(tr("Remove"), QDialogButtonBox::DestructiveRole);
    remove_->setObjectName(QStringLiteral("removeNote"));
    remove_->setEnabled(!note.isEmpty());
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(remove_, &QPushButton::clicked, this, [this] {
        removed_ = true;
        accept();
    });
    auto* v = new QVBoxLayout(this);
    v->addLayout(form);
    v->addWidget(text_, 1);
    v->addWidget(buttons);
    text_->setFocus();
    resize(420, 260);
}

model::ClipNote ClipNoteDialog::note() const {
    if (removed_) return {};
    return {id_->text(), type_->text(), color_->currentData().toString(), text_->toPlainText()};
}

QString ClipNotesWindow::columnName(int column) {
    switch (column) {
    case FrameColumn: return tr("Frame");
    case NameColumn: return tr("Clip Name");
    case StartColumn: return tr("Start");
    case TrackColumn: return tr("Track");
    case EndColumn: return tr("End");
    case DurationColumn: return tr("Duration");
    // "Timeline Note" in What's New 2026.12's picture (p.17); the 2025.12 guide's "Timeline Clip Note column".
    case NoteColumn: return tr("Timeline Note");
    case NoteColorColumn: return tr("Note Color");
    case NoteIdColumn: return tr("Note ID");
    case NoteTypeColumn: return tr("Note Type");
    default: return {};
    }
}

// The table, then the bottom row: the Fast menu, the Gang button and Quick Find (the picture on
// p.484). Frame starts hidden; the guide adds it with Choose Columns (p.485).
ClipNotesWindow::ClipNotesWindow(Timeline& timeline, QWidget* parent) : QWidget(parent, Qt::Tool), timeline_(timeline) {
    setObjectName(QStringLiteral("clipNotesWindow"));
    setWindowTitle(tr("Timeline Clip Notes"));
    table_ = new QTableWidget(0, ColumnCount, this);
    table_->setObjectName(QStringLiteral("clipNotesTable"));
    table_->setAccessibleName(tr("Clip notes")); // screen readers (10.3)
    QStringList headings;
    for (int c = 0; c < ColumnCount; ++c) headings << columnName(c);
    table_->setHorizontalHeaderLabels(headings);
    table_->setSelectionBehavior(QAbstractItemView::SelectRows);
    // "Double-click the note you want to edit in the Timeline Clip Note column, type new text and
    // press Enter" (p.484): only that column's cells are editable.
    table_->setEditTriggers(QAbstractItemView::DoubleClicked);
    table_->verticalHeader()->hide();
    table_->horizontalHeader()->setStretchLastSection(true);
    // "Click the column heading and drag it to the desired location" (p.485); "Click the column
    // heading. To reverse the order, click the column heading again."
    table_->horizontalHeader()->setSectionsMovable(true);
    table_->setSortingEnabled(true);
    table_->sortByColumn(StartColumn, Qt::AscendingOrder);
    table_->setColumnHidden(FrameColumn, true);
    for (int c : {NoteColorColumn, NoteIdColumn, NoteTypeColumn}) table_->setColumnHidden(c, true);
    table_->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(table_, &QTableWidget::customContextMenuRequested, this, [this](const QPoint& pos) {
        QMenu* menu = contextMenu(table_->rowAt(pos.y()));
        menu->setAttribute(Qt::WA_DeleteOnClose);
        menu->popup(table_->viewport()->mapToGlobal(pos));
    });
    connect(table_, &QTableWidget::itemChanged, this, [this](QTableWidgetItem* item) {
        if (filling_ || !isEditableColumn(item->column())) return;
        const auto ref = segmentAt(item->row());
        const QString text = item->text().trimmed();
        const Timeline::ClipNoteField field = item->column() == NoteIdColumn     ? Timeline::ClipNoteField::Id
                                              : item->column() == NoteTypeColumn ? Timeline::ClipNoteField::Type
                                                                                 : Timeline::ClipNoteField::Text;
        // The Timeline's change refills the table, so it waits until this signal is over.
        if (ref) {
            QMetaObject::invokeMethod(this, [this, ref, field, text] { timeline_.setClipNoteField({*ref}, field, text); },
                                      Qt::QueuedConnection);
        }
    });
    // Column order, widths and the sort are kept (What's New p.17).
    layoutTimer_ = new QTimer(this);
    layoutTimer_->setSingleShot(true);
    layoutTimer_->setInterval(500);
    connect(layoutTimer_, &QTimer::timeout, this, &ClipNotesWindow::layoutChanged);
    QHeaderView* header = table_->horizontalHeader();
    connect(header, &QHeaderView::sectionMoved, this, &ClipNotesWindow::layoutTouched);
    connect(header, &QHeaderView::sectionResized, this, &ClipNotesWindow::layoutTouched);
    connect(header, &QHeaderView::sortIndicatorChanged, this, &ClipNotesWindow::layoutTouched);
    connect(table_, &QTableWidget::itemSelectionChanged, this, [this] {
        if (!filling_ && gang_->isChecked()) gangSelection();
    });

    fast_ = new QToolButton(this);
    fast_->setObjectName(QStringLiteral("clipNotesFastMenu"));
    fast_->setText(QStringLiteral("≡"));
    fast_->setToolTip(tr("Timeline Clip Notes Fast Menu"));
    fast_->setPopupMode(QToolButton::InstantPopup);
    fast_->setMenu(new QMenu(fast_));
    connect(fast_->menu(), &QMenu::aboutToShow, this, [this] {
        QMenu* m = fast_->menu();
        m->clear();
        for (QMenu* sub : m->findChildren<QMenu*>(Qt::FindDirectChildrenOnly)) delete sub;
        std::unique_ptr<QMenu> items(fastMenu());
        for (QAction* a : items->actions()) {
            a->setParent(m);
            m->addAction(a);
        }
    });
    // "Click the Gang button at the bottom of the window. It will highlight green when in gang mode"
    // (p.485).
    gang_ = new QToolButton(this);
    gang_->setObjectName(QStringLiteral("clipNotesGang"));
    gang_->setText(tr("Gang"));
    gang_->setCheckable(true);
    gang_->setStyleSheet(QStringLiteral("QToolButton:checked { background-color: #2f8a3c; }"));
    connect(gang_, &QToolButton::toggled, this, [this](bool on) {
        if (on) gangSelection();
    });
    find_ = new QLineEdit(this);
    find_->setObjectName(QStringLiteral("clipNotesFind"));
    find_->setPlaceholderText(tr("Quick Find"));
    find_->setClearButtonEnabled(true);
    connect(find_, &QLineEdit::textChanged, this, &ClipNotesWindow::applyFind);
    auto* bottom = new QHBoxLayout;
    bottom->addWidget(fast_);
    bottom->addWidget(gang_);
    bottom->addWidget(find_, 1);
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(4, 4, 4, 4);
    v->addWidget(table_);
    v->addLayout(bottom);
    resize(640, 300);
    // Only a change of the record sequence refills the rows: the Composer also reports every move of
    // the position.
    connect(&timeline_.composer(), &Composer::changed, this, [this] {
        const model::MonitorState& state = timeline_.composer().state(MonitorId::Record);
        const model::LoadedClip* rec = state.current();
        const QString id = rec ? rec->item.id : QString();
        const QJsonObject composition = rec ? rec->item.composition : QJsonObject();
        if (id != shownId_ || composition != shownComposition_ || state.startFrame() != shownStart_) refresh();
    });
    refresh();
}

// "All the Timeline notes for the selected sequence appear in the window" (p.484): the record
// sequence's segments with a note, with their record timecodes; End is the last frame (the picture
// on p.484: Start + Duration - 1).
void ClipNotesWindow::refresh() {
    filling_ = true;
    QList<model::SegmentRef> selected;
    for (const QModelIndex& i : table_->selectionModel()->selectedRows()) {
        if (const auto ref = segmentAt(i.row())) selected << *ref;
    }
    table_->setSortingEnabled(false);
    table_->clearContents();
    table_->setRowCount(0);
    const model::MonitorState& state = timeline_.composer().state(MonitorId::Record);
    const model::LoadedClip* rec = state.current();
    shownId_ = rec ? rec->item.id : QString();
    shownComposition_ = rec ? rec->item.composition : QJsonObject();
    shownStart_ = state.startFrame();
    if (rec && rec->item.kind == model::BinItemKind::Sequence) {
        const model::Sequence seq = model::Sequence::fromItem(rec->item);
        const TimecodeFormat format = TimecodeFormat::forRate(rec->item.editRate, false);
        auto tc = [&](std::int64_t frame) {
            return QString::fromStdString(Timecode(std::max<std::int64_t>(state.startFrame() + frame, 0), format).toString());
        };
        for (const model::Track& t : seq.tracks()) {
            std::int64_t at = 0;
            for (const model::Segment& s : t.segments) {
                const std::int64_t start = at;
                at += s.length;
                if (s.isFiller() || !s.hasNote()) continue;
                const int row = table_->rowCount();
                table_->insertRow(row);
                auto cell = [&](int column, const QString& text, std::optional<std::int64_t> sortKey = {}) {
                    auto* item = new SortItem(text);
                    if (sortKey) item->setData(kSortRole, static_cast<qlonglong>(*sortKey));
                    if (!isEditableColumn(column)) item->setFlags(item->flags() & ~Qt::ItemIsEditable);
                    table_->setItem(row, column, item);
                    return item;
                };
                QTableWidgetItem* frame = cell(FrameColumn, QString(), start);
                frame->setData(kTrackRole, t.name());
                frame->setData(kStartRole, static_cast<qlonglong>(start));
                if (!table_->isColumnHidden(FrameColumn)) {
                    if (MediaFrames* frames = MediaFrames::instance()) {
                        const auto clip = timeline_.composer().resolve(s.binId, s.clipId);
                        const QSize size(frameHeight_ * 16 / 9, frameHeight_);
                        const QImage image = clip ? frames->thumbnail(*clip, s.sourceIn, size) : QImage();
                        if (!image.isNull()) frame->setData(Qt::DecorationRole, QPixmap::fromImage(image));
                    }
                }
                cell(NameColumn, s.name);
                cell(StartColumn, tc(start), start);
                cell(TrackColumn, t.name(), t.kind == model::TrackKind::Video ? -t.number : 1000 + t.number);
                cell(EndColumn, tc(start + s.length - 1), start + s.length - 1);
                cell(DurationColumn, durationFrames_ ? QString::number(s.length) : state.durationText(s.length), s.length);
                cell(NoteColumn, s.note);
                // Note Color: its name, or the colour itself for one outside the palette, with a swatch.
                cell(NoteColorColumn, model::clipColorName(s.noteColor))->setData(Qt::DecorationRole, noteSwatch(s.noteColor));
                cell(NoteIdColumn, s.noteId);
                cell(NoteTypeColumn, s.noteType);
            }
        }
    }
    table_->setIconSize(QSize(frameHeight_ * 16 / 9, frameHeight_));
    table_->verticalHeader()->setDefaultSectionSize(table_->isColumnHidden(FrameColumn) ? table_->fontMetrics().height() + 6
                                                                                       : frameHeight_ + 4);
    table_->setSortingEnabled(true);
    table_->clearSelection();
    for (int row = 0; row < table_->rowCount(); ++row) {
        if (const auto ref = segmentAt(row); ref && selected.contains(*ref)) {
            table_->selectionModel()->select(table_->model()->index(row, 0),
                                             QItemSelectionModel::Select | QItemSelectionModel::Rows);
        }
    }
    filling_ = false;
    applyFind();
}

std::optional<model::SegmentRef> ClipNotesWindow::segmentAt(int row) const {
    const QTableWidgetItem* item = table_->item(row, FrameColumn);
    if (!item) return std::nullopt;
    return model::SegmentRef{item->data(kTrackRole).toString(), item->data(kStartRole).toLongLong()};
}

// "Right-click the note and select Delete. Or, click to highlight the note and press Delete" (p.484).
void ClipNotesWindow::deleteSelected() {
    const QList<model::SegmentRef> refs = selectedSegments();
    if (!refs.isEmpty()) timeline_.removeClipNotes(refs);
}

QList<model::SegmentRef> ClipNotesWindow::selectedSegments() const {
    QList<model::SegmentRef> refs;
    for (const QModelIndex& i : table_->selectionModel()->selectedRows()) {
        if (const auto ref = segmentAt(i.row())) refs << *ref;
    }
    return refs;
}

bool ClipNotesWindow::setColumnForSelected(int column, const QString& value) {
    const QList<model::SegmentRef> refs = selectedSegments();
    if (refs.isEmpty()) return false;
    const Timeline::ClipNoteField field = column == NoteIdColumn      ? Timeline::ClipNoteField::Id
                                          : column == NoteTypeColumn  ? Timeline::ClipNoteField::Type
                                          : column == NoteColorColumn ? Timeline::ClipNoteField::Color
                                                                      : Timeline::ClipNoteField::Text;
    if (column != NoteColorColumn && !isEditableColumn(column)) return false;
    return timeline_.setClipNoteField(refs, field, column == NoteColorColumn ? value : value.trimmed());
}

// "Set [column] column for selected clips..." asks for the value, starting from the first selected row's.
void ClipNotesWindow::askColumnForSelected(int column) {
    const QModelIndexList rows = table_->selectionModel()->selectedRows();
    const QTableWidgetItem* first = rows.isEmpty() ? nullptr : table_->item(rows.first().row(), column);
    bool ok = false;
    const QString value = QInputDialog::getText(this, tr("Set %1 Column").arg(columnName(column)), columnName(column) + QLatin1Char(':'),
                                                QLineEdit::Normal, first ? first->text() : QString(), &ok);
    if (ok) setColumnForSelected(column, value);
}

void ClipNotesWindow::layoutTouched() {
    if (!restoring_ && layoutTimer_) layoutTimer_->start();
}

QJsonObject ClipNotesWindow::layout() const {
    const QHeaderView* header = table_->horizontalHeader();
    QJsonArray order, hidden, widths;
    for (int visual = 0; visual < ColumnCount; ++visual) order << header->logicalIndex(visual);
    for (int c = 0; c < ColumnCount; ++c) {
        if (table_->isColumnHidden(c)) hidden << c;
        widths << header->sectionSize(c);
    }
    return {{QStringLiteral("order"), order},
            {QStringLiteral("hidden"), hidden},
            {QStringLiteral("widths"), widths},
            {QStringLiteral("sortColumn"), header->sortIndicatorSection()},
            {QStringLiteral("sortDescending"), header->sortIndicatorOrder() == Qt::DescendingOrder},
            {QStringLiteral("frames"), durationFrames_},
            {QStringLiteral("geometry"), QJsonArray{pos().x(), pos().y(), width(), height()}}};
}

void ClipNotesWindow::setLayout(const QJsonObject& layout) {
    if (layout.isEmpty()) return;
    restoring_ = true;
    QHeaderView* header = table_->horizontalHeader();
    const QJsonArray order = layout.value(QStringLiteral("order")).toArray();
    for (int visual = 0; visual < order.size() && visual < ColumnCount; ++visual) {
        const int logical = order.at(visual).toInt(-1);
        if (logical >= 0 && logical < ColumnCount) header->moveSection(header->visualIndex(logical), visual);
    }
    if (layout.contains(QStringLiteral("hidden"))) {
        QList<int> hidden;
        for (const QJsonValue& v : layout.value(QStringLiteral("hidden")).toArray()) hidden << v.toInt();
        for (int c = 0; c < ColumnCount; ++c) table_->setColumnHidden(c, hidden.contains(c));
    }
    const QJsonArray widths = layout.value(QStringLiteral("widths")).toArray();
    for (int c = 0; c < widths.size() && c < ColumnCount; ++c) {
        if (widths.at(c).toInt() > 0) header->resizeSection(c, widths.at(c).toInt());
    }
    const int sort = layout.value(QStringLiteral("sortColumn")).toInt(StartColumn);
    table_->sortByColumn(sort >= 0 && sort < ColumnCount ? sort : StartColumn,
                         layout.value(QStringLiteral("sortDescending")).toBool() ? Qt::DescendingOrder : Qt::AscendingOrder);
    durationFrames_ = layout.value(QStringLiteral("frames")).toBool();
    const QJsonArray g = layout.value(QStringLiteral("geometry")).toArray();
    if (g.size() == 4 && g.at(2).toInt() > 0 && g.at(3).toInt() > 0) {
        move(g.at(0).toInt(), g.at(1).toInt());
        resize(g.at(2).toInt(), g.at(3).toInt());
    }
    refresh();
    restoring_ = false;
}

void ClipNotesWindow::moveEvent(QMoveEvent* event) {
    QWidget::moveEvent(event);
    if (isVisible()) layoutTouched();
}

void ClipNotesWindow::resizeEvent(QResizeEvent* event) {
    QWidget::resizeEvent(event);
    if (isVisible()) layoutTouched();
}

void ClipNotesWindow::setColumnShown(int column, bool shown) {
    if (column < 0 || column >= ColumnCount) return;
    table_->setColumnHidden(column, !shown);
    layoutTouched();
    if (column == FrameColumn) refresh(); // the pictures are made only while the column shows
}

bool ClipNotesWindow::isColumnShown(int column) const {
    return column >= 0 && column < ColumnCount && !table_->isColumnHidden(column);
}

void ClipNotesWindow::setDurationAsFrames(bool frames) {
    durationFrames_ = frames;
    layoutTouched();
    refresh();
}

void ClipNotesWindow::resizeFrames(int steps) {
    frameHeight_ = std::clamp(steps > 0 ? frameHeight_ * 2 : frameHeight_ / 2, 18, 144);
    refresh();
}

// "The tab delimited .txt file is saved to the set location" (p.485). Ours: a heading row first.
bool ClipNotesWindow::exportText(const QString& path) const {
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text)) return false;
    QTextStream out(&file);
    QList<int> columns;
    const QHeaderView* header = table_->horizontalHeader();
    for (int visual = 0; visual < ColumnCount; ++visual) {
        const int c = header->logicalIndex(visual);
        if (c != FrameColumn && !table_->isColumnHidden(c)) columns << c;
    }
    QStringList line;
    for (int c : columns) line << columnName(c);
    out << line.join(QLatin1Char('\t')) << '\n';
    for (int row = 0; row < table_->rowCount(); ++row) {
        if (table_->isRowHidden(row)) continue;
        line.clear();
        for (int c : columns) {
            const QTableWidgetItem* item = table_->item(row, c);
            line << (item ? item->text().simplified() : QString());
        }
        out << line.join(QLatin1Char('\t')) << '\n';
    }
    return out.status() == QTextStream::Ok;
}

// "The window displays any clips that include the text entered in the find field in any column"
// (p.486).
void ClipNotesWindow::applyFind() {
    const QString text = find_ ? find_->text().trimmed() : QString();
    for (int row = 0; row < table_->rowCount(); ++row) {
        bool match = text.isEmpty();
        for (int c = 0; c < ColumnCount && !match; ++c) {
            const QTableWidgetItem* item = table_->item(row, c);
            match = item && item->text().contains(text, Qt::CaseInsensitive);
        }
        table_->setRowHidden(row, !match);
    }
}

// "The corresponding clips are highlighted and selected in the Timeline ... If one clip note is
// selected, the blue bar will move to the beginning of that clip" (p.485).
void ClipNotesWindow::gangSelection() {
    QList<model::SegmentRef> refs;
    for (const QModelIndex& i : table_->selectionModel()->selectedRows()) {
        if (const auto ref = segmentAt(i.row())) refs << *ref;
    }
    if (refs.isEmpty()) return;
    timeline_.setSelection(refs);
    if (refs.size() == 1) {
        Composer& composer = timeline_.composer();
        composer.setActiveMonitor(MonitorId::Record);
        composer.moveTo(MonitorId::Record, refs.first().start);
    }
}

void ClipNotesWindow::chooseColumns() {
    QDialog dialog(this);
    dialog.setObjectName(QStringLiteral("clipNotesColumns"));
    dialog.setWindowTitle(tr("Choose Columns"));
    auto* v = new QVBoxLayout(&dialog);
    QList<QCheckBox*> boxes;
    for (int c = 0; c < ColumnCount; ++c) {
        auto* box = new QCheckBox(columnName(c), &dialog);
        box->setChecked(isColumnShown(c));
        v->addWidget(box);
        boxes << box;
    }
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    v->addWidget(buttons);
    if (dialog.exec() != QDialog::Accepted) return;
    for (int c = 0; c < ColumnCount; ++c) setColumnShown(c, boxes.at(c)->isChecked());
}

// "Select the Font and enter the Font size you want to appear in the Timeline Clip Notes window"
// (p.486).
void ClipNotesWindow::setFont() {
    bool ok = false;
    const QFont font = QFontDialog::getFont(&ok, table_->font(), this, tr("Set Font"));
    if (!ok) return;
    table_->setFont(font);
    refresh();
}

QMenu* ClipNotesWindow::fastMenu() {
    auto* menu = new QMenu(this);
    connect(menu->addAction(tr("Choose Columns...")), &QAction::triggered, this, &ClipNotesWindow::chooseColumns);
    QAction* frames = menu->addAction(tr("Show as Frames"));
    frames->setCheckable(true);
    frames->setChecked(durationFrames_);
    connect(frames, &QAction::triggered, this, [this] { setDurationAsFrames(true); });
    QAction* timecode = menu->addAction(tr("Show as Timecode"));
    timecode->setCheckable(true);
    timecode->setChecked(!durationFrames_);
    connect(timecode, &QAction::triggered, this, [this] { setDurationAsFrames(false); });
    menu->addSeparator();
    QAction* enlarge = menu->addAction(tr("Enlarge Frame"));
    enlarge->setEnabled(isColumnShown(FrameColumn));
    connect(enlarge, &QAction::triggered, this, [this] { resizeFrames(1); });
    QAction* reduce = menu->addAction(tr("Reduce Frame"));
    reduce->setEnabled(isColumnShown(FrameColumn));
    connect(reduce, &QAction::triggered, this, [this] { resizeFrames(-1); });
    menu->addSeparator();
    connect(menu->addAction(tr("Export to Text...")), &QAction::triggered, this, [this] {
        const QString path = QFileDialog::getSaveFileName(this, tr("Export to Text"), QString(), tr("Text (*.txt)"));
        if (!path.isEmpty()) exportText(path.endsWith(QLatin1String(".txt"), Qt::CaseInsensitive) ? path : path + QStringLiteral(".txt"));
    });
    connect(menu->addAction(tr("Set Font...")), &QAction::triggered, this, &ClipNotesWindow::setFont);
    return menu;
}

QMenu* ClipNotesWindow::contextMenu(int row) {
    QMenu* menu = fastMenu();
    QAction* first = menu->actions().value(0);
    const bool onRow = row >= 0 && row < table_->rowCount();
    // The menu works on the selected rows, the right-clicked one first selected if it is not.
    auto selectRow = [this, row] {
        if (row >= 0 && !table_->selectionModel()->isRowSelected(row, {})) table_->selectRow(row);
    };
    QAction* del = new QAction(tr("Delete"), menu);
    del->setEnabled(onRow);
    connect(del, &QAction::triggered, this, [this, selectRow] {
        selectRow();
        deleteSelected();
    });
    menu->insertAction(first, del);
    // "Set [column] column for selected clips..." and the Note Color submenu (What's New 2026.12 p.16).
    for (int column : {NoteIdColumn, NoteTypeColumn, NoteColumn}) {
        auto* set = new QAction(tr("Set %1 column for selected clips...").arg(columnName(column)), menu);
        set->setObjectName(QStringLiteral("setColumn%1").arg(column));
        set->setEnabled(onRow);
        connect(set, &QAction::triggered, this, [this, selectRow, column] {
            selectRow();
            askColumnForSelected(column);
        });
        menu->insertAction(first, set);
    }
    auto* colors = new QMenu(columnName(NoteColorColumn), menu);
    colors->setObjectName(QStringLiteral("noteColorMenu"));
    colors->setEnabled(onRow);
    auto addColor = [&](const QString& name, const QString& hex) {
        QAction* a = colors->addAction(noteSwatch(hex), name);
        a->setObjectName(QStringLiteral("noteColor:") + (hex.isEmpty() ? QStringLiteral("none") : hex));
        connect(a, &QAction::triggered, this, [this, selectRow, hex] {
            selectRow();
            setColumnForSelected(NoteColorColumn, hex);
        });
    };
    addColor(tr("None"), QString());
    for (const model::ClipColor& c : model::clipColors()) addColor(c.name, c.hex);
    menu->insertMenu(first, colors);
    menu->insertSeparator(first);
    return menu;
}

void ClipNotesWindow::keyPressEvent(QKeyEvent* event) {
    if (event->key() == Qt::Key_Delete || event->key() == Qt::Key_Backspace) {
        deleteSelected();
        return;
    }
    QWidget::keyPressEvent(event);
}

} // namespace lumenis::ui
