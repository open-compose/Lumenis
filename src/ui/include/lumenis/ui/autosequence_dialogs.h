#pragma once

#include "lumenis/model/auto_sequence.h"

#include <QDialog>

class QCheckBox;
class QComboBox;
class QRadioButton;

// The AutoSequence and Spot to Timecode dialogs (2026.12 guide p.497-499; What's New 2026.12 p.14-15;
// docs/spec/autosequence.md). MainWindow opens them from Bin > AutoSequence, Bin/Clip > Spot to Timecode and the bin's and
// monitors' right-click menus, keeps the choices in the Timeline setting and makes the sequence or spots the clips with
// model::autoSequence and model::spotToTimecode.
namespace lumenis::ui {

// "Sequence Clips Using": Start Timecode, Other TC with its menu, Sequenced with its order menu; Separate by Camera.
class AutoSequenceDialog : public QDialog {
    Q_OBJECT

public:
    explicit AutoSequenceDialog(QWidget* parent = nullptr);
    model::AutoSequenceOptions options() const;
    void setOptions(const model::AutoSequenceOptions& options);
    QRadioButton* startButton() const { return start_; }
    QRadioButton* otherButton() const { return other_; }
    QRadioButton* sequencedButton() const { return sequenced_; }
    QComboBox* otherMenu() const { return otherMenu_; }
    QComboBox* orderMenu() const { return orderMenu_; }
    QCheckBox* separateByCamera() const { return camera_; }

private:
    QRadioButton* start_ = nullptr;
    QRadioButton* other_ = nullptr;
    QRadioButton* sequenced_ = nullptr;
    QComboBox* otherMenu_ = nullptr;
    QComboBox* orderMenu_ = nullptr;
    QCheckBox* camera_ = nullptr;
};

// "Spot Clips Using": Start Timecode or Other TC; Separate by Camera; Create New Tracks.
class SpotToTimecodeDialog : public QDialog {
    Q_OBJECT

public:
    explicit SpotToTimecodeDialog(QWidget* parent = nullptr);
    model::SpotOptions options() const;
    void setOptions(const model::SpotOptions& options);
    QRadioButton* startButton() const { return start_; }
    QRadioButton* otherButton() const { return other_; }
    QComboBox* otherMenu() const { return otherMenu_; }
    QCheckBox* separateByCamera() const { return camera_; }
    QCheckBox* createNewTracks() const { return newTracks_; }

private:
    QRadioButton* start_ = nullptr;
    QRadioButton* other_ = nullptr;
    QComboBox* otherMenu_ = nullptr;
    QCheckBox* camera_ = nullptr;
    QCheckBox* newTracks_ = nullptr;
};

} // namespace lumenis::ui
