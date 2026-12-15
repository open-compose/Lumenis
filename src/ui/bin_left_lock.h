#pragma once

// The Bin Left Lock (2026.12 Editing Guide p.272-273; Phase 15.1a; docs/spec/bin-settings.md "Bin Left Lock"): in a
// bin's Text view the columns up to the lock stay in place while the others scroll under them. Qt's table has no
// frozen columns, so this lays a second table over the left of the bin's table, as Qt's own "frozen column" example
// does: the same model, selection model and delegate, its own columns hidden past the lock, its widths and vertical
// scrolling kept in step with the bin's table. When the bin's table is scrolled fully left the two show the same
// cells, so nothing moves when the lock appears. A handle at the lock's right edge drags it to another column's edge.
// Private to BinView (bin_view.cpp, bin_left_lock.cpp).

#include "lumenis/ui/bin_view.h"

#include <QObject>

#include <functional>

class QTableView;
class QWidget;

namespace lumenis::ui {

class BinView::LeftLock : public QObject {
public:
    // Lays the locked table over `table`, a child of it, hidden until apply() shows it.
    explicit LeftLock(QTableView* table);

    // Shows the columns up to logical column `last` (the icon column is 0, Name 1) locked; a negative `last` hides
    // the lock. Also takes the table's current widths, font, palette and row height.
    void apply(int last);
    int last() const { return last_; }
    QTableView* locked() const { return locked_; }
    QWidget* handle() const { return handle_; }

    // Called with the logical column whose right edge the handle was dropped at.
    std::function<void(int logical)> moved;

    // The column of the bin's table whose right edge, laid out from the table's left with no scrolling, is nearest
    // `x` (in the table's own coordinates); never left of Name.
    int columnAtEdge(int x) const;
    // Places the locked table and the handle again (the table was resized or its header changed).
    void place();

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    int lockedWidth() const;

    QTableView* table_;
    QWidget* viewport_ = nullptr;
    QTableView* locked_;
    QWidget* handle_;
    int last_ = -1;
    bool syncing_ = false;
};

} // namespace lumenis::ui
