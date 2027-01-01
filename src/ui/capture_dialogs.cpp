// The Batch Capture and Decompose dialog boxes (lumenis/ui/capture_dialogs.h).
#include "lumenis/ui/capture_dialogs.h"

#include <QCheckBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QRadioButton>
#include <QSpinBox>
#include <QVBoxLayout>

namespace lumenis::ui {

namespace {
QSpinBox* handleBox() {
    auto* box = new QSpinBox;
    box->setRange(0, 9999);
    box->setSuffix(QObject::tr(" frames"));
    box->setAccessibleName(QObject::tr("Handle Length"));
    return box;
}
QDialogButtonBox* okCancel(QDialog* dialog) {
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    QObject::connect(buttons, &QDialogButtonBox::accepted, dialog, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::reject);
    return buttons;
}
} // namespace

BatchCaptureDialog::BatchCaptureDialog(bool sequences, QWidget* parent) : QDialog(parent) {
    setWindowTitle(tr("Batch Capture"));
    auto* layout = new QVBoxLayout(this);
    offline_ = new QCheckBox(tr("Offline media only"));
    groups_ = new QCheckBox(tr("All clips in a group edit"));
    layout->addWidget(offline_);
    layout->addWidget(groups_);
    auto* form = new QFormLayout;
    handles_ = handleBox();
    form->addRow(tr("Handle Length:"), handles_);
    layout->addLayout(form);
    handles_->setVisible(sequences);
    form->labelForField(handles_)->setVisible(sequences);
    extend_ = new QCheckBox(tr("Extend handles beyond master clip edges"));
    layout->addWidget(extend_);
    layout->addWidget(okCancel(this));
    setOptions({});
}

BatchCaptureDialog::Options BatchCaptureDialog::options() const {
    return {offline_->isChecked(), groups_->isChecked(), handles_->value(), extend_->isChecked()};
}

void BatchCaptureDialog::setOptions(const Options& o) {
    offline_->setChecked(o.offlineOnly);
    groups_->setChecked(o.groupEdits);
    handles_->setValue(o.handles);
    extend_->setChecked(o.extend);
}

DecomposeDialog::DecomposeDialog(QWidget* parent) : QDialog(parent) {
    setWindowTitle(tr("Decompose"));
    auto* layout = new QVBoxLayout(this);
    offline_ = new QCheckBox(tr("Offline media only"));
    layout->addWidget(offline_);
    captured_ = new QRadioButton(tr("Captured clips only"));
    imported_ = new QRadioButton(tr("Imported clips only"));
    both_ = new QRadioButton(tr("Captured and imported clips"));
    layout->addWidget(captured_);
    layout->addWidget(imported_);
    layout->addWidget(both_);
    auto* form = new QFormLayout;
    handles_ = handleBox();
    form->addRow(tr("Handle Length:"), handles_);
    layout->addLayout(form);
    extend_ = new QCheckBox(tr("Extend handles beyond master clip edges"));
    layout->addWidget(extend_);
    newSequence_ = new QCheckBox(tr("Create New Sequence"));
    layout->addWidget(newSequence_);
    layout->addWidget(okCancel(this));
    setOptions({});
}

DecomposeDialog::Options DecomposeDialog::options() const {
    Options o;
    o.decompose.offlineOnly = offline_->isChecked();
    o.decompose.sources = captured_->isChecked() ? model::DecomposeOptions::Sources::Captured
                          : imported_->isChecked() ? model::DecomposeOptions::Sources::Imported
                                                   : model::DecomposeOptions::Sources::Both;
    o.decompose.handles = handles_->value();
    o.decompose.extend = extend_->isChecked();
    o.newSequence = newSequence_->isChecked();
    return o;
}

void DecomposeDialog::setOptions(const Options& o) {
    offline_->setChecked(o.decompose.offlineOnly);
    captured_->setChecked(o.decompose.sources == model::DecomposeOptions::Sources::Captured);
    imported_->setChecked(o.decompose.sources == model::DecomposeOptions::Sources::Imported);
    both_->setChecked(o.decompose.sources == model::DecomposeOptions::Sources::Both);
    handles_->setValue(o.decompose.handles);
    extend_->setChecked(o.decompose.extend);
    newSequence_->setChecked(o.newSequence);
}

} // namespace lumenis::ui
