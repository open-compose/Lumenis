// Speech to text for transcripts (lumenis/media/transcription.h): whisper-cli's JSON, a clip transcribed through a
// provider, and whisper-cli run through a stand-in program.
#include "lumenis/media/link.h"
#include "lumenis/media/media.h"
#include "lumenis/media/transcription.h"

#include <QFile>
#include <QTemporaryDir>
#include <QStandardPaths>
#include <QTest>

#include <stdexcept>

#include <cmath>

using namespace lumenis;

namespace {

const char kWhisperJson[] = R"({
  "result": {"language": "en"},
  "transcription": [
    {"offsets": {"from": 0, "to": 400}, "text": " Hello"},
    {"offsets": {"from": 400, "to": 900}, "text": " there.", "speaker_turn_next": true},
    {"offsets": {"from": 1200, "to": 1500}, "text": " Hi [_TT_150]"},
    {"offsets": {"from": 1500, "to": 1500}, "text": ""}
  ]})";

bool writeTone(const QString& path, double seconds) {
    std::vector<float> samples(static_cast<std::size_t>(seconds * 48000));
    for (std::size_t i = 0; i < samples.size(); ++i) samples[i] = 0.3f * static_cast<float>(std::sin(static_cast<double>(i) * 0.05));
    media::WriterSettings ws;
    ws.format = QStringLiteral("wav");
    ws.audioCodec = QStringLiteral("pcm_f32le");
    ws.channels = 1;
    ws.sampleRate = 48000;
    media::MediaWriter w;
    return w.open(path, ws) && w.writeAudio(samples.data(), static_cast<int>(samples.size())) && w.finish();
}

// A provider that hears two words, and how many samples it was given.
class FakeProvider : public ext::TranscriptionProvider {
public:
    ext::ProviderInfo info() const override { return {"test.fake", "Fake", ext::Category::Transcription, ext::LicenseTier::OpenSource, "", ""}; }
    ext::Transcript transcribe(std::span<const float> samples, int sampleRate, const ext::TranscriptionOptions& options,
                               const ext::TranscriptionProgress&) override {
        seconds = static_cast<double>(samples.size()) / sampleRate;
        language = options.language;
        ext::Transcript t;
        t.language = "en";
        t.words = {{"Good", 0.2, 0.5, 1.0f, false}, {"morning.", 0.6, 1.1, 1.0f, false}};
        return t;
    }
    double seconds = 0;
    std::string language;
};

} // namespace

class TestTranscription : public QObject {
    Q_OBJECT

private slots:
    void parsesWhisperJson() {
        QString language;
        const QList<model::EngineWord> words = media::parseWhisperJson(kWhisperJson, &language);
        QCOMPARE(language, QStringLiteral("en"));
        QCOMPARE(words.size(), qsizetype(3));
        QCOMPARE(words[0].text, QStringLiteral("Hello"));
        QCOMPARE(words[1].end, 0.9);
        QVERIFY(words[1].turnAfter);
        QCOMPARE(words[2].text, QStringLiteral("Hi"));
        QVERIFY(words[2].turnAfter);
        QVERIFY(media::parseWhisperJson("not json").isEmpty());
    }

    void transcribesAClip() {
        QTemporaryDir dir;
        const QString wav = dir.filePath(QStringLiteral("talk.wav"));
        QVERIFY(writeTone(wav, 3.0));
        media::LinkOptions o;
        o.editRate = Rational(25);
        const QList<model::BinItem> clips = media::linkFiles({wav}, o);
        QCOMPARE(clips.size(), qsizetype(1));
        FakeProvider provider;
        ext::TranscriptionOptions options;
        options.language = "fr";
        QString error;
        const auto t = media::transcribeClip(clips[0], provider, options, {}, &error);
        QVERIFY2(t, qPrintable(error));
        QVERIFY(std::abs(provider.seconds - 3.0) < 0.05);
        QCOMPARE(provider.language, std::string("fr"));
        QCOMPARE(t->mob, QString::fromStdString(model::mobIdOf(clips[0]).toString()));
        QCOMPARE(t->lines.size(), qsizetype(1));
        QCOMPARE(t->lines[0].text(), QStringLiteral("Good morning."));
        // Cancelled.
        QVERIFY(!media::transcribeClip(clips[0], provider, options, [](double) { return false; }, &error));
    }

    // WhisperProvider with a stand-in whisper-cli that writes the JSON above where -of says.
    void runsWhisperCli() {
#ifdef Q_OS_WIN
        QSKIP("The stand-in whisper-cli is a shell script.");
#else
        QTemporaryDir dir;
        const QString tool = dir.filePath(QStringLiteral("whisper-cli"));
        QFile script(tool);
        QVERIFY(script.open(QIODevice::WriteOnly));
        script.write("#!/bin/sh\nout=\"\"\nwhile [ $# -gt 0 ]; do [ \"$1\" = \"-of\" ] && out=\"$2\"; shift; done\ncat > \"$out.json\" <<'EOF'\n");
        script.write(kWhisperJson);
        script.write("\nEOF\n");
        script.close();
        QVERIFY(script.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner));
        const QString model = dir.filePath(QStringLiteral("ggml-small.en-tdrz.bin"));
        QFile m(model);
        QVERIFY(m.open(QIODevice::WriteOnly));
        m.close();
        qputenv("LUMENIS_WHISPER", tool.toLocal8Bit());
        qputenv("LUMENIS_WHISPER_MODEL", model.toLocal8Bit());
        media::WhisperProvider provider;
        QVERIFY2(provider.probe().available, provider.probe().reason.c_str());
        std::vector<float> samples(16000, 0.1f);
        const ext::Transcript t = provider.transcribe(samples, 16000, {}, {});
        QCOMPARE(t.language, std::string("en"));
        QCOMPARE(t.words.size(), std::size_t(3));
        QVERIFY(t.words[1].speakerTurnAfter);
        // A whisper-cli that fails: its last line is the reason, thrown for transcribeClip to tell the user.
        QVERIFY(script.open(QIODevice::WriteOnly | QIODevice::Truncate));
        script.write("#!/bin/sh\necho 'whisper_init: loading model' >&2\necho 'error: failed to initialize whisper context' >&2\necho 'usage: whisper-cli [options]' >&2\nexit 3\n");
        script.close();
        try {
            provider.transcribe(samples, 16000, {}, {});
            QFAIL("no exception");
        } catch (const std::runtime_error& e) {
            QCOMPARE(QString::fromUtf8(e.what()), QStringLiteral("whisper-cli failed (exit code 3): error: failed to initialize whisper context"));
        }
        // Not found: the reasons say what to do.
        qputenv("LUMENIS_WHISPER", dir.filePath(QStringLiteral("missing")).toLocal8Bit());
        QVERIFY(QString::fromStdString(media::WhisperProvider().probe().reason).startsWith(QStringLiteral("LUMENIS_WHISPER names ")));
        qputenv("LUMENIS_WHISPER", tool.toLocal8Bit());
        qputenv("LUMENIS_WHISPER_MODEL", dir.filePath(QStringLiteral("missing.bin")).toLocal8Bit());
        QVERIFY(QString::fromStdString(media::WhisperProvider().probe().reason).startsWith(QStringLiteral("LUMENIS_WHISPER_MODEL names ")));
        qunsetenv("LUMENIS_WHISPER");
        qunsetenv("LUMENIS_WHISPER_MODEL");
        if (media::whisperExecutable().isEmpty()) {
            const QString reason = QString::fromStdString(media::WhisperProvider().probe().reason);
            QVERIFY2(reason.contains(QDir::toNativeSeparators(media::whisperFolder())), qPrintable(reason));
        }
#endif
    }

    // whisper-cli and any ggml-*.bin model in the user's "Whisper" folder are found without environment variables.
    void whisperFolder() {
#ifdef Q_OS_WIN
        QSKIP("The stand-in whisper-cli is a shell script.");
#else
        QStandardPaths::setTestModeEnabled(true);
        QDir folder(media::whisperFolder());
        QVERIFY(folder.removeRecursively() || !folder.exists());
        QVERIFY(QDir().mkpath(folder.path()));
        QFile tool(folder.filePath(QStringLiteral("whisper-cli")));
        QVERIFY(tool.open(QIODevice::WriteOnly));
        tool.write("#!/bin/sh\nexit 0\n");
        tool.close();
        QVERIFY(tool.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner));
        QCOMPARE(media::whisperExecutable(), tool.fileName());
        QVERIFY(media::whisperModel().isEmpty());
        QFile small(folder.filePath(QStringLiteral("ggml-small.bin")));
        QVERIFY(small.open(QIODevice::WriteOnly));
        small.close();
        QCOMPARE(media::whisperModel(), small.fileName());
        QFile base(folder.filePath(QStringLiteral("ggml-base.bin")));
        QVERIFY(base.open(QIODevice::WriteOnly));
        base.close();
        QCOMPARE(media::whisperModel(), small.fileName()); // the larger model
        QVERIFY(media::WhisperProvider().probe().available);
        folder.removeRecursively();
        QStandardPaths::setTestModeEnabled(false);
#endif
    }

    // The largest model found is used (tiny < base < small < medium < large; full precision before quantised; turbo
    // after its plain version; the newer large version), unless the Transcript setting names one that is there.
    void modelChoice() {
#ifdef Q_OS_WIN
        QSKIP("The stand-in whisper-cli is a shell script.");
#else
        QStandardPaths::setTestModeEnabled(true);
        QDir folder(media::whisperFolder());
        folder.removeRecursively();
        QVERIFY(QDir().mkpath(folder.path()));
        const QStringList names{QStringLiteral("ggml-base.bin"),         QStringLiteral("ggml-small.en.bin"),
                                QStringLiteral("ggml-medium-q5_0.bin"),  QStringLiteral("ggml-large-v3-turbo.bin"),
                                QStringLiteral("ggml-large-v2.bin"),     QStringLiteral("ggml-large-v3.bin"),
                                QStringLiteral("ggml-medium.bin"),       QStringLiteral("not-a-model.bin")};
        for (const QString& n : names) {
            QFile f(folder.filePath(n));
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write("x");
        }
        QStringList found;
        for (const QString& path : media::whisperModels()) found << QFileInfo(path).fileName();
        QCOMPARE(found, (QStringList{QStringLiteral("ggml-large-v3.bin"), QStringLiteral("ggml-large-v2.bin"),
                                     QStringLiteral("ggml-large-v3-turbo.bin"), QStringLiteral("ggml-medium.bin"),
                                     QStringLiteral("ggml-medium-q5_0.bin"), QStringLiteral("ggml-small.en.bin"),
                                     QStringLiteral("ggml-base.bin")}));
        QCOMPARE(QFileInfo(media::whisperModel()).fileName(), QStringLiteral("ggml-large-v3.bin"));
        media::setWhisperModelChoice(QStringLiteral("ggml-small.en.bin"));
        QCOMPARE(QFileInfo(media::whisperModel()).fileName(), QStringLiteral("ggml-small.en.bin"));
        // A model no longer there: the largest again.
        media::setWhisperModelChoice(QStringLiteral("ggml-tiny.bin"));
        QCOMPARE(QFileInfo(media::whisperModel()).fileName(), QStringLiteral("ggml-large-v3.bin"));
        media::setWhisperModelChoice({});
        // LUMENIS_WHISPER_MODEL names one outright.
        qputenv("LUMENIS_WHISPER_MODEL", folder.filePath(QStringLiteral("ggml-base.bin")).toLocal8Bit());
        QCOMPARE(QFileInfo(media::whisperModel()).fileName(), QStringLiteral("ggml-base.bin"));
        qunsetenv("LUMENIS_WHISPER_MODEL");
        folder.removeRecursively();
        QStandardPaths::setTestModeEnabled(false);
#endif
    }
};

QTEST_GUILESS_MAIN(TestTranscription)
#include "tst_transcription.moc"
