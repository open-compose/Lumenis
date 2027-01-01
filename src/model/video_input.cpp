// The Video Input tool's settings (lumenis/model/video_input.h).
#include "lumenis/model/video_input.h"

#include <QCoreApplication>

namespace lumenis::model {

QList<VideoInputSlider> videoInputSliders(const QString& input, bool pal) {
    if (input == QLatin1String("SDI") || input == QLatin1String("HD-SDI")) return {};
    QList<VideoInputSlider> out;
    out << VideoInputSlider{QStringLiteral("black"), QT_TRANSLATE_NOOP("VideoInput", "Black"), -10, 10, 0};
    if (input == QLatin1String("Component")) {
        out << VideoInputSlider{QStringLiteral("yGain"), QT_TRANSLATE_NOOP("VideoInput", "Y Gain"), 50, 150, 100};
        out << VideoInputSlider{QStringLiteral("ryGain"), QT_TRANSLATE_NOOP("VideoInput", "RY Gain"), 50, 150, 100};
        out << VideoInputSlider{QStringLiteral("byGain"), QT_TRANSLATE_NOOP("VideoInput", "BY Gain"), 50, 150, 100};
        return out;
    }
    out << VideoInputSlider{QStringLiteral("gain"), QT_TRANSLATE_NOOP("VideoInput", "Gain"), 50, 150, 100};
    out << VideoInputSlider{QStringLiteral("saturation"), QT_TRANSLATE_NOOP("VideoInput", "Sat"), 0, 200, 100};
    // "There is no hue adjustment for PAL video" (p.164).
    if (!pal) out << VideoInputSlider{QStringLiteral("hue"), QT_TRANSLATE_NOOP("VideoInput", "Hue"), -30, 30, 0};
    return out;
}

QStringList videoInputs(bool hd) {
    // The identifiers are also the English names, shown through translatedResource("VideoInput", ...).
    if (hd) return {QStringLiteral(QT_TRANSLATE_NOOP("VideoInput", "HD-SDI"))};
    return {QStringLiteral(QT_TRANSLATE_NOOP("VideoInput", "Composite")), QStringLiteral(QT_TRANSLATE_NOOP("VideoInput", "Component")),
            QStringLiteral(QT_TRANSLATE_NOOP("VideoInput", "S-Video")), QStringLiteral(QT_TRANSLATE_NOOP("VideoInput", "SDI"))};
}

double VideoInputLevels::value(const QString& key) const {
    if (values.contains(key)) return values.value(key).toDouble();
    for (const VideoInputSlider& s : videoInputSliders(QStringLiteral("Component"), false) + videoInputSliders(QStringLiteral("Composite"), false)) {
        if (s.key == key) return s.factory;
    }
    return 0;
}

bool VideoInputLevels::isIdentity() const {
    for (const VideoInputSlider& s : videoInputSliders(input, false)) {
        if (value(s.key) != s.factory) return false;
    }
    return true;
}

QJsonObject VideoInputLevels::toJson() const {
    QJsonObject o{{QStringLiteral("input"), input}, {QStringLiteral("values"), values}};
    if (bars100) o.insert(QStringLiteral("bars100"), true);
    if (consumer) o.insert(QStringLiteral("consumer"), true);
    return o;
}

VideoInputLevels VideoInputLevels::fromJson(const QJsonObject& o) {
    VideoInputLevels l;
    l.input = o.value(QStringLiteral("input")).toString(l.input);
    l.values = o.value(QStringLiteral("values")).toObject();
    l.bars100 = o.value(QStringLiteral("bars100")).toBool();
    l.consumer = o.value(QStringLiteral("consumer")).toBool();
    return l;
}

} // namespace lumenis::model
