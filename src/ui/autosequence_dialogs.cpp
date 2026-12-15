// The AutoSequence and Spot to Timecode dialogs (lumenis/ui/autosequence_dialogs.h): the options in What's New 2026.12
// p.14-15's order, each menu beside its button and dimmed unless the button is chosen.
#include "lumenis/ui/autosequence_dialogs.h"

#include "lumenis/ui/translation.h"

#include <QButtonGroup>
#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QRadioButton>
#include <QVBoxLayout>

namespace lumenis::ui {

namespace {

// The Other TC menu: "Auxiliary TC1 through Auxiliary TC5, Aux TC 24, Film TC, or Sound TC", shown as the bin's headings.
QComboBox* otherTimecodeMenu(QWidget* parent) {
    auto* menu = new QComboBox(parent);
    menu->setObjectName(QStringLiteral("otherTcMenu"));
    for (const QString& h : model::otherTimecodeHeadings()) menu->addItem(translatedResource("binColumns", h), h);
    return menu;
}

QHBoxLayout* row(QWidget* button, QWidget* menu) {
    auto* r = new QHBoxLayout;
    r->addWidget(button);
    r->addWidget(menu);
    r->addStretch();
    QObject::connect(qobject_cast<QRadioButton*>(button), &QRadioButton::toggled, menu, &QWidget::setEnabled);
    menu->setEnabled(false);
    return r;
}

void selectData(QComboBox* menu, const QString& value) {
    const int i = menu->findData(value);
    if (i >= 0) menu->setCurrentIndex(i);
}

QDialogButtonBox* okCancel(QDialog* dialog) {
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, dialog);
    QObject::connect(buttons, &QDialogButtonBox::accepted, dialog, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::reject);
    return buttons;
}

} // namespace

AutoSequenceDialog::AutoSequenceDialog(QWidget* parent) : QDialog(parent) {
    setWindowTitle(tr("AutoSequence"));
    setObjectName(QStringLiteral("autoSequenceDialog"));
    auto* layout = new QVBoxLayout(this);
    auto* box = new QGroupBox(tr("Sequence Clips Using"), this);
    auto* inner = new QVBoxLayout(box);
    auto* group = new QButtonGroup(this);
    start_ = new QRadioButton(tr("Start Timecode"), box);
    start_->setObjectName(QStringLiteral("startTimecode"));
    other_ = new QRadioButton(tr("Other TC"), box);
    other_->setObjectName(QStringLiteral("otherTc"));
    sequenced_ = new QRadioButton(tr("Sequenced"), box);
    sequenced_->setObjectName(QStringLiteral("sequenced"));
    for (QRadioButton* b : {start_, other_, sequenced_}) group->addButton(b);
    otherMenu_ = otherTimecodeMenu(box);
    orderMenu_ = new QComboBox(box);
    orderMenu_->setObjectName(QStringLiteral("orderMenu"));
    // "Current sort order, Name Ascending, or Name Descending" (What's New 2026.12 p.15).
    orderMenu_->addItem(tr("Current sort order"), static_cast<int>(model::AutoSequenceOptions::Order::Current));
    orderMenu_->addItem(tr("Name Ascending"), static_cast<int>(model::AutoSequenceOptions::Order::NameAscending));
    orderMenu_->addItem(tr("Name Descending"), static_cast<int>(model::AutoSequenceOptions::Order::NameDescending));
    inner->addWidget(start_);
    inner->addLayout(row(other_, otherMenu_));
    inner->addLayout(row(sequenced_, orderMenu_));
    layout->addWidget(box);
    camera_ = new QCheckBox(tr("Separate by Camera"), this);
    camera_->setObjectName(QStringLiteral("separateByCamera"));
    layout->addWidget(camera_);
    layout->addWidget(okCancel(this));
    setOptions({});
}

model::AutoSequenceOptions AutoSequenceDialog::options() const {
    model::AutoSequenceOptions o;
    o.placeBy = other_->isChecked()       ? model::AutoSequenceOptions::Using::OtherTimecode
                : sequenced_->isChecked() ? model::AutoSequenceOptions::Using::Sequenced
                                          : model::AutoSequenceOptions::Using::StartTimecode;
    o.otherTimecode = otherMenu_->currentData().toString();
    o.order = static_cast<model::AutoSequenceOptions::Order>(orderMenu_->currentData().toInt());
    o.separateByCamera = camera_->isChecked();
    return o;
}

void AutoSequenceDialog::setOptions(const model::AutoSequenceOptions& options) {
    using Using = model::AutoSequenceOptions::Using;
    (options.placeBy == Using::OtherTimecode ? other_ : options.placeBy == Using::Sequenced ? sequenced_ : start_)->setChecked(true);
    selectData(otherMenu_, options.otherTimecode);
    const int order = orderMenu_->findData(static_cast<int>(options.order));
    if (order >= 0) orderMenu_->setCurrentIndex(order);
    camera_->setChecked(options.separateByCamera);
}

SpotToTimecodeDialog::SpotToTimecodeDialog(QWidget* parent) : QDialog(parent) {
    setWindowTitle(tr("Spot to Timecode"));
    setObjectName(QStringLiteral("spotToTimecodeDialog"));
    auto* layout = new QVBoxLayout(this);
    auto* box = new QGroupBox(tr("Spot Clips Using"), this);
    auto* inner = new QVBoxLayout(box);
    auto* group = new QButtonGroup(this);
    start_ = new QRadioButton(tr("Start Timecode"), box);
    start_->setObjectName(QStringLiteral("startTimecode"));
    other_ = new QRadioButton(tr("Other TC"), box);
    other_->setObjectName(QStringLiteral("otherTc"));
    group->addButton(start_);
    group->addButton(other_);
    otherMenu_ = otherTimecodeMenu(box);
    inner->addWidget(start_);
    inner->addLayout(row(other_, otherMenu_));
    layout->addWidget(box);
    camera_ = new QCheckBox(tr("Separate by Camera"), this);
    camera_->setObjectName(QStringLiteral("separateByCamera"));
    layout->addWidget(camera_);
    newTracks_ = new QCheckBox(tr("Create New Tracks"), this);
    newTracks_->setObjectName(QStringLiteral("createNewTracks"));
    layout->addWidget(newTracks_);
    layout->addWidget(okCancel(this));
    // "By default, Start Timecode and Separate by Camera are selected, and Create New Tracks is not selected."
    setOptions({});
}

model::SpotOptions SpotToTimecodeDialog::options() const {
    model::SpotOptions o;
    o.timecode = other_->isChecked() ? otherMenu_->currentData().toString() : QStringLiteral("Start");
    o.separateByCamera = camera_->isChecked();
    o.newTracks = newTracks_->isChecked();
    return o;
}

void SpotToTimecodeDialog::setOptions(const model::SpotOptions& options) {
    const bool other = options.timecode != QLatin1String("Start");
    (other ? other_ : start_)->setChecked(true);
    if (other) selectData(otherMenu_, options.timecode);
    camera_->setChecked(options.separateByCamera);
    newTracks_->setChecked(options.newTracks);
}

} // namespace lumenis::ui
