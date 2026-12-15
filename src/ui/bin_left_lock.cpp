// The Bin Left Lock and the bin's waveform thumbnail switches (2026.12 Editing Guide p.252-255, p.272-273; Phase 15.1;
// docs/spec/bin-settings.md). BinView::LeftLock (bin_left_lock.h) lays a second table over the locked columns of the
// bin's Text view; the BinView members below show, hide and move the lock and turn the thumbnails on and off, each
// through the bin's display so it is saved with the bin and undone with it.

#include "bin_left_lock.h"

#include <QApplication>
#include <QEvent>
#include <QHeaderView>
#include <QMouseEvent>
#include <QPainter>
#include <QScrollBar>
#include <QTableView>

#include <algorithm>
#include <cstdlib>

namespace lumenis::ui {

namespace {

// The handle's width: a grip a few pixels wide, as a column divider is.
constexpr int kHandleWidth = 5;

// The lock's handle: a bar at the locked columns' right edge, over the heading row and the rows, dragged along the
// headings to another column's edge. Drawn in the palette's highlight colour so it reads as the lock, not a divider.
class LockHandle : public QWidget {
public:
    LockHandle(BinView::LeftLock& lock, QWidget* parent) : QWidget(parent), lock_(lock) {
        setObjectName(QStringLiteral("binLeftLockHandle"));
        setCursor(Qt::SplitHCursor);
        setToolTip(QObject::tr("Bin Left Lock: drag to lock more or fewer columns"));
        setAccessibleName(QObject::tr("Bin Left Lock"));
    }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        const QColor c = palette().color(QPalette::Highlight);
        p.fillRect(QRect(width() / 2 - 1, 0, 2, height()), c);
        // A grip in the heading row.
        p.fillRect(QRect(0, 2, width(), 12), c);
    }
    void mousePressEvent(QMouseEvent* e) override {
        if (e->button() == Qt::LeftButton) dragging_ = true;
    }
    void mouseMoveEvent(QMouseEvent* e) override {
        if (!dragging_) return;
        // Follows the pointer while dragged; snaps to a column's edge when dropped.
        const int x = mapToParent(e->position().toPoint()).x();
        move(std::max(0, x - width() / 2), y());
    }
    void mouseReleaseEvent(QMouseEvent* e) override {
        if (!dragging_) return;
        dragging_ = false;
        const int column = lock_.columnAtEdge(mapToParent(e->position().toPoint()).x());
        if (lock_.moved && column != lock_.last()) {
            lock_.moved(column);
        } else {
            lock_.place();
        }
    }

private:
    BinView::LeftLock& lock_;
    bool dragging_ = false;
};

} // namespace

BinView::LeftLock::LeftLock(QTableView* table) : QObject(table), table_(table) {
    locked_ = new QTableView(table);
    locked_->setObjectName(QStringLiteral("binLockedTable"));
    locked_->setAccessibleName(tr("Locked bin columns")); // screen readers (10.3)
    // The row height before the model: changing it on a header of 10,000 rows costs as much as the rest of opening the
    // bin (lumenis_bench bin_show_10k). apply() changes it only when the bin's font needs taller rows.
    locked_->verticalHeader()->setDefaultSectionSize(table->verticalHeader()->defaultSectionSize());
    locked_->setModel(table->model());
    locked_->setSelectionModel(table->selectionModel());
    locked_->setItemDelegate(table->itemDelegate());
    locked_->setSelectionBehavior(table->selectionBehavior());
    locked_->setSelectionMode(table->selectionMode());
    locked_->setEditTriggers(table->editTriggers());
    locked_->setShowGrid(false);
    locked_->setWordWrap(false);
    locked_->setIconSize(table->iconSize());
    locked_->verticalHeader()->hide();
    locked_->setFrameShape(QFrame::NoFrame);
    locked_->setFocusPolicy(Qt::StrongFocus);
    locked_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    locked_->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    locked_->setVerticalScrollMode(table->verticalScrollMode());
    locked_->setContextMenuPolicy(Qt::CustomContextMenu);
    locked_->setDragEnabled(table->dragEnabled());
    locked_->setDragDropMode(table->dragDropMode());
    locked_->setDefaultDropAction(table->defaultDropAction());
    locked_->setDropIndicatorShown(false);
    QHeaderView* header = locked_->horizontalHeader();
    // Headings are moved in the bin's own header only: a heading dragged across the lock would leave the two out of
    // step (ours).
    header->setSectionsMovable(false);
    header->setSectionsClickable(true);
    header->setHighlightSections(false);
    header->setStretchLastSection(false);
    header->setDefaultAlignment(table->horizontalHeader()->defaultAlignment());
    header->setContextMenuPolicy(Qt::CustomContextMenu);
    locked_->hide();

    handle_ = new LockHandle(*this, table);
    handle_->hide();

    // Widths changed in either table change the other's; scrolling either scrolls both.
    connect(table->horizontalHeader(), &QHeaderView::sectionResized, this, [this](int logical, int, int size) {
        if (syncing_) return;
        syncing_ = true;
        if (locked_->columnWidth(logical) != size) locked_->setColumnWidth(logical, size);
        syncing_ = false;
        place();
    });
    connect(header, &QHeaderView::sectionResized, this, [this](int logical, int, int size) {
        if (syncing_ || last_ < 0 || logical > last_) return;
        syncing_ = true;
        if (table_->columnWidth(logical) != size) table_->setColumnWidth(logical, size);
        syncing_ = false;
        place();
    });
    connect(locked_->verticalScrollBar(), &QScrollBar::valueChanged, table->verticalScrollBar(), &QScrollBar::setValue);
    connect(table->verticalScrollBar(), &QScrollBar::valueChanged, locked_->verticalScrollBar(), &QScrollBar::setValue);
    connect(table->horizontalHeader(), &QHeaderView::geometriesChanged, this, &LeftLock::place);
    viewport_ = table->viewport();
    table->installEventFilter(this);
    viewport_->installEventFilter(this);
}

void BinView::LeftLock::apply(int last) {
    last_ = last;
    if (last < 0) {
        locked_->hide();
        handle_->hide();
        return;
    }
    const int rowHeight = table_->verticalHeader()->defaultSectionSize();
    syncing_ = true;
    QHeaderView* header = locked_->horizontalHeader();
    const QHeaderView* own = table_->horizontalHeader();
    const int count = table_->model() ? table_->model()->columnCount() : 0;
    // Only what differs is set: each change lays the table out again.
    for (int c = 0; c < count; ++c) {
        const bool hidden = c > last || table_->isColumnHidden(c);
        if (locked_->isColumnHidden(c) != hidden) locked_->setColumnHidden(c, hidden);
        if (hidden) continue;
        if (locked_->columnWidth(c) != table_->columnWidth(c)) locked_->setColumnWidth(c, table_->columnWidth(c));
        if (header->sectionResizeMode(c) != own->sectionResizeMode(c)) header->setSectionResizeMode(c, own->sectionResizeMode(c));
    }
    syncing_ = false;
    if (locked_->font() != table_->font()) locked_->setFont(table_->font());
    if (locked_->palette() != table_->palette()) locked_->setPalette(table_->palette());
    if (locked_->verticalHeader()->defaultSectionSize() != rowHeight) locked_->verticalHeader()->setDefaultSectionSize(rowHeight);
    locked_->verticalScrollBar()->setValue(table_->verticalScrollBar()->value());
    locked_->show();
    handle_->show();
    place();
}

int BinView::LeftLock::lockedWidth() const {
    int width = 0;
    for (int c = 0; c <= last_; ++c) {
        if (!table_->isColumnHidden(c)) width += table_->columnWidth(c);
    }
    return width;
}

void BinView::LeftLock::place() {
    if (last_ < 0) return;
    const int frame = table_->frameWidth();
    const int headerHeight = table_->horizontalHeader()->height();
    // Never wider than the space for the rows, so the other columns can always be scrolled to.
    const int width = std::min(lockedWidth(), std::max(0, table_->viewport()->width() - kHandleWidth));
    locked_->horizontalHeader()->setFixedHeight(headerHeight);
    locked_->setGeometry(frame + table_->verticalHeader()->width(), frame, width, table_->viewport()->height() + headerHeight);
    handle_->setGeometry(locked_->geometry().right() + 1 - kHandleWidth / 2, frame, kHandleWidth, locked_->height());
    handle_->raise();
}

int BinView::LeftLock::columnAtEdge(int x) const {
    const QHeaderView* header = table_->horizontalHeader();
    const int left = table_->frameWidth() + table_->verticalHeader()->width();
    int best = BinItemModel::kNameColumn;
    int bestDistance = -1;
    for (int c = BinItemModel::kNameColumn; c < header->count(); ++c) {
        if (table_->isColumnHidden(c)) continue;
        // Laid out from the left as the locked table lays them out, not where the scrolled table shows them.
        const int edge = left + header->sectionPosition(c) + header->sectionSize(c);
        const int distance = std::abs(edge - x);
        if (bestDistance < 0 || distance < bestDistance) {
            best = c;
            bestDistance = distance;
        }
    }
    return best;
}

bool BinView::LeftLock::eventFilter(QObject* watched, QEvent* event) {
    // The viewport kept from the start: events still arrive while the table is being taken down, when its own
    // members can no longer be called.
    if (event->type() == QEvent::Resize && (watched == table_ || watched == viewport_)) place();
    return QObject::eventFilter(watched, event);
}

// ---------------------------------------------------------------- BinView: the lock and the thumbnails

bool BinView::binShowsLeftLock() const { return document_.bin().display.leftLock; }

bool BinView::leftLockShown() const {
    return document_.bin().display.mode == model::BinViewMode::Text &&
           BinAppearance::current().leftLock.value_or(document_.bin().display.leftLock);
}

void BinView::setLeftLockShown(bool shown) {
    model::BinDisplay d = document_.bin().display;
    if (d.leftLock == shown) return;
    d.leftLock = shown;
    document_.setDisplay(d);
}

QString BinView::leftLockAfter() const {
    const QString& after = document_.bin().display.leftLockAfter;
    return model_->columnOf(after) >= BinItemModel::kNameColumn ? after : QStringLiteral("Name");
}

void BinView::setLeftLockAfter(const QString& heading) {
    model::BinDisplay d = document_.bin().display;
    if (d.leftLockAfter == heading || model_->columnOf(heading) < BinItemModel::kNameColumn) return;
    d.leftLockAfter = heading;
    document_.setDisplay(d);
}

QTableView* BinView::lockedTable() const {
    return leftLock_ && leftLock_->last() >= 0 ? leftLock_->locked() : nullptr;
}

bool BinView::binShowsWaveformThumbnails() const { return document_.bin().display.waveformThumbnails; }

bool BinView::waveformThumbnailsShown() const {
    return BinAppearance::current().waveformThumbnails.value_or(document_.bin().display.waveformThumbnails);
}

void BinView::setWaveformThumbnailsShown(bool shown) {
    model::BinDisplay d = document_.bin().display;
    if (d.waveformThumbnails == shown) return;
    d.waveformThumbnails = shown;
    document_.setDisplay(d);
    waveformsReady();
}

} // namespace lumenis::ui
