// The Batch Capture and Decompose dialog boxes (ROADMAP 16.5; docs/spec/capture.md; Editing Guide p.180-181, p.185-186).
#pragma once

#include "lumenis/model/capture_log.h"

#include <QDialog>

class QCheckBox;
class QRadioButton;
class QSpinBox;

namespace lumenis::ui {

// Clip > Batch Capture (p.180-181).
class BatchCaptureDialog : public QDialog {
    Q_OBJECT
public:
    struct Options {
        bool offlineOnly = true;  // "Offline media only"
        bool groupEdits = false;  // "All clips in a group edit"
        int handles = 60;         // for sequences: "the dialog box prompts you for handle length information"
        bool extend = false;      // "Extend handles beyond master clip edges"
    };
    // `sequences`: whether the selection holds a sequence (the Handle Length box shows only then).
    BatchCaptureDialog(bool sequences, QWidget* parent = nullptr);
    Options options() const;
    void setOptions(const Options& o);

private:
    QCheckBox* offline_ = nullptr;
    QCheckBox* groups_ = nullptr;
    QSpinBox* handles_ = nullptr;
    QCheckBox* extend_ = nullptr;
};

// Clip > Decompose (p.185-186).
class DecomposeDialog : public QDialog {
    Q_OBJECT
public:
    struct Options {
        model::DecomposeOptions decompose;
        bool newSequence = false; // Create New Sequence: "<name>.Decomposed.<nn>"
    };
    explicit DecomposeDialog(QWidget* parent = nullptr);
    Options options() const;
    void setOptions(const Options& o);

private:
    QCheckBox* offline_ = nullptr;
    QRadioButton* captured_ = nullptr;
    QRadioButton* imported_ = nullptr;
    QRadioButton* both_ = nullptr;
    QSpinBox* handles_ = nullptr;
    QCheckBox* extend_ = nullptr;
    QCheckBox* newSequence_ = nullptr;
};

} // namespace lumenis::ui
