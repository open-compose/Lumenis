// The Custom Media Paths window (lumenis/ui/custom_media_paths_dialog.h): the text at the top, the table and the row of
// buttons, laid out as the picture on What's New 2026.12 p.8.
#include "lumenis/ui/custom_media_paths_dialog.h"

#include "lumenis/ui/theme.h"
#include "lumenis/ui/tool_windows.h"

#include <QDir>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QPushButton>
#include <QTableWidget>
#include <QVBoxLayout>

namespace lumenis::ui {

CustomMediaPathsDialog::CustomMediaPathsDialog(const QList<media::CustomMediaPath>& paths, QWidget* parent)
    : QDialog(parent), paths_(paths) {
    setObjectName(QStringLiteral("customMediaPathsDialog"));
    setWindowTitle(tr("Custom Media Paths"));
    auto* v = new QVBoxLayout(this);
    auto* text = new QLabel(tr("The application searches these folders for managed media files, in addition to the top level of each drive. "
                               "Each folder appears as its own drive in media creation target menus when you can write to it.\n"
                               "The list is saved with the project via the Media Creation Settings."),
                            this);
    text->setWordWrap(true);
    v->addWidget(text);
    table_ = new QTableWidget(0, ColumnCount, this);
    table_->setObjectName(QStringLiteral("customMediaPathsTable"));
    table_->setAccessibleName(tr("Custom media paths")); // screen readers (10.3)
    table_->setHorizontalHeaderLabels({tr("Name"), tr("Folder"), tr("Status")});
    table_->setSelectionBehavior(QAbstractItemView::SelectRows);
    table_->setSelectionMode(QAbstractItemView::SingleSelection);
    table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table_->verticalHeader()->hide();
    table_->verticalHeader()->setDefaultSectionSize(rowHeightFor(table_->fontMetrics()));
    table_->horizontalHeader()->setSectionResizeMode(FolderColumn, QHeaderView::Stretch);
    v->addWidget(table_, 1);
    auto* row = new QHBoxLayout;
    auto button = [&](const QString& label, const char* name) {
        auto* b = new QPushButton(label, this);
        b->setObjectName(QLatin1String(name));
        b->setAutoDefault(false);
        row->addWidget(b);
        return b;
    };
    connect(button(tr("Add..."), "addPath"), &QPushButton::clicked, this, &CustomMediaPathsDialog::add);
    remove_ = button(tr("Remove"), "removePath");
    connect(remove_, &QPushButton::clicked, this, &CustomMediaPathsDialog::removeSelected);
    connect(button(tr("Rescan"), "rescanPath"), &QPushButton::clicked, this, &CustomMediaPathsDialog::rescan);
    connect(button(tr("Rescan All Drives"), "rescanAllDrives"), &QPushButton::clicked, this, &CustomMediaPathsDialog::rescanAll);
    row->addStretch(1);
    connect(button(tr("Close"), "closePaths"), &QPushButton::clicked, this, &QDialog::accept);
    v->addLayout(row);
    connect(table_, &QTableWidget::itemSelectionChanged, this, [this] { remove_->setEnabled(!table_->selectedItems().isEmpty()); });
    fill();
    resize(760, 360);
}

QString CustomMediaPathsDialog::statusText(media::CustomPathStatus status) {
    switch (status) {
    case media::CustomPathStatus::Online: return tr("Online");
    case media::CustomPathStatus::OnlineReadOnly: return tr("Online (read only)");
    case media::CustomPathStatus::Offline: return tr("Offline");
    case media::CustomPathStatus::OtherPlatform: return tr("Offline (other platform)");
    }
    return {};
}

void CustomMediaPathsDialog::fill() {
    const int selected = table_->currentRow();
    table_->setRowCount(static_cast<int>(paths_.size()));
    for (int r = 0; r < paths_.size(); ++r) {
        const media::CustomMediaPath& p = paths_.at(r);
        table_->setItem(r, NameColumn, new QTableWidgetItem(p.name));
        table_->setItem(r, FolderColumn, new QTableWidgetItem(QDir::toNativeSeparators(p.folder)));
        table_->setItem(r, StatusColumn, new QTableWidgetItem(statusText(media::customPathStatus(p))));
    }
    if (selected >= 0 && selected < table_->rowCount()) table_->selectRow(selected);
    remove_->setEnabled(!table_->selectedItems().isEmpty());
}

bool CustomMediaPathsDialog::add() {
    const QString folder = chooser_ ? chooser_() : QFileDialog::getExistingDirectory(this, tr("Select Folder"));
    if (folder.isEmpty()) return false;
    return addFolder(folder);
}

bool CustomMediaPathsDialog::addFolder(const QString& folder) {
    QString other;
    const media::CustomPathRefusal refusal = media::customPathRefusal(folder, paths_, &other);
    if (refusal != media::CustomPathRefusal::None) {
        using R = media::CustomPathRefusal;
        const QString why = refusal == R::NotAFolder         ? tr("It is not a folder on a local drive or mounted volume.")
                            : refusal == R::DriveRoot        ? tr("It is the root of a drive.")
                            : refusal == R::InsideMediaFiles ? tr("It is inside a media files folder.")
                            : refusal == R::AlreadyAdded     ? tr("It is already a custom media path.")
                            : refusal == R::InsidePath       ? tr("It is inside the custom media path %1.").arg(QDir::toNativeSeparators(other))
                                                             : tr("It contains the custom media path %1.").arg(QDir::toNativeSeparators(other));
        reportFailure(this, tr("Custom Media Paths: %1 cannot be added. %2").arg(QDir::toNativeSeparators(folder), why));
        return false;
    }
    paths_ << media::makeCustomMediaPath(folder);
    fill();
    table_->selectRow(static_cast<int>(paths_.size()) - 1);
    emit pathsChanged(paths_);
    return true;
}

bool CustomMediaPathsDialog::removeSelected() {
    const int r = table_->currentRow();
    if (r < 0 || r >= paths_.size() || table_->selectedItems().isEmpty()) return false;
    paths_.removeAt(r);
    fill();
    emit pathsChanged(paths_);
    return true;
}

void CustomMediaPathsDialog::rescan() {
    const int r = table_->currentRow();
    if (r < 0 || r >= paths_.size()) return;
    table_->item(r, StatusColumn)->setText(statusText(media::customPathStatus(paths_.at(r))));
}

void CustomMediaPathsDialog::rescanAll() {
    fill();
    emit rescanAllRequested();
}

} // namespace lumenis::ui
