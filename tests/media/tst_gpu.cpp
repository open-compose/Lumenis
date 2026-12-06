// The GPU path's device and operations (lumenis/media/gpu.h, docs/spec/gpu.md) against the processor's blends
// (compositor.h). Without a device (no GPU path in this build, no driver, Qt's offscreen platform on Linux) the tests
// that need one skip, unless LUMENIS_REQUIRE_GPU_DEVICE=1 (CI's Linux and Windows jobs, on software renderers) makes
// that a failure.

#include "lumenis/media/color_correction.h"
#include "lumenis/media/color_transform.h"
#include "lumenis/media/compositor.h"
#include "lumenis/media/gpu.h"
#include "lumenis/media/lut_file.h"
#include "lumenis/media/optical_flow.h"
#include "lumenis/model/sequence.h"

#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonObject>
#include <QPainter>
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

    // G4: a chain read back as the display's bytes, the same as its floats made into an image by Picture::toImage():
    // values outside 0-1, on a half step and between, at sizes that do not fill the shaders' groups and at HD. The
    // chain is unchanged after (run() again gives the same).
    void displayImages() {
        if (!gpu::usable()) QSKIP("no GPU device");
        for (const QSize size : {QSize(37, 23), QSize(1, 1), QSize(1920, 1080)}) {
            Picture a = Picture::uninitialized(size.width(), size.height());
            for (std::size_t i = 0; i < a.data().size(); ++i) {
                const int k = static_cast<int>(i % 700);
                // Below 0, the half steps (k + 0.5) / 255, ordinary values and above 1.
                a.data()[i] = k < 20 ? -0.1f * static_cast<float>(k) : k < 300 ? (static_cast<float>(k - 20) + 0.5f) / 255.0f
                            : k < 680 ? static_cast<float>((k * 37) % 1000) / 999.0f : 1.0f + static_cast<float>(k - 680) / 10.0f;
            }
            const Picture b = pattern(size.width(), size.height(), 7);
            gpu::Chain chain;
            const auto result = chain.mix(chain.input(a), chain.input(b), 0.0); // a, as a step
            const auto image = chain.runImage(result);
            QVERIFY(image);
            const auto floats = chain.run(result);
            QVERIFY(floats);
            const QImage want = floats->toImage();
            QCOMPARE(image->format(), want.format());
            QCOMPARE(image->size(), want.size());
            int differing = 0;
            for (int y = 0; y < want.height(); ++y) {
                const auto* got = reinterpret_cast<const QRgb*>(image->constScanLine(y));
                const auto* line = reinterpret_cast<const QRgb*>(want.constScanLine(y));
                for (int x = 0; x < want.width(); ++x) differing += got[x] != line[x] ? 1 : 0;
            }
            QCOMPARE(differing, 0);
        }
    }

    // G5: FluidMotion's in-between frames on the card against the processor's (optical_flow.cpp), at sizes that do not
    // fill the shaders' groups, several motions and times: within a byte, but where a tie between two motions falls the
    // other way (float against double), which may change a few pixels by more.
    void flowFrames_data() {
        QTest::addColumn<QSize>("size");
        QTest::addColumn<QPoint>("shift");
        QTest::addColumn<double>("t");
        QTest::newRow("small, still") << QSize(53, 37) << QPoint(0, 0) << 0.5;
        QTest::newRow("moved right") << QSize(321, 181) << QPoint(9, 0) << 0.25;
        QTest::newRow("moved up and left") << QSize(640, 360) << QPoint(-6, -11) << 0.7;
        QTest::newRow("HD") << QSize(1920, 1080) << QPoint(7, 4) << 0.5;
    }
    void flowFrames() {
        if (!gpu::usable()) QSKIP("no GPU device");
        QFETCH(QSize, size);
        QFETCH(QPoint, shift);
        QFETCH(double, t);
        QImage a(size, QImage::Format_RGB32);
        for (int y = 0; y < size.height(); ++y) {
            for (int x = 0; x < size.width(); ++x) {
                // Shapes with edges and gradients, so the blocks find motion.
                const bool square = ((x / 23) + (y / 17)) % 3 == 0;
                a.setPixel(x, y, qRgb(square ? 230 : (x * 3) % 200, (y * 5 + x) % 256, square ? 40 : (x * y / 7) % 256));
            }
        }
        QImage b(size, QImage::Format_RGB32);
        b.fill(Qt::black);
        {
            QPainter p(&b);
            p.drawImage(shift, a);
        }
        const FlowField flow = estimateFlow(a, b);
        qputenv("LUMENIS_GPU_COMPOSE", "0");
        const QImage here = interpolateFrames(a, b, t);
        QVERIFY(!gpu::flowFrame(a, b, flow, t)); // never on the card when told so
        qputenv("LUMENIS_GPU_COMPOSE", "1"); // CI's devices are software renderers, which the card is not used for unasked
        const auto onCard = gpu::flowFrame(a, b, flow, t);
        qunsetenv("LUMENIS_GPU_COMPOSE");
        QVERIFY(onCard);
        QCOMPARE(onCard->size(), here.size());
        qint64 beyond = 0;
        for (int y = 0; y < size.height(); ++y) {
            for (int x = 0; x < size.width(); ++x) {
                const QRgb p = onCard->pixel(x, y), q = here.pixel(x, y);
                const int off = std::max({std::abs(qRed(p) - qRed(q)), std::abs(qGreen(p) - qGreen(q)), std::abs(qBlue(p) - qBlue(q))});
                beyond += off > 1 ? 1 : 0;
            }
        }
        const qint64 pixels = qint64(size.width()) * size.height();
        QVERIFY2(beyond * 1000 <= pixels, qPrintable(QStringLiteral("%1 of %2 pixels more than a step off").arg(beyond).arg(pixels)));
        // And through interpolateFrames() itself when the card is to be used.
        qputenv("LUMENIS_GPU_COMPOSE", "1");
        const std::uint64_t before = gpu::chainsRun();
        const QImage through = interpolateFrames(a, b, t);
        qunsetenv("LUMENIS_GPU_COMPOSE");
        QCOMPARE(gpu::chainsRun(), before + 1);
        QCOMPARE(through, *onCard);
    }

    // G5: the flat 3D Warp (FX Guide ch.11) against warp3dPicture(): rotations seen in perspective, Corner Pin, crops, each
    // Border (3D) type, the Highlight, opacity, Target, Swap Sources, Reverse Animation and the Background Color.
    // Coordinates in float on the card, double on the processor: within a hundredth, but for the pixels on the plane's
    // cropped edges, which one side may draw and the other not (a few in a thousand).
    void warp3dLayers_data() {
        QTest::addColumn<QJsonObject>("parameters");
        auto o = [](std::initializer_list<std::pair<const char*, QJsonValue>> values) {
            QJsonObject object;
            for (const auto& [key, value] : values) object.insert(QLatin1String(key), value);
            return object;
        };
        const QJsonObject turned = o({{"Rotation", o({{"Z", 30}, {"Y", 20}})}, {"Scaling (3D)", o({{"X", 80}, {"Y", 80}})}});
        QTest::newRow("rotated") << turned;
        QTest::newRow("tipped back, near") << o({{"Rotation", o({{"X", 60}})}, {"Perspective", o({{"Z", 600}, {"X", 100}})}});
        QTest::newRow("moved, targeted") << o({{"Position (3D)", o({{"X", 300}, {"Y", -120}, {"Z", -400}})},
                                              {"Target", o({{"X", -50}, {"Y", 40}, {"Size", 70}})}});
        QTest::newRow("corner pin") << o({{"Corner Pin", o({{"Corner 1: X", -800}, {"Corner 1: Y", 700}, {"Corner 2: X", 900}, {"Corner 2: Y", 999},
                                                           {"Corner 3: X", 600}, {"Corner 3: Y", -500}, {"Corner 4: X", -999}, {"Corner 4: Y", -999}})}});
        QTest::newRow("cropped, faded") << o({{"Crop (3D)", o({{"L", -700}, {"R", 500}, {"T", 800}, {"B", -300}})},
                                             {"Foreground (3D)", o({{"Opac.", 60}})}, {"Rotation", o({{"Y", 35}})}});
        for (const char* type : {"Plain", "Metal", "Bevel 1", "Bevel 2", "3D Frame", "Round", "Video"}) {
            QJsonObject p = turned;
            p.insert(QStringLiteral("Border (3D)"), o({{"Wid", 70}, {"Sft", 90}, {"Type", QLatin1String(type)}, {"Color controls", QStringLiteral("#3070c0")}}));
            QTest::newRow(qPrintable(QStringLiteral("border %1").arg(QLatin1String(type)))) << p;
        }
        QTest::newRow("highlight") << o({{"Highlight", o({{"Rad", 60}, {"Soft", 40}, {"Inty", 80}, {"Angle", 30}, {"Aspct", 50}, {"X", 200}, {"Y", -100}})},
                                        {"Highlight Color", o({{"Highlight Color", QStringLiteral("#ffe0a0")}})}, {"Rotation", o({{"Z", -15}})}});
        QTest::newRow("swapped, reversed") << o({{"Foreground (3D)", o({{"Swap Sources", true}, {"Reverse Animation", true}})},
                                                {"Rotation", o({{"Y", 40}})}});
        QTest::newRow("background colour") << o({{"Background Color (3D)", o({{"Background Color", QStringLiteral("#204060")}})},
                                                {"Scaling (3D)", o({{"X", 50}, {"Y", 70}})}});
    }
    void warp3dLayers() {
        QFETCH(QJsonObject, parameters);
        if (!gpu::usable()) {
            if (deviceRequired()) QFAIL("no GPU device");
            QSKIP("no GPU device");
        }
        const model::Effect effect{QStringLiteral("Blend"), QStringLiteral("3D Warp"), parameters};
        const Picture fg = pattern(321, 181, 21), bg = pattern(321, 181, 22);
        const model::EffectSpan span(10);
        for (const double time : {0.0, 0.4}) {
            const auto warp = gpu::warp3dOf(effect, time, span, fg.width(), fg.height());
            QVERIFY(warp);
            gpu::Chain chain;
            const auto made = gpu::warp3dOver(chain, chain.input(fg), chain.input(bg), *warp);
            QVERIFY(made);
            const auto got = chain.run(*made);
            QVERIFY(got);
            const Picture want = warp3dPicture(effect, fg, bg, time, span);
            qint64 off = 0;
            float most = 0.0f;
            for (int y = 0; y < want.height(); ++y) {
                for (int x = 0; x < want.width(); ++x) {
                    float d = 0.0f;
                    for (int c = 0; c < 4; ++c) d = std::max(d, std::abs(got->pixel(x, y)[c] - want.pixel(x, y)[c]));
                    if (d > 1e-2f) ++off;
                    most = std::max(most, d);
                }
            }
            QVERIFY2(off * 200 <= qint64(want.width()) * want.height(),
                     qPrintable(QStringLiteral("%1 pixels off, most %2").arg(off).arg(static_cast<double>(most))));
        }
    }

    // What the card does not take, the processor draws.
    void warp3dRefusals() {
        auto with = [](const char* category, QJsonObject values) {
            return model::Effect{QStringLiteral("Blend"), QStringLiteral("3D Warp"), QJsonObject{{QLatin1String(category), values}}};
        };
        const model::EffectSpan span(10);
        QVERIFY(gpu::warp3dOf(with("Rotation", {{QStringLiteral("Z"), 10}}), 0.0, span, 64, 36));
        QVERIFY(!gpu::warp3dOf(with("Shadow", {{QStringLiteral("X"), 10}}), 0.0, span, 64, 36));
        QVERIFY(!gpu::warp3dOf(with("Defocus", {{QStringLiteral("Horz"), 10}}), 0.0, span, 64, 36));
        QVERIFY(!gpu::warp3dOf(with("Foreground (3D)", {{QStringLiteral("Type"), QStringLiteral("Luma Key")}}), 0.0, span, 64, 36));
        QVERIFY(!gpu::warp3dOf(with("Shape", {{QStringLiteral("Type"), QStringLiteral("Ball")}}), 0.0, span, 64, 36));
        QVERIFY(!gpu::warp3dOf(model::Effect{QStringLiteral("Blend"), QStringLiteral("3D Page Fold"), {}}, 0.0, span, 64, 36));
        QVERIFY(!gpu::warp3dOf(model::Effect{QStringLiteral("Blend"), QStringLiteral("Picture-in-Picture"), {}}, 0.0, span, 64, 36));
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

    // G3: frames composed on the card against the processor's composeFrame(), the same sequences both ways
    // (LUMENIS_GPU_COMPOSE 1 and 0), at frames through cuts, transitions and effects.
    void composedFrames_data() {
        QTest::addColumn<int>("scene");
        QTest::addColumn<int>("precision");
        for (int scene = 0; scene < 6; ++scene) {
            for (const auto& [name, precision] : {std::pair{"8", 0}, std::pair{"16", 1}, std::pair{"32", 2}}) {
                QTest::newRow(qPrintable(QStringLiteral("scene %1, %2-bit").arg(scene).arg(QLatin1String(name)))) << scene << precision;
            }
        }
    }
    void composedFrames() {
        QFETCH(int, scene);
        QFETCH(int, precision);
        if (!gpu::usable()) {
            if (deviceRequired()) QFAIL("no GPU device");
            QSKIP("no GPU device");
        }
        using namespace lumenis::model;
        auto clip = [](const QString& id, std::int64_t length) {
            Segment s;
            s.binId = QStringLiteral("bin");
            s.clipId = id;
            s.name = id;
            s.sourceTrack = QStringLiteral("V1");
            s.length = length;
            return s;
        };
        auto effect = [](const char* category, const char* name, QJsonObject parameters = {}) {
            return Effect{QString::fromLatin1(category), QString::fromLatin1(name), std::move(parameters)};
        };
        auto transition = [&](const char* name, std::int64_t duration) {
            Transition t;
            t.effect = effect("Blend", name);
            t.duration = duration;
            t.alignment = TransitionAlignment::CenteredOnCut;
            return t;
        };
        ColorCorrection warm;
        warm.set(QStringLiteral("hsl/controls/master/saturation"), 125);
        warm.set(QStringLiteral("hsl/hueOffsets/highlights/amount"), 30);
        model::setColorCurve(warm, QStringLiteral("blue"), {QPointF(0, 0), QPointF(128, 100), QPointF(255, 230)});
        Sequence seq = Sequence::withDefaultTracks();
        const QString v1 = QStringLiteral("V1");
        QStringList tracks{v1};
        auto addTrack = [&]() {
            const auto v = seq.addTrack(TrackKind::Video);
            tracks << *v;
            return *v;
        };
        switch (scene) {
        case 0: { // a dissolve, a Superimpose over it
            seq.splice(v1, 0, {clip(QStringLiteral("a"), 10), clip(QStringLiteral("b"), 10)});
            seq.track(v1)->segments[1].transition = transition("Dissolve", 6);
            Segment top = clip(QStringLiteral("c"), 20);
            top.effect = effect("Blend", "Superimpose");
            seq.track(addTrack())->segments = {top};
            break;
        }
        case 1: { // a corrected clip under a bordered Picture-in-Picture and a partly transparent Superimpose
            Segment base = clip(QStringLiteral("a"), 20);
            base.sourceCorrection = warm;
            seq.splice(v1, 0, {base});
            Segment pip = clip(QStringLiteral("b"), 20);
            pip.effect = effect("Blend", "Picture-in-Picture",
                                QJsonObject{{QStringLiteral("Border"), QJsonObject{{QStringLiteral("Width"), 30}, {QStringLiteral("Color"), QStringLiteral("#ffcc00")}}},
                                            {QStringLiteral("Position"), QJsonObject{{QStringLiteral("X"), 200}}}});
            seq.track(addTrack())->segments = {pip};
            Segment superimposed = clip(QStringLiteral("c"), 20);
            superimposed.effect = effect("Blend", "Superimpose", QJsonObject{{QStringLiteral("Foreground"), QJsonObject{{QStringLiteral("Level"), 70}}}});
            seq.track(addTrack())->segments = {Segment::filler(5), superimposed};
            break;
        }
        case 2: { // a Color Correction effect on filler, correcting the tracks below
            seq.splice(v1, 0, {clip(QStringLiteral("a"), 10), clip(QStringLiteral("b"), 10)});
            seq.track(v1)->segments[1].transition = transition("Film Dissolve", 4);
            Segment filler = Segment::filler(20);
            Effect cc = effect("Image", "Color Correction");
            setColorCorrection(cc, warm);
            filler.effect = cc;
            seq.track(addTrack())->segments = {filler};
            break;
        }
        case 3: { // Fade to Color and Dip to Color, Resize on the track above
            seq.splice(v1, 0, {clip(QStringLiteral("a"), 8), clip(QStringLiteral("b"), 8), clip(QStringLiteral("c"), 8)});
            Transition fade = transition("Fade to Color", 4);
            fade.effect.parameters = QJsonObject{{QStringLiteral("Background Color"), QJsonObject{{QStringLiteral("Background Color"), QStringLiteral("#3060a0")}}}};
            seq.track(v1)->segments[1].transition = fade;
            seq.track(v1)->segments[2].transition = transition("Dip to Color", 4);
            Segment resized = clip(QStringLiteral("small"), 24);
            resized.effect = effect("Image", "Resize", QJsonObject{{QStringLiteral("Scaling"), QJsonObject{{QStringLiteral("X"), 60}, {QStringLiteral("Y"), 70}}}});
            seq.track(addTrack())->segments = {Segment::filler(4), resized};
            break;
        }
        case 4: { // what the card does not take (Flip; the Blur Effect, an Intraframe effect on segments), and offline
                  // media: the processor's, the same picture
            Segment flipped = clip(QStringLiteral("a"), 10);
            flipped.effect = effect("Image", (scene == 4 && precision == 1) ? "Blur Effect" : "Flip");
            seq.splice(v1, 0, {flipped, clip(QStringLiteral("offline"), 10)});
            Segment top = clip(QStringLiteral("b"), 20);
            top.sourceCorrection = warm;
            seq.track(addTrack())->segments = {top};
            break;
        }
        case 5: { // G5: a 3D Warp transition, and a 3D Warp segment with a border and highlight above it
            seq.splice(v1, 0, {clip(QStringLiteral("a"), 12), clip(QStringLiteral("b"), 12)});
            Transition turn = transition("3D Warp", 8);
            turn.effect.parameters = QJsonObject{{QStringLiteral("Rotation"), QJsonObject{{QStringLiteral("Y"), 50}}}};
            seq.track(v1)->segments[1].transition = turn;
            Segment top = clip(QStringLiteral("c"), 24);
            top.effect = effect("Blend", "3D Warp",
                                QJsonObject{{QStringLiteral("Rotation"), QJsonObject{{QStringLiteral("Z"), 20}, {QStringLiteral("X"), 25}}},
                                            {QStringLiteral("Scaling (3D)"), QJsonObject{{QStringLiteral("X"), 70}, {QStringLiteral("Y"), 70}}},
                                            {QStringLiteral("Border (3D)"), QJsonObject{{QStringLiteral("Wid"), 40}, {QStringLiteral("Type"), QStringLiteral("Bevel 1")}}},
                                            {QStringLiteral("Highlight"), QJsonObject{{QStringLiteral("Rad"), 40}}}});
            seq.track(addTrack())->segments = {top};
            break;
        }
        }
        Composition c;
        c.sequence = &seq;
        c.tracks = tracks;
        c.size = QSize(96, 54);
        c.precision = precision == 0 ? EffectPrecision::Bits8 : precision == 1 ? EffectPrecision::Bits16 : EffectPrecision::Bits32;
        // Textured frames, a different one for each clip and frame; "small" is a smaller picture, fitted to the frame.
        c.source = [](const Segment& s, std::int64_t frame, QSize size) -> std::optional<QImage> {
            if (s.clipId == QLatin1String("offline")) return std::nullopt;
            const QSize made = s.clipId == QLatin1String("small") ? QSize(40, 30) : size;
            QImage image(made, QImage::Format_ARGB32);
            const int seed = static_cast<int>(qHash(s.clipId) % 97) + static_cast<int>(frame) * 3;
            for (int y = 0; y < made.height(); ++y) {
                for (int x = 0; x < made.width(); ++x) {
                    image.setPixel(x, y, qRgba((x * 5 + seed) % 256, (y * 9 + seed * 2) % 256, (x * y + seed) % 256,
                                               s.clipId == QLatin1String("c") ? (x * 11 + y) % 256 : 255));
                }
            }
            return image;
        };
        const std::uint64_t before = gpu::chainsRun();
        float most = 0.0f;
        for (std::int64_t frame = 0; frame < 24; frame += 1) {
            bool missingOnCard = false, missingHere = false;
            qputenv("LUMENIS_GPU_COMPOSE", "1");
            const Picture onCard = composeFrame(c, frame, &missingOnCard);
            qputenv("LUMENIS_GPU_COMPOSE", "0");
            const Picture here = composeFrame(c, frame, &missingHere);
            qunsetenv("LUMENIS_GPU_COMPOSE");
            QCOMPARE(missingOnCard, missingHere);
            QCOMPARE(onCard.width(), here.width());
            if (scene == 5) {
                // The 3D Warp's plane edges: a pixel on one may be drawn by one side and not the other (float against
                // double), so a few in a hundred of this small frame's pixels may differ by more.
                int off = 0;
                for (std::size_t i = 0; i < here.data().size(); i += 4) {
                    float d = 0.0f;
                    for (std::size_t k = 0; k < 4; ++k) d = std::max(d, std::abs(onCard.data()[i + k] - here.data()[i + k]));
                    if (d > 2e-2f) ++off; else most = std::max(most, d);
                }
                QVERIFY2(off * 25 <= here.width() * here.height(), qPrintable(QStringLiteral("frame %1: %2 pixels off").arg(frame).arg(off)));
                continue;
            }
            most = std::max(most, largestDifference(onCard, here));
            // G4: the display's image, read back in bytes, within a byte of the processor's.
            qputenv("LUMENIS_GPU_COMPOSE", "1");
            const QImage shownOnCard = composeImage(c, frame, nullptr);
            qputenv("LUMENIS_GPU_COMPOSE", "0");
            const QImage shownHere = composeImage(c, frame, nullptr);
            qunsetenv("LUMENIS_GPU_COMPOSE");
            QCOMPARE(shownOnCard.size(), shownHere.size());
            for (int y = 0; y < shownHere.height(); ++y) {
                for (int x = 0; x < shownHere.width(); ++x) {
                    const QRgb p = shownOnCard.pixel(x, y), q = shownHere.pixel(x, y);
                    const int off = std::max({std::abs(qRed(p) - qRed(q)), std::abs(qGreen(p) - qGreen(q)), std::abs(qBlue(p) - qBlue(q))});
                    if (off > 1) QFAIL(qPrintable(QStringLiteral("frame %1 (%2, %3): %4 steps").arg(frame).arg(x).arg(y).arg(off)));
                }
            }
        }
        // A rounding step either way (a value on the edge of one), and the correction's thousandth.
        const float step = c.precision == EffectPrecision::Bits8 ? 1.0f / 255.0f : c.precision == EffectPrecision::Bits16 ? 1.0f / 65535.0f : 0.0f;
        QVERIFY2(most <= step + (scene == 5 ? 2e-2f : 1.5e-3f), qPrintable(QString::number(static_cast<double>(most))));
        const std::uint64_t run = gpu::chainsRun() - before;
        // Each frame composed twice on the card: as a picture and as the display's image.
        if (scene == 4) {
            // Only the frames from 10 (offline under a corrected clip) can go to the card.
            QVERIFY(run > 0 && run <= 28);
        } else if (scene == 5) {
            QVERIFY2(run >= 24, qPrintable(QString::number(run))); // composed once a frame here
        } else {
            QVERIFY2(run >= 40, qPrintable(QString::number(run)));
        }
    }

    // Unset, LUMENIS_GPU_COMPOSE leaves frames on the processor with a software renderer, and when a frame is not worth
    // the round trip.
    void composingIsAutomatic() {
        if (!gpu::usable()) QSKIP("no GPU device");
        using namespace lumenis::model;
        Sequence seq = Sequence::withDefaultTracks();
        Segment s;
        s.binId = QStringLiteral("bin");
        s.clipId = QStringLiteral("a");
        s.sourceTrack = QStringLiteral("V1");
        s.length = 10;
        seq.splice(QStringLiteral("V1"), 0, {s});
        Composition c;
        c.sequence = &seq;
        c.tracks = {QStringLiteral("V1")};
        c.size = QSize(32, 18);
        c.source = [](const Segment&, std::int64_t, QSize size) -> std::optional<QImage> {
            QImage image(size, QImage::Format_RGB32);
            image.fill(Qt::red);
            return image;
        };
        qunsetenv("LUMENIS_GPU_COMPOSE");
        const std::uint64_t before = gpu::chainsRun();
        (void)composeFrame(c, 3, nullptr);
        QCOMPARE(gpu::chainsRun(), before); // one plain picture: nothing to do on the card
        qputenv("LUMENIS_GPU_COMPOSE", "0");
        s.sourceCorrection.set(QStringLiteral("hsl/controls/master/gain"), 80);
        seq.track(QStringLiteral("V1"))->segments = {s};
        (void)composeFrame(c, 3, nullptr);
        QCOMPARE(gpu::chainsRun(), before);
        qunsetenv("LUMENIS_GPU_COMPOSE");
        (void)composeFrame(c, 3, nullptr);
        // A correction is worth the card's round trip, unless the card is a software renderer.
        QCOMPARE(gpu::chainsRun() - before, gpu::status().software ? 0u : 1u);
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
