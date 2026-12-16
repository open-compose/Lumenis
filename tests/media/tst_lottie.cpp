// Lottie animations through ThorVG (lumenis/media/lottie.h; ROADMAP 15.8a; docs/spec/lottie.md): an animation's
// information, its frames drawn at any size ("resolution independent", What's New 2026.12 p.20), and data that is not
// Lottie. The animation is our own (tests/data/lottie/box.json): a red square crossing a 200 x 100 frame in 50 frames.
#include "lumenis/media/compositor.h"
#include "lumenis/media/lottie.h"
#include "lumenis/model/lottie_effect.h"

#include <QFile>
#include <QJsonObject>
#include <QTemporaryDir>
#include <QtTest>

using namespace lumenis;
using namespace lumenis::media;

namespace {

QByteArray box() {
    QFile f(QStringLiteral(LUMENIS_TEST_DATA "/lottie/box.json"));
    return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
}

model::Effect lottieEffect() {
    model::Effect e;
    e.category = QString::fromLatin1(model::kLottieEffectCategory);
    e.name = QString::fromLatin1(model::kLottieEffectName);
    model::setLottieAnimation(e, {QStringLiteral("box.json"), box(), QStringLiteral("Box")});
    return e;
}

void set(model::Effect& e, const char* category, const QString& name, const QJsonValue& v) {
    QJsonObject o = e.parameters.value(QString::fromLatin1(category)).toObject();
    o.insert(name, v);
    e.parameters.insert(QString::fromLatin1(category), o);
}

bool red(const QImage& image, int x, int y) {
    const QColor c = image.pixelColor(x, y);
    return c.alpha() > 250 && c.red() > 250 && c.green() < 5 && c.blue() < 5;
}

} // namespace

class TestLottie : public QObject {
    Q_OBJECT

private slots:
    void info() {
        const auto i = lottieInfo(box());
        QVERIFY(i);
        QCOMPARE(i->size, QSizeF(200, 100));
        QCOMPARE(i->frames, 50.0);
        QCOMPARE(i->duration, 2.0);
        QCOMPARE(i->frameRate, 25.0);
        QCOMPARE(i->name, QStringLiteral("Box"));
        QVERIFY(lottieFileInfo(QStringLiteral(LUMENIS_TEST_DATA "/lottie/box.json")));
        QVERIFY(!lottieFileInfo(QStringLiteral("/no/such/file.json")));
    }

    void frames() {
        // The square (40 x 40 about its position) from x = 50 to x = 150, linearly.
        const QImage first = lottieFrame(box(), 0, QSize(200, 100));
        QCOMPARE(first.size(), QSize(200, 100));
        QVERIFY(red(first, 50, 50));
        QVERIFY(!red(first, 150, 50));
        QCOMPARE(first.pixelColor(5, 5).alpha(), 0); // transparent around it
        const QImage last = lottieFrame(box(), 49, QSize(200, 100));
        QVERIFY(red(last, 150, 50));
        QVERIFY(!red(last, 50, 50));
        // Twice the size: the same picture, drawn at it, not scaled from a small one.
        const QImage big = lottieFrame(box(), 0, QSize(400, 200));
        QVERIFY(red(big, 100, 100));
        QVERIFY(red(big, 61, 61));   // the square's edge, sharp at this size
        QVERIFY(!red(big, 59, 59));
        // Out of range: the last or first frame.
        QCOMPARE(lottieFrame(box(), 1000, QSize(200, 100)), last);
        QCOMPARE(lottieFrame(box(), -3, QSize(200, 100)), first);
        // Drawing at other sizes leaves the animation's own.
        QCOMPARE(lottieInfo(box())->size, QSizeF(200, 100));
    }

    // The frame shown: from Start Frame at Playback Speed, the animation's rate against the sequence's, played Repeat
    // Count times, then held at its last frame (model::lottieFrameAt; ours where the guide names the controls only).
    void frameTiming() {
        QCOMPARE(model::lottieFrameAt(0, 100, 1, 50, 25, 25, 10), 10.0);
        QCOMPARE(model::lottieFrameAt(0, 200, 1, 50, 25, 25, 10), 20.0);
        QCOMPARE(model::lottieFrameAt(0, 100, 1, 50, 25, 50, 10), 5.0);   // a 50 fps sequence: half a frame each
        QCOMPARE(model::lottieFrameAt(10, 100, 1, 50, 25, 25, 5), 15.0);
        QCOMPARE(model::lottieFrameAt(0, 100, 1, 50, 25, 25, 60), 49.0);  // played once: held at its last frame
        QCOMPARE(model::lottieFrameAt(0, 100, 2, 50, 25, 25, 60), 10.0);  // twice: round again
        QCOMPARE(model::lottieFrameAt(40, 100, 3, 50, 25, 25, 12), 42.0); // each play from Start Frame
        QCOMPARE(model::lottieFrameAt(0, 100, 1, 50, 25, 0, 7), 7.0);     // no sequence rate: frame for frame
    }

    // The effect's picture over the clip (media::lottiePicture): fitted in the frame, placed by Transform, with
    // Opacity and Blend Mode.
    void effectPicture() {
        model::Effect e = lottieEffect();
        QVERIFY(model::isLottieEffect(e));
        QCOMPARE(model::lottieAnimationOf(e)->name, QStringLiteral("Box"));
        const media::Picture clip = media::Picture::solid(400, 200, Qt::black);
        const model::EffectSpan span(50);
        auto at = [&](const model::Effect& effect, std::int64_t offset) {
            return media::lottiePicture(effect, clip, offset, static_cast<double>(offset) / 49.0, span, Rational(25)).toImage();
        };
        // Fitted in a 400 x 200 frame: twice its size, the square at (100, 100) at first and (300, 100) at the end.
        QVERIFY(red(at(e, 0), 100, 100));
        QVERIFY(red(at(e, 49), 300, 100));
        QCOMPARE(at(e, 0).pixelColor(20, 20), QColor(Qt::black)); // the clip where the animation has nothing
        // Twice the speed: the end at frame 24 and held there.
        set(e, model::kLottieAnimationCategory, QStringLiteral("Playback Speed (%)"), 200);
        QVERIFY(red(at(e, 30), 300, 100));
        set(e, model::kLottieAnimationCategory, QStringLiteral("Playback Speed (%)"), 100);
        // Position X 25% of the frame: 100 pixels right; Rotation 180 turns it about the frame's centre.
        set(e, model::kLottieTransformCategory, QStringLiteral("Position X"), 25);
        QVERIFY(red(at(e, 0), 200, 100));
        set(e, model::kLottieTransformCategory, QStringLiteral("Position X"), 0);
        set(e, model::kLottieTransformCategory, QStringLiteral("Rotation"), 180);
        QVERIFY(red(at(e, 0), 300, 100));
        set(e, model::kLottieTransformCategory, QStringLiteral("Rotation"), 0);
        // Half the scale: the square at a quarter of the way from the centre.
        set(e, model::kLottieTransformCategory, QStringLiteral("Scale X %"), 50);
        QVERIFY(red(at(e, 0), 150, 100));
        QVERIFY(!red(at(e, 0), 100, 100));
        set(e, model::kLottieTransformCategory, QStringLiteral("Scale X %"), 100);
        // Opacity 0: the clip alone; Multiply over black: black.
        set(e, model::kLottieOpacityCategory, QStringLiteral("Opacity"), 0);
        QCOMPARE(at(e, 0).pixelColor(100, 100), QColor(Qt::black));
        set(e, model::kLottieOpacityCategory, QStringLiteral("Opacity"), 100);
        set(e, model::kLottieBlendCategory, QStringLiteral("Blend Mode"), QStringLiteral("Multiply"));
        QCOMPARE(at(e, 0).pixelColor(100, 100), QColor(Qt::black));
        // Without an animation: the clip as it is.
        model::Effect empty;
        empty.category = e.category;
        empty.name = e.name;
        QCOMPARE(at(empty, 0).pixelColor(100, 100), QColor(Qt::black));
        QCOMPARE(media::lottieDefault(QString::fromLatin1(model::kLottieAnimationCategory), QStringLiteral("Repeat Count")).toInt(), 1);
    }

    // The Lottie Editor's text layers (15.8c): read, changed in every text keyframe, new fonts added to the list; the
    // keyframe times for the position bar; fonts found by their own names and drawn.
    void textLayers() {
        QFile f(QStringLiteral(LUMENIS_TEST_DATA "/lottie/title.json"));
        QVERIFY(f.open(QIODevice::ReadOnly));
        const QByteArray title = f.readAll();
        const QList<LottieTextLayer> layers = lottieTextLayers(title);
        QCOMPARE(layers.size(), 1);
        QCOMPARE(layers.first().id, QStringLiteral("layers/0"));
        QCOMPARE(layers.first().name, QStringLiteral("Headline"));
        QCOMPARE(layers.first().text, QStringLiteral("GOAL"));
        QCOMPARE(layers.first().font, QStringLiteral("DejaVuSans"));
        QCOMPARE(layers.first().size, 40.0);
        QVERIFY(lottieTextLayers(box()).isEmpty());
        QCOMPARE(lottieKeyframeTimes(title), (QList<double>{0, 10, 30, 50}));
        QCOMPARE(lottieKeyframeTimes(box()), (QList<double>{0, 49}));

        LottieTextLayer changed = layers.first();
        changed.text = QStringLiteral("WIN");
        changed.font = QStringLiteral("Other-Bold");
        changed.size = 20;
        const QByteArray edited = withLottieText(title, {changed, LottieTextLayer{QStringLiteral("layers/9"), {}, {}, {}, 0}});
        const QList<LottieTextLayer> after = lottieTextLayers(edited);
        QCOMPARE(after.size(), 1);
        QCOMPARE(after.first().text, QStringLiteral("WIN"));
        QCOMPARE(after.first().font, QStringLiteral("Other-Bold"));
        QCOMPARE(after.first().size, 20.0);
        QVERIFY(edited.contains("\"lh\":24"));
        QVERIFY(edited.contains("\"fName\":\"Other-Bold\""));
        QVERIFY(edited.contains("\"fName\":\"DejaVuSans\""));
        QVERIFY(lottieInfo(edited));
        QCOMPARE(withLottieText(QByteArray("garbage"), {changed}), QByteArray("garbage"));

        // Fonts: our own folder holding the system's DejaVu Sans, where there is one.
        const QString dejavu = QStringLiteral("/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf");
        if (!QFile::exists(dejavu)) QSKIP("No DejaVu Sans here to draw text with");
        QTemporaryDir fonts;
        QVERIFY(QFile::copy(dejavu, fonts.filePath(QStringLiteral("DejaVuSans.ttf"))));
        QFile notFont(fonts.filePath(QStringLiteral("broken.ttf")));
        QVERIFY(notFont.open(QIODevice::WriteOnly));
        notFont.write("not a font");
        notFont.close();
        setLottieFontFolders({fonts.path()});
        const QList<LottieFont> found = lottieFonts();
        QCOMPARE(found.size(), 1);
        QCOMPARE(found.first().family, QStringLiteral("DejaVu Sans"));
        QCOMPARE(found.first().name, QStringLiteral("DejaVuSans"));
        // Text shows: white where the headline is, and not once the text is gone.
        const auto whiteIn = [](const QImage& image) {
            int n = 0;
            for (int y = 50; y < 110; ++y)
                for (int x = 30; x < 200; ++x)
                    if (const QColor c = image.pixelColor(x, y); c.alpha() > 200 && c.red() > 200 && c.green() > 200 && c.blue() > 200) ++n;
            return n;
        };
        QVERIFY(whiteIn(lottieFrame(title, 0, QSize(320, 180))) > 100);
        changed.text = QString();
        changed.font.clear();
        changed.size = 0;
        QCOMPARE(whiteIn(lottieFrame(withLottieText(title, {changed}), 0, QSize(320, 180))), 0);
        setLottieFontFolders({});
    }

    void notLottie() {
        QVERIFY(!lottieInfo(QByteArray("{\"not\": \"lottie\"}")));
        QVERIFY(!lottieInfo(QByteArray("garbage")));
        QVERIFY(lottieFrame(QByteArray("garbage"), 0, QSize(10, 10)).isNull());
        QVERIFY(lottieFrame(box(), 0, QSize()).isNull());
        QVERIFY(lottieFrame(box(), 0, QSize(20000, 10)).isNull());
    }
};

QTEST_GUILESS_MAIN(TestLottie)
#include "tst_lottie.moc"
