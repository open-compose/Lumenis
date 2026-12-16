// The Lottie effect's model (lottie_effect.h): the animation kept in the effect's parameters as text, and the frame
// shown at a point of the segment.
#include "lumenis/model/lottie_effect.h"

#include <QJsonObject>

#include <algorithm>
#include <cmath>

namespace lumenis::model {

bool isLottieEffect(const Effect& effect) {
    return effect.category == QLatin1String(kLottieEffectCategory) && effect.name == QLatin1String(kLottieEffectName);
}

std::optional<LottieAnimation> lottieAnimationOf(const Effect& effect) {
    const QJsonObject o = effect.parameters.value(QLatin1String(kLottieDataKey)).toObject();
    const QString json = o.value(QStringLiteral("json")).toString();
    if (json.isEmpty()) return std::nullopt;
    return LottieAnimation{o.value(QStringLiteral("file")).toString(), json.toUtf8(), o.value(QStringLiteral("name")).toString()};
}

void setLottieAnimation(Effect& effect, const LottieAnimation& animation) {
    effect.parameters.insert(QLatin1String(kLottieDataKey),
                             QJsonObject{{QStringLiteral("file"), animation.file},
                                         {QStringLiteral("json"), QString::fromUtf8(animation.json)},
                                         {QStringLiteral("name"), animation.name}});
}

double lottieFrameAt(double startFrame, double speedPercent, int repeats, double frames, double animationRate, double sequenceRate,
                     std::int64_t offset) {
    const double last = std::max(frames - 1.0, 0.0);
    const double start = std::clamp(startFrame, 0.0, last);
    const double ratio = sequenceRate > 0 && animationRate > 0 ? animationRate / sequenceRate : 1.0;
    const double played = static_cast<double>(std::max<std::int64_t>(offset, 0)) * ratio * std::max(speedPercent, 0.0) / 100.0;
    // Each play runs from Start Frame to the end.
    const double length = std::max(frames - start, 1.0);
    if (played >= length * std::max(repeats, 1)) return last;
    return std::min(start + std::fmod(played, length), last);
}

} // namespace lumenis::model
