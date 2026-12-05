// The GPU path's device and operations (lumenis/media/gpu.h, docs/spec/gpu.md) against the processor's blends
// (compositor.h). Without a device (no GPU path in this build, no driver, Qt's offscreen platform on Linux) the tests
// that need one skip, unless LUMENIS_REQUIRE_GPU_DEVICE=1 (CI's Linux and Windows jobs, on software renderers) makes
// that a failure.

#include "lumenis/media/color_correction.h"
#include "lumenis/media/color_transform.h"
#include "lumenis/media/compositor.h"
#include "lumenis/media/gpu.h"
#include "lumenis/media/lut_file.h"

#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonObject>
#include <QTest>

#include <algorithm>
#include <cmath>

using namespace lumenis;
using namespace lumenis::media;

Q_DECLARE_METATYPE(lumenis::model::ColorCorrection)

namespace {

// width x height pixels of varied values, premultiplied (each colour at most the alpha).
Picture pattern(int width, int height, int seed) {
    Picture p = Picture::uninitialized(width, height);
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            float* px = p.pixel(x, y);
            const float alpha = static_cast<float>((x * 7 + y * 13 + seed * 31) % 101) / 100.0f;
            for (int c = 0; c < 3; ++c) px[c] = alpha * static_cast<float>((x * (c + 3) + y * 5 + seed) % 97) / 96.0f;
            px[3] = alpha;
        }
    }
    return p;
}

// The largest difference between two pictures of one size.
float largestDifference(const Picture& a, const Picture& b) {
    float most = 0.0f;
    for (std::size_t i = 0; i < a.data().size(); ++i) most = std::max(most, std::abs(a.data()[i] - b.data()[i]));
    return most;
}

bool deviceRequired() {
    return qEnvironmentVariableIntValue("LUMENIS_REQUIRE_GPU_DEVICE") != 0;
}

} // namespace

class TestGpu : public QObject {
    Q_OBJECT

private slots:
    void cleanupTestCase() { gpu::shutdown(); }

    // The device is made with its self-test; it says what it is, or why there is none.
    void deviceStatus() {
        const gpu::Status s = gpu::status();
        QVERIFY(s.started || !s.built);
        qInfo().noquote() << "GPU:" << (s.available ? QStringLiteral("%1, %2%3").arg(s.backend, s.device, s.software ? QStringLiteral(" (software)") : QString())
                                                    : QStringLiteral("none: %1").arg(s.reason));
        if (s.available) {
            QVERIFY(!s.backend.isEmpty());
            QVERIFY(s.reason.isEmpty());
        } else {
            QVERIFY(!s.reason.isEmpty());
            if (deviceRequired()) QFAIL(qPrintable(QStringLiteral("no GPU device: %1").arg(s.reason)));
        }
    }

    // mix() as the processor's, at sizes that do not fill the shaders' 16 x 16 groups and at HD.
    void mixMatchesTheProcessor_data() {
        QTest::addColumn<int>("width");
        QTest::addColumn<int>("height");
        QTest::addColumn<double>("t");
        QTest::newRow("tiny") << 1 << 1 << 0.5;
        QTest::newRow("odd") << 37 << 19 << 0.25;
        QTest::newRow("hd") << 1920 << 1080 << 0.7;
        QTest::newRow("ends") << 64 << 64 << 1.0;
    }
    void mixMatchesTheProcessor() {
        QFETCH(int, width);
        QFETCH(int, height);
        QFETCH(double, t);
        if (!gpu::usable()) {
            if (deviceRequired()) QFAIL("no GPU device");
            QSKIP("no GPU device");
        }
        const Picture a = pattern(width, height, 1);
        const Picture b = pattern(width, height, 2);
        const auto got = gpu::mix(a, b, t);
        QVERIFY(got);
        QCOMPARE(got->width(), width);
        QCOMPARE(got->height(), height);
        QVERIFY(largestDifference(*got, media::mix(a, b, t)) < 1e-5f);
    }

    // over() as the processor's: premultiplied, the top's alpha keeping what is under it.
    void overMatchesTheProcessor() {
        if (!gpu::usable()) {
            if (deviceRequired()) QFAIL("no GPU device");
            QSKIP("no GPU device");
        }
        for (const QSize size : {QSize(33, 17), QSize(720, 486), QSize(33, 17)}) {
            const Picture top = pattern(size.width(), size.height(), 3);
            const Picture bottom = pattern(size.width(), size.height(), 4);
            const auto got = gpu::over(top, bottom);
            QVERIFY(got);
            QVERIFY(largestDifference(*got, media::over(top, bottom)) < 1e-5f);
        }
    }

    // G2a: the dissolve family (FX Guide ch.4) as chains, against the processor's steps in compositor.cpp's
    // transitionPicture: each picture uploaded once, one read-back.
    void dissolveFamily_data() {
        QTest::addColumn<QString>("name");
        QTest::addColumn<double>("progress");
        for (const char* name : {"Dissolve", "Fade to Color", "Fade from Color", "Dip to Color", "Film Dissolve", "Film Fade"}) {
            for (double progress : {0.0, 0.3, 0.5, 0.8, 1.0}) {
                QTest::newRow(qPrintable(QStringLiteral("%1 %2").arg(QLatin1String(name)).arg(progress))) << QString::fromLatin1(name) << progress;
            }
        }
    }
    void dissolveFamily() {
        QFETCH(QString, name);
        QFETCH(double, progress);
        if (!gpu::usable()) {
            if (deviceRequired()) QFAIL("no GPU device");
            QSKIP("no GPU device");
        }
        const Picture outgoing = pattern(61, 35, 7);
        const Picture incoming = pattern(61, 35, 8);
        const QColor colour = QColor::fromRgbF(0.2f, 0.6f, 0.9f);
        const Picture solid = Picture::solid(61, 35, colour);
        Picture want;
        if (name == QLatin1String("Dissolve")) want = media::mix(outgoing, incoming, progress);
        if (name == QLatin1String("Fade to Color")) want = media::mix(outgoing, solid, progress);
        if (name == QLatin1String("Fade from Color")) want = media::mix(solid, incoming, progress);
        if (name == QLatin1String("Dip to Color")) {
            want = progress < 0.5 ? media::mix(outgoing, solid, progress * 2.0) : media::mix(solid, incoming, progress * 2.0 - 1.0);
        }
        if (name.startsWith(QLatin1String("Film"))) want = media::filmMix(outgoing, incoming, progress);
        gpu::Chain chain;
        const auto step = gpu::dissolveFamily(chain, name, chain.input(outgoing), chain.input(incoming), progress, colour);
        QVERIFY(step);
        const auto got = chain.run(*step);
        QVERIFY(got);
        // Film Dissolve's logarithms and powers: within a ten-thousandth, as the device's own functions allow (gpu.md).
        const float tolerance = name.startsWith(QLatin1String("Film")) ? 1e-4f : 1e-5f;
        QVERIFY2(largestDifference(*got, want) < tolerance, qPrintable(QString::number(static_cast<double>(largestDifference(*got, want)))));
        QVERIFY(!gpu::dissolveFamily(chain, QStringLiteral("Box Wipe"), 0, 1, 0.5, colour));
    }

    // Superimpose as the compositor does it (compositor.cpp): the layer faded to its level over the track below, one
    // chain.
    void superimpose() {
        if (!gpu::usable()) QSKIP("no GPU device");
        const Picture layer = pattern(120, 80, 9);
        const Picture below = pattern(120, 80, 10);
        gpu::Chain chain;
        const auto got = chain.run(chain.over(chain.faded(chain.input(layer), 0.35), chain.input(below)));
        QVERIFY(got);
        QVERIFY(largestDifference(*got, media::over(media::faded(layer, 0.35), below)) < 1e-5f);
    }

    // A longer chain: every step's result stays on the card for the next, and a step not leading to the result is
    // not needed. Then the same chain again (the pool's textures reused).
    void longChain() {
        if (!gpu::usable()) QSKIP("no GPU device");
        const Picture a = pattern(200, 100, 11), b = pattern(200, 100, 12), c = pattern(200, 100, 13);
        Picture want = media::mix(a, b, 0.2);
        want = media::over(media::faded(want, 0.6), c);
        want = media::filmMix(want, b, 0.4);
        want = media::mix(want, Picture::solid(200, 100, QColor(Qt::red)), 0.1);
        for (int round = 0; round < 2; ++round) {
            gpu::Chain chain;
            const auto x = chain.input(a), y = chain.input(b), z = chain.input(c);
            auto step = chain.mix(x, y, 0.2);
            step = chain.over(chain.faded(step, 0.6), z);
            step = chain.filmMix(step, y, 0.4);
            const auto result = chain.mix(step, chain.solid(200, 100, QColor(Qt::red)), 0.1);
            chain.mix(result, x, 0.5); // after the result: not run
            const auto got = chain.run(result);
            QVERIFY(got);
            QVERIFY(largestDifference(*got, want) < 1e-4f);
        }
    }

    // Steps over pictures of different sizes are refused, and the chain then runs nothing.
    void chainRefusals() {
        if (!gpu::usable()) QSKIP("no GPU device");
        gpu::Chain chain;
        const auto a = chain.input(pattern(8, 8, 1)), b = chain.input(pattern(9, 8, 1));
        QVERIFY(!chain.failed());
        QCOMPARE(chain.size(b), QSize(9, 8));
        const auto mixed = chain.mix(a, b, 0.5);
        QCOMPARE(mixed, -1);
        QVERIFY(chain.failed());
        QVERIFY(!chain.run(a));
        gpu::Chain only;
        QVERIFY(!only.run(only.input(pattern(4, 4, 1)))); // an input alone: nothing to run
    }

    // G2b: Picture-in-Picture, Resize and Stabilize (FX Guide p.458, p.470, p.276) as imageEffectPicture() draws them,
    // from the same gpu::placementOf() values.
    void placedLayers_data() {
        QTest::addColumn<QString>("category");
        QTest::addColumn<QString>("name");
        QTest::addColumn<QJsonObject>("parameters");
        const QJsonObject border{{QStringLiteral("Width"), 20}, {QStringLiteral("Soft"), 40}, {QStringLiteral("Color"), QStringLiteral("#ff2000")},
                                 {QStringLiteral("Blend Color"), QStringLiteral("#2040ff")}};
        QTest::newRow("pip default") << QStringLiteral("Blend") << QStringLiteral("Picture-in-Picture") << QJsonObject{};
        QTest::newRow("pip border, level, moved, cropped")
            << QStringLiteral("Blend") << QStringLiteral("Picture-in-Picture")
            << QJsonObject{{QStringLiteral("Border"), border},
                           {QStringLiteral("Foreground"), QJsonObject{{QStringLiteral("Level"), 70}}},
                           {QStringLiteral("Position"), QJsonObject{{QStringLiteral("X"), 300}, {QStringLiteral("Y"), -120}}},
                           {QStringLiteral("Scaling"), QJsonObject{{QStringLiteral("X"), 37}, {QStringLiteral("Y"), 61}}},
                           {QStringLiteral("Crop"), QJsonObject{{QStringLiteral("L"), 120}, {QStringLiteral("B"), -200}}}};
        QTest::newRow("resize up")
            << QStringLiteral("Image") << QStringLiteral("Resize")
            << QJsonObject{{QStringLiteral("Scaling"), QJsonObject{{QStringLiteral("X"), 130}, {QStringLiteral("Y"), 80}}},
                           {QStringLiteral("Background Color"), QJsonObject{{QStringLiteral("Background Color"), QStringLiteral("#204060")}}}};
        QTest::newRow("resize to nothing")
            << QStringLiteral("Image") << QStringLiteral("Resize")
            << QJsonObject{{QStringLiteral("Scaling"), QJsonObject{{QStringLiteral("X"), 0}, {QStringLiteral("Y"), 80}}}};
        QTest::newRow("stabilize border") << QStringLiteral("Image") << QStringLiteral("Stabilize")
                                          << QJsonObject{{QStringLiteral("Border"), border},
                                                         {QStringLiteral("Position"), QJsonObject{{QStringLiteral("X"), -40}}}};
    }
    void placedLayers() {
        QFETCH(QString, category);
        QFETCH(QString, name);
        QFETCH(QJsonObject, parameters);
        if (!gpu::usable()) {
            if (deviceRequired()) QFAIL("no GPU device");
            QSKIP("no GPU device");
        }
        const model::Effect effect{category, name, parameters};
        const Picture layer = pattern(320, 180, 14);
        const auto placement = gpu::placementOf(effect, 0.0, model::EffectSpan(10), layer.width(), layer.height());
        QVERIFY(placement);
        gpu::Chain chain;
        const auto got = chain.run(chain.placed(chain.input(layer), *placement));
        QVERIFY(got);
        // Coordinates in float on the card, double on the processor: a ten-thousandth of a pixel, so a little more in
        // the values of steep edges.
        const float most = largestDifference(*got, imageEffectPicture(effect, layer, 0.0, model::EffectSpan(10)));
        QVERIFY2(most < 1e-3f, qPrintable(QString::number(static_cast<double>(most))));
        QVERIFY(!gpu::placementOf(model::Effect{QStringLiteral("Image"), QStringLiteral("Flip"), {}}, 0.0, model::EffectSpan(10), 320, 180));
    }

    // The Blur Effect (p.533): three box blurs across and three down, then mixed with the layer by its Opac.
    void blur_data() {
        QTest::addColumn<double>("hor");
        QTest::addColumn<double>("vert");
        QTest::addColumn<double>("opacity");
        QTest::newRow("default") << 10.0 << 10.0 << 100.0;
        QTest::newRow("wide, faint") << 45.0 << 3.0 << 60.0;
        QTest::newRow("across only") << 7.0 << 0.0 << 100.0;
    }
    void blur() {
        QFETCH(double, hor);
        QFETCH(double, vert);
        QFETCH(double, opacity);
        if (!gpu::usable()) {
            if (deviceRequired()) QFAIL("no GPU device");
            QSKIP("no GPU device");
        }
        // 1920 wide, so Hor and Vert are the radii in pixels (detailEffectPicture()).
        const Picture layer = pattern(1920, 120, 15);
        const QString category = QStringLiteral("Blur Effect Blur Parameters");
        const model::Effect effect{QStringLiteral("Image"), QStringLiteral("Blur Effect"),
                                   QJsonObject{{category, QJsonObject{{QStringLiteral("Hor"), hor}, {QStringLiteral("Vert"), vert},
                                                                      {QStringLiteral("Opac."), opacity}}}}};
        gpu::Chain chain;
        const auto in = chain.input(layer);
        auto step = chain.blurred(in, static_cast<int>(hor), static_cast<int>(vert));
        if (opacity < 100.0) step = chain.mix(in, step, opacity / 100.0);
        const auto got = chain.run(step);
        QVERIFY(got);
        const float most = largestDifference(*got, imageEffectPicture(effect, layer, 0.0, model::EffectSpan(10)));
        QVERIFY2(most < 1e-5f, qPrintable(QString::number(static_cast<double>(most))));
    }

    // G2c: the Color Encoding tab's transformations (color_transform.h), every built-in one, a CDL, LUT files and a
    // provider's mapping, against applyColorTransformations() on the same 8-bit image: within one 8-bit step.
    void colorTransformations_data() {
        QTest::addColumn<QStringList>("names");
        QTest::addColumn<int>("steps"); // how many 8-bit steps apart at most
        for (const QString& name : colorTransformationNames()) QTest::newRow(qPrintable(name)) << QStringList{name} << 1;
        QTest::newRow("cdl") << QStringList{cdlTransformationName(QStringLiteral("(1.2 0.9 1.05)(0.02 -0.01 0)(0.8 1.1 1.3)"), QStringLiteral("0.7"))} << 1;
        QTest::newRow("lut file") << QStringList{QStringLiteral("External tst_gpu cube")} << 1;
        QTest::newRow("provider") << QStringList{QStringLiteral("tst_gpu provider")} << 1;
        // A provider's mapping is baked into a 33-point cube; the 709 curve after it (a slope of 4.5 near black) makes
        // its interpolation two steps at most (docs/spec/gpu.md).
        QTest::newRow("several") << QStringList{QStringLiteral("SRGB (IEC 61966-2.1) to linear"), QStringLiteral("tst_gpu provider"),
                                                QStringLiteral("Linear full range to REC709"), QStringLiteral("External tst_gpu cube")}
                                 << 2;
        QTest::newRow("aces working space") << withAcesWorkingSpace({QStringLiteral("S-Log3 S-Gamut3 to ACES")}) << 1;
    }
    void colorTransformations() {
        QFETCH(QStringList, names);
        QFETCH(int, steps);
        if (!gpu::usable()) {
            if (deviceRequired()) QFAIL("no GPU device");
            QSKIP("no GPU device");
        }
        // A LUT file with a 1D shaper and a cube, and a mapping a provider registers without either.
        LutFile lut;
        for (int i = 0; i < 17; ++i) {
            const double v = i / 16.0;
            lut.table1D << std::array<double, 3>{std::sqrt(v), v * v, v};
        }
        lut.size3D = 9;
        for (int b = 0; b < 9; ++b) {
            for (int g = 0; g < 9; ++g) {
                for (int r = 0; r < 9; ++r) lut.table3D << std::array<double, 3>{(r + g) / 16.0, g / 8.0 * 0.9, 1.0 - b / 8.0};
            }
        }
        lut.domainMax = {1.0, 1.0, 1.1};
        registerColorTransformation(QStringLiteral("External tst_gpu cube"), lutTransformation(lut));
        ColorStep provider;
        provider.mapping = [](const std::array<double, 3>& c) {
            return std::array<double, 3>{0.5 * c[1] + 0.5 * c[2], std::pow(std::clamp(c[0], 0.0, 1.0), 0.8), c[2]};
        };
        registerColorTransformation(QStringLiteral("tst_gpu provider"), {provider});

        QImage image(256, 64, QImage::Format_RGB32);
        for (int y = 0; y < image.height(); ++y) {
            for (int x = 0; x < image.width(); ++x) image.setPixel(x, y, qRgb(x, (x * 7 + y * 37) % 256, (y * 4 + x / 3) % 256));
        }
        const QImage want = applyColorTransformations(image, names);
        gpu::Chain chain;
        const auto got = chain.run(chain.colorTransformed(chain.input(Picture::fromImage(image, image.width(), image.height())), names));
        QVERIFY(got);
        const QImage gotImage = got->toImage();
        int most = 0;
        for (int y = 0; y < want.height(); ++y) {
            for (int x = 0; x < want.width(); ++x) {
                const QRgb w = want.pixel(x, y), g = gotImage.pixel(x, y);
                most = std::max({most, std::abs(qRed(w) - qRed(g)), std::abs(qGreen(w) - qGreen(g)), std::abs(qBlue(w) - qBlue(g))});
            }
        }
        QVERIFY2(most <= steps, qPrintable(QStringLiteral("%1 8-bit steps apart").arg(most)));
    }

    // G2d: colour corrections (FX Guide ch.20), each group alone and all together, against colorCorrectedPicture().
    void colorCorrections_data() {
        using model::ColorCorrection;
        QTest::addColumn<ColorCorrection>("correction");
        auto vector = [](const char* name, const char* side, const char* control) {
            return model::vectorPath(QString::fromLatin1(name), QString::fromLatin1(side), QString::fromLatin1(control));
        };
        ColorCorrection hsl;
        hsl.set(QStringLiteral("hsl/controls/master/hue"), 25);
        hsl.set(QStringLiteral("hsl/controls/master/saturation"), 130);
        hsl.set(QStringLiteral("hsl/controls/master/contrast"), 30);
        hsl.set(QStringLiteral("hsl/controls/shadows/brightness"), 12);
        hsl.set(QStringLiteral("hsl/controls/midtones/gamma"), 1.4);
        hsl.set(QStringLiteral("hsl/controls/highlights/gain"), 90);
        hsl.set(QStringLiteral("hsl/controls/highlights/setup"), 6);
        hsl.set(QStringLiteral("hsl/hueOffsets/shadows/amount"), 40);
        hsl.set(QStringLiteral("hsl/hueOffsets/shadows/hue"), 200);
        hsl.set(QStringLiteral("hsl/hueOffsets/master/amount"), 10);
        hsl.set(QStringLiteral("hsl/lumaRanges/highlights"), QJsonArray{QJsonArray{0, 0}, QJsonArray{150, 20}, QJsonArray{255, 100}});
        QTest::newRow("hsl") << hsl;
        ColorCorrection clipped;
        clipped.set(QStringLiteral("hsl/controls/master/invertChroma"), 1);
        clipped.set(QStringLiteral("hsl/controls/master/clipLow"), 40);
        clipped.set(QStringLiteral("hsl/controls/master/clipHigh"), 200);
        QTest::newRow("hsl invert and clip") << clipped;
        ColorCorrection channels;
        channels.set(model::channelComponentPath(QStringLiteral("green"), 1, QStringLiteral("amount")), 80);
        channels.set(model::channelComponentPath(QStringLiteral("green"), 2, QStringLiteral("type")), QStringLiteral("cr"));
        channels.set(model::channelComponentPath(QStringLiteral("green"), 2, QStringLiteral("amount")), 20);
        channels.set(model::channelComponentPath(QStringLiteral("blue"), 3, QStringLiteral("type")), QStringLiteral("luma"));
        channels.set(model::channelComponentPath(QStringLiteral("blue"), 3, QStringLiteral("amount")), 30);
        channels.set(model::channelComponentPath(QStringLiteral("blue"), 3, QStringLiteral("invert")), 1);
        QTest::newRow("channels") << channels;
        ColorCorrection levels;
        levels.set(QStringLiteral("levels/master/inBlack"), 30);
        levels.set(QStringLiteral("levels/master/inGray"), 110);
        levels.set(QStringLiteral("levels/red/outWhite"), 200);
        levels.set(QStringLiteral("levels/luma/outWhite"), 220);
        levels.set(QStringLiteral("levels/composite/inWhite"), 250);
        levels.set(QStringLiteral("levels/composite/outWhite"), 210);
        QTest::newRow("levels") << levels;
        ColorCorrection curves;
        model::setColorCurve(curves, QStringLiteral("master"), {QPointF(0, 10), QPointF(64, 40), QPointF(190, 230), QPointF(255, 245)});
        model::setColorCurve(curves, QStringLiteral("red"), {QPointF(0, 0), QPointF(100, 69), QPointF(100, 120), QPointF(255, 255)});
        model::setColorCurve(curves, QStringLiteral("blue"), {QPointF(0, 255), QPointF(128, 64), QPointF(255, 0)});
        QTest::newRow("curves") << curves;
        ColorCorrection secondary;
        secondary.set(vector("green", "output", "hue"), 60);
        secondary.set(vector("yellow", "output", "hue"), 0);
        secondary.set(vector("red", "output", "luminance"), 10);
        secondary.set(vector("cyan", "output", "saturation"), 20);
        model::addToVector(secondary, QStringLiteral("3"), QPointF(-150, 40));
        secondary.set(vector("3", "output", "hue"), 100);
        QTest::newRow("secondary") << secondary;
        ColorCorrection isolate = secondary;
        isolate.set(QStringLiteral("secondary/isolate"), 1);
        isolate.set(QStringLiteral("secondary/selected"), QStringLiteral("green"));
        isolate.set(QStringLiteral("secondary/invertLast"), 1);
        QTest::newRow("secondary isolate, invert last") << isolate;
        ColorCorrection all = hsl;
        for (const ColorCorrection* other : {&channels, &levels, &curves, &secondary}) {
            for (auto it = other->values.constBegin(); it != other->values.constEnd(); ++it) all.values.insert(it.key(), it.value());
        }
        QTest::newRow("every group") << all;
        QTest::newRow("none") << ColorCorrection{};
    }
    void colorCorrections() {
        QFETCH(model::ColorCorrection, correction);
        if (!gpu::usable()) {
            if (deviceRequired()) QFAIL("no GPU device");
            QSKIP("no GPU device");
        }
        // Opaque colours across the cube, and some partly transparent.
        Picture picture = Picture::uninitialized(64, 64);
        for (int y = 0; y < 64; ++y) {
            for (int x = 0; x < 64; ++x) {
                float* px = picture.pixel(x, y);
                const float alpha = y < 48 ? 1.0f : static_cast<float>(x % 5) / 4.0f;
                px[0] = static_cast<float>(x) / 63.0f * alpha;
                px[1] = static_cast<float>(y % 16) / 15.0f * alpha;
                px[2] = static_cast<float>((x * 3 + y) % 64) / 63.0f * alpha;
                px[3] = alpha;
            }
        }
        gpu::Chain chain;
        const auto got = chain.run(chain.colorCorrected(chain.input(picture), correction));
        QVERIFY(got);
        // In single precision on the card, double on the processor: a thousandth, a quarter of an 8-bit step.
        const float most = largestDifference(*got, colorCorrectedPicture(correction, picture));
        QVERIFY2(most < 1e-3f, qPrintable(QString::number(static_cast<double>(most))));
    }

    // Pictures of more sizes than the device keeps textures for, then the first size again.
    void manySizes() {
        if (!gpu::usable()) QSKIP("no GPU device");
        for (int n = 1; n <= 6; ++n) {
            const Picture a = pattern(10 * n, 7 * n, n);
            const Picture b = pattern(10 * n, 7 * n, n + 1);
            const auto got = gpu::mix(a, b, 0.5);
            QVERIFY(got);
            QVERIFY(largestDifference(*got, media::mix(a, b, 0.5)) < 1e-5f);
        }
    }

    // Pictures of different sizes are the processor's to blend.
    void differentSizesAreRefused() {
        if (!gpu::usable()) QSKIP("no GPU device");
        QVERIFY(!gpu::mix(pattern(8, 8, 1), pattern(9, 8, 1), 0.5));
    }

    // The Render setting's Disable GPU effects (p.1216) and LUMENIS_NO_GPU: nothing runs on the GPU.
    void disabling() {
        const Picture a = pattern(16, 16, 1);
        gpu::setEnabled(false);
        QVERIFY(!gpu::usable());
        QVERIFY(!gpu::mix(a, a, 0.5));
        QVERIFY(!gpu::status().enabled);
        gpu::setEnabled(true);
        qputenv("LUMENIS_NO_GPU", "1");
        QVERIFY(gpu::disabledByEnvironment());
        QVERIFY(!gpu::usable());
        qunsetenv("LUMENIS_NO_GPU");
        QCOMPARE(gpu::usable(), gpu::status().available);
    }

    // A software renderer asked for (Video Display's Software OpenGL, p.1224): the device is made again, and still
    // matches the processor.
    void preferSoftware() {
        if (!gpu::usable()) QSKIP("no GPU device");
        gpu::setPreferSoftware(true);
        const gpu::Status s = gpu::status();
        qInfo().noquote() << "GPU (software asked for):" << s.backend << s.device << s.reason;
        if (s.available) {
            const Picture a = pattern(40, 30, 5);
            const Picture b = pattern(40, 30, 6);
            const auto got = gpu::mix(a, b, 0.4);
            QVERIFY(got);
            QVERIFY(largestDifference(*got, media::mix(a, b, 0.4)) < 1e-5f);
        }
        gpu::setPreferSoftware(false);
        QVERIFY(gpu::status().started);
    }
};

QTEST_MAIN(TestGpu)
#include "tst_gpu.moc"
