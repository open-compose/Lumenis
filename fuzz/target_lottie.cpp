// The Lottie fuzz target (fuzz_targets.h): media::lottieInfo on arbitrary bytes, as Lottie files are read when they are
// chosen for the Lottie effect (src/media/lottie.h, ROADMAP 15.8a); an animation that reads is drawn at a small size,
// at its middle frame, which must give a picture. The Lottie Editor's reading and changing of text layers (15.8c) runs on
// the same bytes; no system fonts are looked at.
#include "fuzz_targets.h"

#include "lumenis/media/lottie.h"

namespace lumenis::fuzz {

int fuzzLottie(const std::uint8_t* data, std::size_t size) {
    static const bool noFonts = [] {
        media::setLottieFontFolders({});
        return true;
    }();
    (void)noFonts;
    const QByteArray json = view(data, size);
    QList<media::LottieTextLayer> layers = media::lottieTextLayers(json);
    for (media::LottieTextLayer& l : layers) {
        l.text += QStringLiteral("x");
        l.size = 12;
    }
    const QByteArray changed = media::withLottieText(json, layers);
    fuzzCheck(layers.isEmpty() || media::lottieTextLayers(changed).size() == layers.size(), "lottie",
              QStringLiteral("changing text layers lost some"));
    (void)media::lottieKeyframeTimes(json);
    const auto info = media::lottieInfo(json);
    if (!info) return 0;
    const QImage frame = media::lottieFrame(json, info->frames / 2, QSize(32, 24));
    fuzzCheck(!frame.isNull(), "lottie", QStringLiteral("an animation that read did not draw"));
    return 0;
}

} // namespace lumenis::fuzz
