// The Video Input tool's levels in software (lumenis/media/video_input.h).
#include "lumenis/media/video_input.h"

#include <algorithm>
#include <cmath>

namespace lumenis::media {

QImage applyVideoInput(const QImage& frame, const model::VideoInputLevels& levels) {
    if (frame.isNull() || levels.isIdentity() || model::videoInputSliders(levels.input, false).isEmpty()) return frame;
    const bool component = levels.input == QLatin1String("Component");
    const double black = levels.value(QStringLiteral("black")) / 100.0;
    const double gain = levels.value(component ? QStringLiteral("yGain") : QStringLiteral("gain")) / 100.0;
    const double crGain = component ? levels.value(QStringLiteral("ryGain")) / 100.0 : levels.value(QStringLiteral("saturation")) / 100.0;
    const double cbGain = component ? levels.value(QStringLiteral("byGain")) / 100.0 : crGain;
    const double hue = component ? 0.0 : levels.value(QStringLiteral("hue")) * 3.14159265358979323846 / 180.0;
    const double c = std::cos(hue);
    const double s = std::sin(hue);
    QImage out = frame.convertToFormat(QImage::Format_ARGB32);
    for (int y = 0; y < out.height(); ++y) {
        auto* row = reinterpret_cast<QRgb*>(out.scanLine(y));
        for (int x = 0; x < out.width(); ++x) {
            const double r = qRed(row[x]) / 255.0;
            const double g = qGreen(row[x]) / 255.0;
            const double b = qBlue(row[x]) / 255.0;
            const double luma = 0.299 * r + 0.587 * g + 0.114 * b;
            double cb = (b - luma) / 1.772;
            double cr = (r - luma) / 1.402;
            const double l = luma * gain + black;
            cb *= cbGain;
            cr *= crGain;
            const double cb2 = cb * c - cr * s;
            const double cr2 = cb * s + cr * c;
            const double r2 = l + 1.402 * cr2;
            const double b2 = l + 1.772 * cb2;
            const double g2 = (l - 0.299 * r2 - 0.114 * b2) / 0.587;
            auto byte = [](double v) { return static_cast<int>(std::lround(std::clamp(v, 0.0, 1.0) * 255.0)); };
            row[x] = qRgba(byte(r2), byte(g2), byte(b2), qAlpha(row[x]));
        }
    }
    return out.convertToFormat(frame.format());
}

} // namespace lumenis::media
