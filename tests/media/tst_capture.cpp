// Capture from tape (16.5; lumenis/media/capture.h): frames recorded onto a folder tape through the Digital Cut deck are
// read back by the capture deck and captured as managed media with the tape's name and timecode.
#include "lumenis/media/capture.h"
#include "lumenis/media/link.h"
#include "lumenis/media/managed.h"
#include "lumenis/media/media.h"
#include "lumenis/media/tape_deck.h"

#include <QDir>
#include <QImage>
#include <QTemporaryDir>
#include <QtTest>

using namespace lumenis;
using namespace lumenis::media;

namespace {

QColor colourOf(int frame) { return QColor::fromHsv((frame * 37) % 360, 200, 60 + (frame * 9) % 180); }

// Records `frames` frames of colour and a tone onto the tape at timecode `in`.
void record(const QString& folder, std::int64_t in, int frames) {
    FolderTapeDeckProvider decks;
    std::string why;
    auto session = decks.open(QFileInfo(folder).absoluteFilePath().toStdString(), &why);
    QVERIFY2(session, why.c_str());
    ext::DeckRecording r;
    r.in = in;
    r.width = 128;
    r.height = 72;
    r.channels = 2;
    QVERIFY2(session->beginRecord(r, &why), why.c_str());
    std::vector<float> sound(1920 * 2);
    for (int f = 0; f < frames; ++f) {
        QImage frame(128, 72, QImage::Format_RGBA8888);
        frame.fill(colourOf(f));
        for (int i = 0; i < 1920; ++i) {
            sound[static_cast<std::size_t>(i) * 2] = 0.25f;  // channel 1: a level
            sound[static_cast<std::size_t>(i) * 2 + 1] = -0.5f;
        }
        QVERIFY2(session->writeFrame(frame.constBits(), static_cast<int>(frame.bytesPerLine()), sound.data(), 1920, &why), why.c_str());
    }
    QVERIFY2(session->finish(&why), why.c_str());
}

bool near(const QImage& image, const QColor& c, int tolerance) {
    const QColor got = image.pixelColor(image.width() / 2, image.height() / 2);
    return std::abs(got.red() - c.red()) <= tolerance && std::abs(got.green() - c.green()) <= tolerance &&
           std::abs(got.blue() - c.blue()) <= tolerance;
}

} // namespace

class TestCapture : public QObject {
    Q_OBJECT
private slots:
    void captureFromTape() {
        QTemporaryDir dir;
        const QString tapeFolder = dir.filePath(QStringLiteral("Deck1"));
        QVERIFY(QDir().mkpath(tapeFolder));
        // One hour in at 25 fps.
        const std::int64_t hour = 25 * 3600;
        record(tapeFolder, hour, 20);
        setTapeName(tapeFolder, QStringLiteral("TAPE_001"));

        FolderTapeCaptureProvider captures;
        QCOMPARE(captures.decks().size(), std::size_t(0)); // no folders registered yet
        setTapeDeckFolders({tapeFolder});
        QCOMPARE(captures.decks().size(), std::size_t(1));
        std::string why;
        auto deck = captures.openPlayback(captures.decks().front().id, &why);
        QVERIFY2(deck, why.c_str());
        const ext::DeckTape tape = deck->tape();
        QCOMPARE(QString::fromStdString(tape.name), QStringLiteral("TAPE_001"));
        QCOMPARE(tape.first, hour);
        QCOMPARE(tape.end, hour + 20);
        QCOMPARE(tape.width, 128);
        QCOMPARE(tape.channels, 2);

        // Blank tape reads as black and silence.
        std::vector<unsigned char> rgba;
        std::vector<float> sound;
        int w = 0;
        int h = 0;
        QVERIFY(deck->read(hour - 5, rgba, w, h, sound, &why));
        QCOMPARE(int(rgba[0]), 0);
        QCOMPARE(sound.size(), std::size_t(1920 * 2));
        QCOMPARE(sound[0], 0.0f);

        // Frames 5 to 12 captured, picture and channel 2 only.
        MediaCreation creation;
        creation.raster = QSize(256, 144);
        creation.resolution = *findResolution(QStringLiteral("dnx_lb"));
        creation.videoDrive = dir.path();
        creation.audioDrive = dir.path();
        CaptureRequest request;
        request.name = QStringLiteral("Interview");
        request.comment = QStringLiteral("good take");
        request.in = hour + 5;
        request.out = hour + 12;
        request.audio = {2};
        QString error;
        const auto clip = captureClip(*deck, request, creation, &error);
        QVERIFY2(clip, qPrintable(error));
        QCOMPARE(clip->name, QStringLiteral("Interview"));
        QCOMPARE(clip->fields.value(QStringLiteral("Tape")), QStringLiteral("TAPE_001"));
        QCOMPARE(clip->fields.value(QStringLiteral("Comments")), QStringLiteral("good take"));
        QCOMPARE(clip->fields.value(QStringLiteral("Start")), QStringLiteral("01:00:00:05"));
        const auto link = linkOf(*clip);
        QVERIFY(link && link->isManaged());
        QCOMPARE(clip->durationFrames, std::int64_t(8));
        FrameCache cache;
        QVERIFY(near(cache.frame(*clip, 0), colourOf(5), 16));
        QVERIFY(near(cache.frame(*clip, 7), colourOf(12), 16));
        // The one audio track is the tape's channel 2.
        QCOMPARE(clip->fields.value(QStringLiteral("Tracks")), QStringLiteral("V1 A1"));
        AudioReader audio;
        QVERIFY(audio.open(link->audioFile(0), link->channelOf(0)->first));
        const auto heard = audio.samples(100, 1);
        QVERIFY(!heard.empty() && std::abs(heard.front() + 0.5f) < 0.01f);

        // Stopping part way keeps what was captured when asked to (on-the-fly).
        request.in = hour;
        request.out = hour + 19;
        request.audio = {};
        request.keepOnCancel = true;
        int seen = 0;
        request.progress = [&](double) { return ++seen < 4; };
        const auto partial = captureClip(*deck, request, creation, &error);
        QVERIFY2(partial, qPrintable(error));
        QCOMPARE(partial->durationFrames, std::int64_t(4));
        // ... and drops it otherwise.
        seen = 0;
        request.keepOnCancel = false;
        QVERIFY(!captureClip(*deck, request, creation, &error));
        QVERIFY(error.contains(QStringLiteral("stopped")));
        // Refusals.
        request.progress = {};
        request.video = false;
        QVERIFY(!captureClip(*deck, request, creation, &error));
        setTapeDeckFolders({});
    }
};

QTEST_GUILESS_MAIN(TestCapture)
#include "tst_capture.moc"
