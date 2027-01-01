// The Video Input tool (ROADMAP 16.5c; docs/spec/capture.md "Video Input"; Editing Guide p.161-167, p.1225): Tools > Video
// Input Tool and the Capture tool's button. The Input menu, the Waveform and Vectorscope monitors of the tape's picture with
// the Line slider, the level sliders with their preset buttons (lit at the factory preset), 100% Bars, SignalLock and the
// Settings menu's Save for the tape. MainWindow keeps the levels per tape and applies them as clips are captured.
#pragma once

#include "lumenis/model/video_input.h"

#include <QImage>
#include <QMap>
#include <QWidget>

class QComboBox;
class QLabel;
class QPushButton;
class QSlider;
class QVBoxLayout;

namespace lumenis::ui {

class VideoInputTool : public QWidget {
    Q_OBJECT
public:
    explicit VideoInputTool(QWidget* parent = nullptr);

    // The project's inputs (model::videoInputs) and whether it is PAL (no Hue).
    void setFormat(bool hd, bool pal);
    model::VideoInputLevels levels() const { return levels_; }
    void setLevels(const model::VideoInputLevels& levels);
    // The tape the Settings menu saves for; empty: Save is dimmed.
    void setTape(const QString& name);

    // A slider moved (its preset button goes out); `value` in the slider's units.
    void setValue(const QString& key, double value);
    // A preset button clicked: lit goes back to the last manual value, out goes to the factory preset (p.162).
    void togglePreset(const QString& key);
    bool presetLit(const QString& key) const { return levels_.isFactory(key); }

    // The picture the monitors show (the Capture tool's deck frame).
    void setFrame(const QImage& frame);
    bool waveformShown() const;
    bool vectorscopeShown() const;
    void showWaveform(bool on);
    void showVectorscope(bool on);
    // The Line slider: the line of the picture the Waveform monitor shows (0 to its height - 1).
    void setLine(int line);
    int line() const { return line_; }
    QImage monitorImage() const; // what the monitor shows now; null when neither monitor is open

signals:
    void levelsChanged(const model::VideoInputLevels& levels);
    void saveForTapeRequested(const QString& tape);

private:
    void rebuild();
    void refreshMonitor();

    model::VideoInputLevels levels_;
    QMap<QString, double> manual_; // the last manual value by key, for the preset buttons
    bool pal_ = false;
    QString tape_;
    QImage frame_;
    int line_ = 150;
    QComboBox* input_ = nullptr;
    QPushButton* waveform_ = nullptr;
    QPushButton* vectorscope_ = nullptr;
    QLabel* monitor_ = nullptr;
    QSlider* lineSlider_ = nullptr;
    QVBoxLayout* sliders_ = nullptr;
    QWidget* sliderBox_ = nullptr;
    QPushButton* bars100_ = nullptr;
    QComboBox* signalLock_ = nullptr;
    QPushButton* settings_ = nullptr;
    QMap<QString, QSlider*> sliderOf_;
    QMap<QString, QPushButton*> presetOf_;
};

} // namespace lumenis::ui
