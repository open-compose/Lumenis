#pragma once

#include <QJsonObject>
#include <QString>
#include <QStringList>

// The Video Input tool's settings (Editing Guide p.161-167, p.1225; ROADMAP 16.5c): the input, the level sliders with their
// factory presets, 100% Bars and SignalLock. They are kept per tape ("You can save the settings for an individual tape ...
// Saved settings are restored each time you select the same tape", p.166); the input is kept for the project ("Video Input
// settings do not restore the source format").
namespace lumenis::model {

// The sliders, by name: "black", "gain", "saturation", "hue" (Composite and S-Video), "black", "yGain", "ryGain",
// "byGain" (Component). Units: black in IRE (-10 to +10), hue in degrees (-30 to +30), the gains in percent (50 to 150;
// saturation 0 to 200).
struct VideoInputSlider {
    QString key;
    QString label;
    double minimum = 0;
    double maximum = 0;
    double factory = 0;
};
// The sliders an input has: none for SDI and HD-SDI ("you cannot adjust levels", p.161); no hue for PAL (p.164).
QList<VideoInputSlider> videoInputSliders(const QString& input, bool pal);
// The Input menu (p.1225): Composite, Component, S-Video and SDI for SD projects, HD-SDI for HD ones.
QStringList videoInputs(bool hd);

struct VideoInputLevels {
    QString input = QStringLiteral("Composite");
    // Values by slider key; a slider without one is at its factory preset ("lit").
    QJsonObject values;
    bool bars100 = false;   // the 100% Bars button
    bool consumer = false;  // SignalLock: Consumer (else Professional)

    double value(const QString& key) const;   // the value, else the slider's factory preset
    bool isFactory(const QString& key) const { return !values.contains(key); }
    // Whether every slider is at its preset and the input's levels change nothing.
    bool isIdentity() const;
    QJsonObject toJson() const;
    static VideoInputLevels fromJson(const QJsonObject& o);
    bool operator==(const VideoInputLevels&) const = default;
};

} // namespace lumenis::model
