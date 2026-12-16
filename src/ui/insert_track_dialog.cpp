// The Insert Track dialog (lumenis/ui/insert_track_dialog.h). The Track Type menu lists the kinds Timeline > New adds
// (ours: the guide names only Adaptive in it), Adaptive first chosen; the Track Num menu the numbers that type can take.
#include "lumenis/ui/insert_track_dialog.h"

#include <QComboBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QVBoxLayout>

#include <algorithm>

namespace lumenis::ui {

namespace {

struct TrackType {
    const char* text;
    model::TrackKind kind;
    model::AudioFormat format;
};

const TrackType kTypes[] = {
    {QT_TRANSLATE_NOOP("lumenis::ui::InsertTrackDialog", "Video"), model::TrackKind::Video, model::AudioFormat::Mono},
    {QT_TRANSLATE_NOOP("lumenis::ui::InsertTrackDialog", "Mono"), model::TrackKind::Audio, model::AudioFormat::Mono},
    {QT_TRANSLATE_NOOP("lumenis::ui::InsertTrackDialog", "Stereo"), model::TrackKind::Audio, model::AudioFormat::Stereo},
    {QT_TRANSLATE_NOOP("lumenis::ui::InsertTrackDialog", "5.1 Surround"), model::TrackKind::Audio, model::AudioFormat::Surround51},
    {QT_TRANSLATE_NOOP("lumenis::ui::InsertTrackDialog", "7.1 Surround"), model::TrackKind::Audio, model::AudioFormat::Surround71},
    {QT_TRANSLATE_NOOP("lumenis::ui::InsertTrackDialog", "Adaptive"), model::TrackKind::Audio, model::AudioFormat::Adaptive},
    {QT_TRANSLATE_NOOP("lumenis::ui::InsertTrackDialog", "Data"), model::TrackKind::Data, model::AudioFormat::Mono},
};

} // namespace

InsertTrackDialog::InsertTrackDialog(const model::Sequence& sequence, QWidget* parent) : QDialog(parent), sequence_(sequence) {
    setObjectName(QStringLiteral("insertTrackDialog"));
    setWindowTitle(tr("Insert Track"));
    auto* form = new QFormLayout;
    type_ = new QComboBox(this);
    type_->setObjectName(QStringLiteral("trackType"));
    for (int i = 0; i < static_cast<int>(std::size(kTypes)); ++i) type_->addItem(tr(kTypes[i].text), i);
    type_->setCurrentIndex(type_->findText(tr("Adaptive")));
    number_ = new QComboBox(this);
    number_->setObjectName(QStringLiteral("trackNum"));
    form->addRow(tr("Track Type"), type_);
    form->addRow(tr("Track Num"), number_);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    auto* v = new QVBoxLayout(this);
    v->addLayout(form);
    v->addWidget(buttons);
    connect(type_, &QComboBox::currentIndexChanged, this, &InsertTrackDialog::fillNumbers);
    fillNumbers();
}

// 1 to the next free number of the type's kind, the next free one chosen (ours: the guide does not say which).
void InsertTrackDialog::fillNumbers() {
    const TrackType& t = kTypes[type_->currentData().toInt()];
    int highest = 0;
    for (const model::Track& track : sequence_.tracks()) {
        if (track.kind == t.kind) highest = std::max(highest, track.number);
    }
    const int limit = t.kind == model::TrackKind::Data ? 1 : model::kMaxTracks;
    number_->clear();
    for (int n = 1; n <= std::min(highest + 1, limit); ++n) number_->addItem(QString::number(n), n);
    number_->setCurrentIndex(number_->count() - 1);
}

InsertTrackChoice InsertTrackDialog::choice() const {
    const TrackType& t = kTypes[type_->currentData().toInt()];
    return {t.kind, t.format, number_->currentData().toInt()};
}

} // namespace lumenis::ui
