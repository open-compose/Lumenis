#pragma once

#include <QByteArray>
#include <QImage>
#include <QSize>
#include <QSizeF>
#include <QList>
#include <QString>
#include <QStringList>

#include <optional>

// Lottie animations (2026.12 FX Guide p.219-220; What's New 2026.12 p.19-20; ROADMAP 15.8; docs/spec/lottie.md): the
// JSON animation format drawn through ThorVG (third_party/thorvg), its CPU renderer. "Because Lottie graphics are
// resolution independent, they can be scaled and reused across different project formats while maintaining image
// quality": a frame is drawn at whatever size is asked, not scaled from a picture of the animation's own.
namespace lumenis::media {

// What an animation says of itself: its size ("w", "h"), frame rate ("fr"), length in its own frames ("op" - "ip"),
// its duration in seconds and its name ("nm").
struct LottieInfo {
    QSizeF size;
    double frameRate = 0;
    double frames = 0;
    double duration = 0;
    QString name;
};

// The animation's information; nothing for data ThorVG cannot load as Lottie or one without frames or size.
std::optional<LottieInfo> lottieInfo(const QByteArray& json);
// The same for a file (nothing when it cannot be read).
std::optional<LottieInfo> lottieFileInfo(const QString& path);

// Frame `frame` (0 to frames, fractions between frames) of the animation drawn into `size` (its own size stretched to
// fill it), premultiplied ARGB with a transparent background. A null image for data that cannot be drawn, an empty or
// a size over 16384 pixels a side. Thread-safe: calls are drawn one at a time; the last few animations stay loaded.
QImage lottieFrame(const QByteArray& json, double frame, const QSize& size);


// The Lottie Editor's text layers (2026.12 FX Guide p.219-220, 15.8c): "Modify the available text, font, and animation
// parameters ... Text editing capabilities depend on how the original Lottie animation was authored." A text layer
// ("ty": 5, in the animation or a precomposition among its assets) as its first text keyframe shows it: `id` says where
// it is ("layers/3", "assets/0/layers/2"), `name` is its "nm", `font` the font's name ("f", the fonts list's "fName").
struct LottieTextLayer {
    QString id;
    QString name;
    QString text;
    QString font;
    double size = 0;
};
QList<LottieTextLayer> lottieTextLayers(const QByteArray& json);

// `json` with each of `layers` (found by its id) given its text, font and size in every text keyframe; a font the
// animation's fonts list does not name is added to it, by its family and style when lottieFonts() has it. Layers not
// found are left out; the same data for JSON that does not read.
QByteArray withLottieText(const QByteArray& json, const QList<LottieTextLayer>& layers);

// The times (in the animation's frames) where any of its properties has a keyframe, sorted, each once: the dots on the
// Lottie Editor's position bar (ours: the picture shows dots, the guide does not say what they are).
QList<double> lottieKeyframeTimes(const QByteArray& json);

// A font file a text layer can be drawn with: ThorVG draws TrueType and OpenType (CFF) outlines, so these are the .ttf
// and .otf files in the system's font folders (ours: Lottie names fonts, and a font is found by its PostScript name, or
// its family and style, or its family).
struct LottieFont {
    QString family;
    QString style;
    QString name; // PostScript name, what Lottie's "fName" usually is
    QString path;
};
QList<LottieFont> lottieFonts();
// Where lottieFonts() looks (the system's font folders unless set; tests and the fuzz target set their own).
void setLottieFontFolders(const QStringList& folders);

} // namespace lumenis::media
