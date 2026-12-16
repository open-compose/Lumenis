// The Lottie effect's picture (compositor.h, lottiePicture; ROADMAP 15.8b; docs/spec/lottie.md): the effect's
// animation (model::lottieAnimationOf) drawn by ThorVG (lottie.h) at the size it is shown, so it stays sharp at any
// raster, and placed over the clip with the Transform, Blend Mode and Opacity parameters pictured on What's New 2026.12
// p.19. Where the guide gives no units or ranges they are ours: Position and Center in percent of the frame and of the
// animation, Scale in percent of the animation fitted inside the frame, Rotation in degrees clockwise.
#include "lumenis/media/compositor.h"
#include "lumenis/media/lottie.h"
#include "lumenis/model/effect_keyframes.h"
#include "lumenis/model/lottie_effect.h"

#include <QPainter>

#include <algorithm>
#include <cmath>

namespace lumenis::media {

namespace {

// The blend modes the Blend Mode menu lists (ours: the picture shows the category closed), as QPainter has them.
QPainter::CompositionMode blendOf(const QString& name) {
    if (name == QLatin1String("Multiply")) return QPainter::CompositionMode_Multiply;
    if (name == QLatin1String("Screen")) return QPainter::CompositionMode_Screen;
    if (name == QLatin1String("Overlay")) return QPainter::CompositionMode_Overlay;
    if (name == QLatin1String("Darken")) return QPainter::CompositionMode_Darken;
    if (name == QLatin1String("Lighten")) return QPainter::CompositionMode_Lighten;
    if (name == QLatin1String("Add")) return QPainter::CompositionMode_Plus;
    return QPainter::CompositionMode_SourceOver;
}

} // namespace

QJsonValue lottieDefault(const QString& category, const QString& name) {
    if (category == QLatin1String(model::kLottieAnimationCategory)) {
        if (name == QLatin1String("Start Frame")) return 0;
        if (name == QLatin1String("Playback Speed (%)")) return 100;
        if (name == QLatin1String("Repeat Count")) return 1;
    }
    if (category == QLatin1String(model::kLottieTransformCategory)) {
        if (name == QLatin1String("Scale X %") || name == QLatin1String("Scale Y %")) return 100;
        if (name == QLatin1String("Uniform Scale")) return true;
        return 0; // Position, Center and Rotation, as pictured
    }
    if (category == QLatin1String(model::kLottieBlendCategory)) return QStringLiteral("Normal");
    if (category == QLatin1String(model::kLottieOpacityCategory)) return 100;
    return {};
}

Picture lottiePicture(const model::Effect& e, const Picture& layer, std::int64_t offset, double time, const model::EffectSpan& span,
                      const Rational& rate, ImageInterpolation interpolation) {
    const auto animation = model::lottieAnimationOf(e);
    const int w = layer.width();
    const int h = layer.height();
    if (!animation || w <= 0 || h <= 0) return layer;
    const auto info = lottieInfo(animation->json);
    if (!info) return layer;
    auto number = [&](const char* category, const QString& name) {
        const QString cat = QString::fromLatin1(category);
        return model::numberAt(e, cat, name, time, span).value_or(lottieDefault(cat, name).toDouble());
    };
    const QString transformCat = QString::fromLatin1(model::kLottieTransformCategory);
    const double frame = model::lottieFrameAt(number(model::kLottieAnimationCategory, QStringLiteral("Start Frame")),
                                              number(model::kLottieAnimationCategory, QStringLiteral("Playback Speed (%)")),
                                              static_cast<int>(std::lround(number(model::kLottieAnimationCategory, QStringLiteral("Repeat Count")))),
                                              info->frames, info->frameRate, rate.num() > 0 ? rate.toDouble() : 0.0, offset);
    // Fitted inside the frame, keeping its shape ("resolution independent ... scaled and reused across different project
    // formats", What's New p.20), then scaled.
    const double fit = std::min(w / info->size.width(), h / info->size.height());
    const bool uniform = e.parameters.value(transformCat).toObject().value(QStringLiteral("Uniform Scale")).toBool(true);
    const double scaleX = number(model::kLottieTransformCategory, QStringLiteral("Scale X %")) / 100.0;
    const double scaleY = uniform ? scaleX : number(model::kLottieTransformCategory, QStringLiteral("Scale Y %")) / 100.0;
    const double drawnW = info->size.width() * fit * std::abs(scaleX);
    const double drawnH = info->size.height() * fit * std::abs(scaleY);
    // Drawn at the size it is shown, at most four times the frame.
    const QSize at(std::clamp(static_cast<int>(std::lround(drawnW)), 1, 4 * w), std::clamp(static_cast<int>(std::lround(drawnH)), 1, 4 * h));
    if (drawnW < 0.5 || drawnH < 0.5) return layer;
    const QImage picture = lottieFrame(animation->json, frame, at);
    if (picture.isNull()) return layer;
    const double opacity = std::clamp(number(model::kLottieOpacityCategory, QStringLiteral("Opacity")), 0.0, 100.0) / 100.0;
    if (opacity <= 0) return layer;
    QImage out = layer.toImage().convertToFormat(QImage::Format_ARGB32_Premultiplied);
    {
        QPainter p(&out);
        p.setRenderHint(QPainter::SmoothPixmapTransform);
        p.setCompositionMode(blendOf(e.parameters.value(QString::fromLatin1(model::kLottieBlendCategory)).toObject()
                                         .value(QStringLiteral("Blend Mode")).toString(QStringLiteral("Normal"))));
        p.setOpacity(opacity);
        // The frame's centre moved by Position (up for positive Y, ours), turned by Rotation about the animation's
        // centre moved by Center.
        p.translate(w / 2.0 + number(model::kLottieTransformCategory, QStringLiteral("Position X")) / 100.0 * w,
                    h / 2.0 - number(model::kLottieTransformCategory, QStringLiteral("Position Y")) / 100.0 * h);
        p.rotate(number(model::kLottieTransformCategory, QStringLiteral("Rotation")));
        p.scale(scaleX < 0 ? -1 : 1, scaleY < 0 ? -1 : 1);
        const double cx = number(model::kLottieTransformCategory, QStringLiteral("Center X")) / 100.0 * drawnW;
        const double cy = number(model::kLottieTransformCategory, QStringLiteral("Center Y")) / 100.0 * drawnH;
        p.drawImage(QRectF(-drawnW / 2.0 - cx, -drawnH / 2.0 + cy, drawnW, drawnH), picture);
    }
    return Picture::fromImage(out, w, h, interpolation);
}

} // namespace lumenis::media
