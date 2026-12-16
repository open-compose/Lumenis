#pragma once

// The Insert Track dialog (Timeline > New > Insert Track; 2026.12 guide p.673; What's New 2026.12 p.2;
// docs/spec/multichannel.md "Adaptive tracks"): the Track Type menu and the Track Num menu, OK and Cancel. "Choose
// Adaptive from the Track Type menu. Choose a track number from the Track Num menu." Timeline::insertTrack makes the
// track.

#include "lumenis/model/sequence.h"

#include <QDialog>

class QComboBox;

namespace lumenis::ui {

// What the dialog chose.
struct InsertTrackChoice {
    model::TrackKind kind = model::TrackKind::Audio;
    model::AudioFormat format = model::AudioFormat::Adaptive;
    int number = 1;
};

class InsertTrackDialog : public QDialog {
    Q_OBJECT

public:
    // `sequence` gives the numbers each type offers: 1 to the next free one of its kind (one data track at most).
    explicit InsertTrackDialog(const model::Sequence& sequence, QWidget* parent = nullptr);
    InsertTrackChoice choice() const;
    QComboBox* typeMenu() const { return type_; }
    QComboBox* numberMenu() const { return number_; }

private:
    void fillNumbers();

    model::Sequence sequence_;
    QComboBox* type_ = nullptr;
    QComboBox* number_ = nullptr;
};

} // namespace lumenis::ui
