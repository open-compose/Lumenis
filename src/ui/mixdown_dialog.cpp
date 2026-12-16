#include "lumenis/ui/mixdown_dialog.h"

#include "lumenis/media/managed.h"

#include <QButtonGroup>
#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QRadioButton>
#include <QVBoxLayout>

// The Audio Mixdown dialog box (mixdown_dialog.h). Formats are ids in a button group: the
// media::MixdownFormat values.
namespace lumenis::ui {

AudioMixdownDialog::AudioMixdownDialog(const Setup& setup, QWidget* parent) : QDialog(parent), setup_(setup) {
    setObjectName(QStringLiteral("audioMixdownDialog"));
    setWindowTitle(tr("Audio Mixdown"));

    // "The Source Tracks area lists the source audio tracks and the Range area lists the start and
    // end timecodes" (p.732).
    auto* source = new QGroupBox(tr("Source Tracks"), this);
    auto* sourceLabel = new QLabel(setup.sourceTracks.join(QStringLiteral(", ")), source);
    sourceLabel->setObjectName(QStringLiteral("mixdownSourceTracks"));
    (new QVBoxLayout(source))->addWidget(sourceLabel);
    auto* range = new QGroupBox(tr("Range"), this);
    auto* rangeLabel = new QLabel(tr("%1 to %2").arg(setup.rangeStart, setup.rangeEnd), range);
    rangeLabel->setObjectName(QStringLiteral("mixdownRange"));
    (new QVBoxLayout(range))->addWidget(rangeLabel);

    // "Select Mono, Dual Mono, Stereo, 5.1, or 7.1 and select the target track" (p.732).
    auto* output = new QGroupBox(tr("Mixdown"), this);
    auto* outputLayout = new QVBoxLayout(output);
    auto* buttons = new QHBoxLayout;
    formats_ = new QButtonGroup(this);
    const QList<QPair<QString, int>> kinds{{tr("Mono"), static_cast<int>(media::MixdownFormat::Mono)},
                                           {tr("Dual Mono"), static_cast<int>(media::MixdownFormat::DualMono)},
                                           {tr("Stereo"), static_cast<int>(media::MixdownFormat::Stereo)},
                                           {tr("5.1"), static_cast<int>(media::MixdownFormat::Surround51)},
                                           {tr("7.1"), static_cast<int>(media::MixdownFormat::Surround71)},
                                           // "The Audio Mixdown ... dialogs now include an Adaptive option" (What's
                                           // New 2026.12 p.6).
                                           {tr("Adaptive"), static_cast<int>(media::MixdownFormat::Adaptive)}};
    for (const auto& [text, id] : kinds) {
        auto* b = new QRadioButton(text, output);
        b->setObjectName(QStringLiteral("mixdownFormat:") + text);
        formats_->addButton(b, id);
        buttons->addWidget(b);
    }
    buttons->addStretch(1);
    outputLayout->addLayout(buttons);
    target_ = new QComboBox(output);
    target_->setObjectName(QStringLiteral("mixdownTarget"));
    auto* targetRow = new QFormLayout;
    targetLabel_ = new QLabel(tr("Target Track"), output);
    targetRow->addRow(targetLabel_, target_);
    outputLayout->addLayout(targetRow);
    master_ = new QCheckBox(tr("Include Master Fader"), output);
    master_->setObjectName(QStringLiteral("mixdownIncludeMaster"));
    outputLayout->addWidget(master_);
    connect(formats_, &QButtonGroup::idClicked, this, [this] { fillTargets(); });

    // "Select a bin and a drive" (p.732).
    auto* where = new QFormLayout;
    bins_ = new QComboBox(this);
    bins_->setObjectName(QStringLiteral("mixdownBin"));
    for (const auto& [id, name] : setup.bins) bins_->addItem(name, id);
    if (const int i = bins_->findData(setup.activeBin); i >= 0) bins_->setCurrentIndex(i);
    drives_ = new QComboBox(this);
    drives_->setObjectName(QStringLiteral("mixdownDrive"));
    for (const media::MediaDrive& d : media::mediaDrives()) drives_->addItem(d.name, d.root);
    if (const int i = drives_->findData(setup.drive); i >= 0) drives_->setCurrentIndex(i);
    where->addRow(tr("Bin"), bins_);
    where->addRow(tr("Drive"), drives_);
    premix_ = new QCheckBox(tr("Save Premix Sequence"), this);
    premix_->setObjectName(QStringLiteral("mixdownSavePremix"));

    auto* box = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    connect(box, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(box, &QDialogButtonBox::rejected, this, &QDialog::reject);
    box->button(QDialogButtonBox::Ok)->setEnabled(!setup.sourceTracks.isEmpty() && bins_->count() > 0 && drives_->count() > 0);

    auto* layout = new QVBoxLayout(this);
    layout->addWidget(source);
    layout->addWidget(range);
    layout->addWidget(output);
    layout->addLayout(where);
    layout->addWidget(premix_);
    layout->addWidget(box);

    setFormat(media::MixdownFormat::DualMono);
}

media::MixdownFormat AudioMixdownDialog::format() const {
    const int id = formats_->checkedId();
    return id < 0 ? media::MixdownFormat::DualMono : static_cast<media::MixdownFormat>(id);
}

void AudioMixdownDialog::setFormat(media::MixdownFormat format) {
    if (QAbstractButton* b = formats_->button(static_cast<int>(format))) b->setChecked(true);
    fillTargets();
}

// "A mono mixdown goes to the next available mono track ... If there are no appropriate tracks in
// the Timeline, the mixdown operation creates them" (p.732): the first empty track (pair) is chosen,
// else New Track(s). "A stereo or surround sound mixdown goes to the next available stereo or surround
// sound track": an empty track of the format. Ours: Dual Mono's pairs are two empty mono tracks one
// after the other.
void AudioMixdownDialog::fillTargets() {
    target_->clear();
    // "Use the Target Adaptive Track menu to choose the destination track" (What's New 2026.12 p.6).
    targetLabel_->setText(format() == media::MixdownFormat::Adaptive ? tr("Target Adaptive Track") : tr("Target Track"));
    const model::AudioFormat want = media::mixdownTrackFormat(format());
    QStringList empty;
    for (const QString& t : setup_.emptyTracks) {
        if (setup_.formats.value(t, model::AudioFormat::Mono) == want) empty << t;
    }
    if (want != model::AudioFormat::Mono) {
        for (const QString& t : empty) target_->addItem(t, QStringList{t});
        target_->addItem(tr("New Track"), QStringList{});
    } else if (format() == media::MixdownFormat::Mono) {
        for (const QString& t : empty) target_->addItem(t, QStringList{t});
        target_->addItem(tr("New Track"), QStringList{});
    } else {
        for (qsizetype i = 0; i + 1 < empty.size(); ++i) {
            target_->addItem(tr("%1 and %2").arg(empty.at(i), empty.at(i + 1)), QStringList{empty.at(i), empty.at(i + 1)});
        }
        target_->addItem(tr("New Tracks"), QStringList{});
    }
    target_->setCurrentIndex(0);
}

QStringList AudioMixdownDialog::targetTracks() const {
    return target_->currentData().toStringList();
}

bool AudioMixdownDialog::includeMasterFader() const {
    return master_->isChecked();
}

void AudioMixdownDialog::setIncludeMasterFader(bool on) {
    master_->setChecked(on);
}

QString AudioMixdownDialog::bin() const {
    return bins_->currentData().toString();
}

QString AudioMixdownDialog::drive() const {
    return drives_->currentData().toString();
}

bool AudioMixdownDialog::savePremixSequence() const {
    return premix_->isChecked();
}

void AudioMixdownDialog::setSavePremixSequence(bool on) {
    premix_->setChecked(on);
}

VideoMixdownDialog::VideoMixdownDialog(const Setup& setup, QWidget* parent) : QDialog(parent) {
    setObjectName(QStringLiteral("videoMixdownDialog"));
    setWindowTitle(tr("Video Mixdown"));
    auto* form = new QFormLayout;
    bins_ = new QComboBox(this);
    bins_->setObjectName(QStringLiteral("videoMixdownBin"));
    for (const auto& [id, name] : setup.bins) bins_->addItem(name, id);
    if (const int i = bins_->findData(setup.activeBin); i >= 0) bins_->setCurrentIndex(i);
    drives_ = new QComboBox(this);
    drives_->setObjectName(QStringLiteral("videoMixdownDrive"));
    for (const media::MediaDrive& d : media::mediaDrives()) drives_->addItem(d.name, d.root);
    if (const int i = drives_->findData(setup.drive); i >= 0) drives_->setCurrentIndex(i);
    resolutions_ = new QComboBox(this);
    resolutions_->setObjectName(QStringLiteral("videoMixdownResolution"));
    for (const media::Resolution& r : media::resolutions()) resolutions_->addItem(r.name, r.id);
    if (const int i = resolutions_->findData(setup.resolution); i >= 0) resolutions_->setCurrentIndex(i);
    form->addRow(tr("Target Bin"), bins_);
    form->addRow(tr("Target Drive"), drives_);
    form->addRow(tr("Resolution"), resolutions_);
    auto* box = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    connect(box, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(box, &QDialogButtonBox::rejected, this, &QDialog::reject);
    box->button(QDialogButtonBox::Ok)->setEnabled(bins_->count() > 0 && drives_->count() > 0);
    auto* layout = new QVBoxLayout(this);
    layout->addLayout(form);
    layout->addWidget(box);
}

QString VideoMixdownDialog::bin() const {
    return bins_->currentData().toString();
}

QString VideoMixdownDialog::drive() const {
    return drives_->currentData().toString();
}

QString VideoMixdownDialog::resolution() const {
    return resolutions_->currentData().toString();
}

Op1aMixdownDialog::Op1aMixdownDialog(const Setup& setup, QWidget* parent) : QDialog(parent) {
    setObjectName(QStringLiteral("op1aMixdownDialog"));
    setWindowTitle(tr("Op1a-MXF Mixdown"));
    auto* form = new QFormLayout;
    bins_ = new QComboBox(this);
    bins_->setObjectName(QStringLiteral("op1aMixdownBin"));
    for (const auto& [id, name] : setup.bins) bins_->addItem(name, id);
    if (const int i = bins_->findData(setup.activeBin); i >= 0) bins_->setCurrentIndex(i);
    drives_ = new QComboBox(this);
    drives_->setObjectName(QStringLiteral("op1aMixdownDrive"));
    for (const media::MediaDrive& d : media::mediaDrives()) drives_->addItem(d.name, d.root);
    if (const int i = drives_->findData(setup.drive); i >= 0) drives_->setCurrentIndex(i);
    compressions_ = new QComboBox(this);
    compressions_->setObjectName(QStringLiteral("op1aMixdownCompression"));
    for (const auto& [value, label] : setup.compressions) compressions_->addItem(label, value);
    if (const int i = compressions_->findData(setup.compression); i >= 0) compressions_->setCurrentIndex(i);
    audio_ = new QComboBox(this);
    audio_->setObjectName(QStringLiteral("op1aMixdownAudio"));
    for (media::MixdownFormat f : {media::MixdownFormat::Mono, media::MixdownFormat::Stereo, media::MixdownFormat::Surround51,
                                   media::MixdownFormat::Surround71, media::MixdownFormat::Adaptive}) {
        audio_->addItem(media::mixdownFormatName(f), static_cast<int>(f));
    }
    setAudioFormat(media::MixdownFormat::Stereo);
    depth_ = new QComboBox(this);
    depth_->setObjectName(QStringLiteral("op1aMixdownBitDepth"));
    depth_->addItem(tr("16 bit"), 16);
    depth_->addItem(tr("24 bit"), 24);
    depth_->setCurrentIndex(1);
    form->addRow(tr("Target Bin"), bins_);
    form->addRow(tr("Target Drive"), drives_);
    form->addRow(tr("Video Resolution"), compressions_);
    form->addRow(tr("Audio Format"), audio_);
    form->addRow(tr("Audio Bit Depth"), depth_);
    auto* box = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    connect(box, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(box, &QDialogButtonBox::rejected, this, &QDialog::reject);
    box->button(QDialogButtonBox::Ok)->setEnabled(bins_->count() > 0 && drives_->count() > 0 && compressions_->count() > 0);
    auto* layout = new QVBoxLayout(this);
    layout->addLayout(form);
    layout->addWidget(box);
}

QString Op1aMixdownDialog::bin() const {
    return bins_->currentData().toString();
}

QString Op1aMixdownDialog::drive() const {
    return drives_->currentData().toString();
}

QString Op1aMixdownDialog::compression() const {
    return compressions_->currentData().toString();
}

media::MixdownFormat Op1aMixdownDialog::audioFormat() const {
    return static_cast<media::MixdownFormat>(audio_->currentData().toInt());
}

void Op1aMixdownDialog::setAudioFormat(media::MixdownFormat format) {
    if (const int i = audio_->findData(static_cast<int>(format)); i >= 0) audio_->setCurrentIndex(i);
}

int Op1aMixdownDialog::bitDepth() const {
    return depth_->currentData().toInt();
}

} // namespace lumenis::ui
