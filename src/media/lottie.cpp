// Lottie animations through ThorVG (lottie.h): a few loaded animations kept, keyed by their JSON, each with a canvas of
// its own that is pointed at a QImage's pixels for each frame (a picture's render state belongs to the canvas it was
// first drawn on: a new canvas each time drew nothing after the first). ThorVG is set up once, without worker threads, and every call is made
// under one lock, since its loaders keep state of their own between calls.
#include "lumenis/media/lottie.h"

#include <QFile>

#include <thorvg.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <list>
#include <mutex>

namespace lumenis::media {

namespace detail {
void registerLottieFonts(const QByteArray& json); // lottie_text.cpp
} // namespace detail

namespace {

constexpr int kKept = 4;          // animations kept loaded (ours)
constexpr int kLargestSide = 16384;

struct Loaded {
    QByteArray json;
    tvg::Animation* animation = nullptr;
    tvg::SwCanvas* canvas = nullptr; // holds the animation's picture
    QSizeF size;                     // its own, before lottieFrame() sizes the picture
};

void release(Loaded& l) {
    delete l.canvas; // before the animation, whose picture it refers to
    delete l.animation;
}

// ThorVG's set-up and the loaded animations, freed at exit.
struct Engine {
    std::mutex lock;
    std::list<Loaded> kept; // most recent first
    bool ready = false;

    Engine() { ready = tvg::Initializer::init(0) == tvg::Result::Success; }
    ~Engine() {
        for (Loaded& l : kept) release(l);
        kept.clear();
        if (ready) tvg::Initializer::term();
    }
    Engine(const Engine&) = delete;
    Engine& operator=(const Engine&) = delete;

    // The animation of `json`, loaded if it is not kept; null when ThorVG cannot load it. Under `lock`.
    Loaded* animationOf(const QByteArray& json) {
        if (!ready || json.isEmpty() || json.size() > std::numeric_limits<std::int32_t>::max()) return nullptr;
        for (auto it = kept.begin(); it != kept.end(); ++it) {
            if (it->json != json) continue;
            kept.splice(kept.begin(), kept, it);
            return &kept.front();
        }
        // Text layers' fonts first: ThorVG finds them by name as it builds the text (lottie_text.cpp).
        detail::registerLottieFonts(json);
        tvg::Animation* animation = tvg::Animation::gen();
        if (!animation) return nullptr;
        // copy: ThorVG keeps its own copy of the data, which our QByteArray need not outlive.
        if (animation->picture()->load(json.constData(), static_cast<std::uint32_t>(json.size()), "lottie+json", nullptr, true) !=
            tvg::Result::Success) {
            delete animation;
            return nullptr;
        }
        tvg::SwCanvas* canvas = tvg::SwCanvas::gen();
        // The canvas takes a reference of its own; the animation keeps the picture (thorvg.h, Animation::picture()).
        if (!canvas || canvas->add(animation->picture()) != tvg::Result::Success) {
            delete canvas;
            delete animation;
            return nullptr;
        }
        float w = 0;
        float h = 0;
        animation->picture()->size(&w, &h);
        kept.push_front(Loaded{json, animation, canvas, QSizeF(static_cast<double>(w), static_cast<double>(h))});
        while (static_cast<int>(kept.size()) > kKept) {
            release(kept.back());
            kept.pop_back();
        }
        return &kept.front();
    }
};

Engine& engine() {
    static Engine e;
    return e;
}

QString nameOf(const QByteArray& json) {
    // "nm" at the top level, read cheaply: the first "nm" before the layers (ours; ThorVG does not give it).
    const qsizetype layers = json.indexOf("\"layers\"");
    const qsizetype at = json.indexOf("\"nm\"");
    if (at < 0 || (layers >= 0 && at > layers)) return {};
    const qsizetype open = json.indexOf('"', json.indexOf(':', at) + 1);
    const qsizetype close = open < 0 ? -1 : json.indexOf('"', open + 1);
    return close > open ? QString::fromUtf8(json.mid(open + 1, close - open - 1)) : QString();
}

} // namespace

std::optional<LottieInfo> lottieInfo(const QByteArray& json) {
    Engine& e = engine();
    const std::lock_guard<std::mutex> hold(e.lock);
    const Loaded* loaded = e.animationOf(json);
    if (!loaded) return std::nullopt;
    tvg::Animation* animation = loaded->animation;
    LottieInfo info;
    info.size = loaded->size;
    info.frames = static_cast<double>(animation->totalFrame());
    info.duration = static_cast<double>(animation->duration());
    if (info.size.isEmpty() || info.frames <= 0 || info.duration <= 0) return std::nullopt;
    info.frameRate = info.frames / info.duration;
    info.name = nameOf(json);
    return info;
}

std::optional<LottieInfo> lottieFileInfo(const QString& path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) return std::nullopt;
    return lottieInfo(f.readAll());
}

QImage lottieFrame(const QByteArray& json, double frame, const QSize& size) {
    if (size.isEmpty() || size.width() > kLargestSide || size.height() > kLargestSide) return {};
    Engine& e = engine();
    const std::lock_guard<std::mutex> hold(e.lock);
    Loaded* loaded = e.animationOf(json);
    if (!loaded) return {};
    QImage image(size, QImage::Format_ARGB32_Premultiplied);
    if (image.isNull()) return {};
    image.fill(Qt::transparent);
    // QImage's premultiplied ARGB32 is ThorVG's ARGB8888 (premultiplied) word for word.
    const auto stride = static_cast<std::uint32_t>(image.bytesPerLine() / 4);
    bool drawn = loaded->canvas->target(reinterpret_cast<std::uint32_t*>(image.bits()), stride, static_cast<std::uint32_t>(size.width()),
                                        static_cast<std::uint32_t>(size.height()), tvg::ColorSpace::ARGB8888) == tvg::Result::Success;
    loaded->animation->picture()->size(static_cast<float>(size.width()), static_cast<float>(size.height()));
    const double last = std::max(0.0, static_cast<double>(loaded->animation->totalFrame()) - 1.0);
    loaded->animation->frame(static_cast<float>(std::clamp(std::isfinite(frame) ? frame : 0.0, 0.0, last)));
    drawn = drawn && loaded->canvas->update() == tvg::Result::Success && loaded->canvas->draw(true) == tvg::Result::Success &&
            loaded->canvas->sync() == tvg::Result::Success;
    // The canvas would otherwise keep pointing at the image's pixels, which go with it.
    loaded->canvas->target(nullptr, 0, 0, 0, tvg::ColorSpace::ARGB8888);
    return drawn ? image : QImage();
}

} // namespace lumenis::media
