// Who spoke when (Phase 14; docs/spec/diarization.md): a diarization engine's speakers given to a transcript's words
// (model::linesBySpeaker), lumenis-diarize's output read, a clip transcribed with its speakers told apart
// through stand-in engines, and SherpaDiarizer running a stand-in lumenis-diarize. The real engine is checked by
// scripts/check-diarization.py (the workflow "Speaker diarization engine" and the release's installer gates).
#include "lumenis/media/diarization.h"
#include "lumenis/media/link.h"
#include "lumenis/media/media.h"
#include "lumenis/media/transcription.h"

#include <QFile>
#include <QTemporaryDir>
#include <QTest>

#include <cmath>
#include <stdexcept>

using namespace lumenis;

namespace {

model::EngineWord word(const char* text, double start, double end, bool turnAfter = false) {
    return {QString::fromLatin1(text), start, end, turnAfter};
}

QStringList speakersOf(const QList<model::TranscriptLine>& lines) {
    QStringList out;
    for (const model::TranscriptLine& l : lines) out << QStringLiteral("%1:%2").arg(l.speaker).arg(l.text());
    return out;
}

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

// Hears four words, with a speaker turn where there is none (a diarizer's speakers must win over it).
class FakeTranscriber : public ext::TranscriptionProvider {
public:
    ext::ProviderInfo info() const override { return {"test.words", "Words", ext::Category::Transcription, ext::LicenseTier::OpenSource, "", ""}; }
    ext::Transcript transcribe(std::span<const float>, int, const ext::TranscriptionOptions&, const ext::TranscriptionProgress& progress) override {
        if (progress) progress(0.5);
        ext::Transcript t;
        t.words = {{"Hello", 0.1, 0.4, 1.0f, true}, {"there.", 0.5, 0.9, 1.0f, false}, {"Hi.", 1.2, 1.5, 1.0f, false},
                   {"Again.", 2.2, 2.6, 1.0f, false}};
        return t;
    }
};

// Finds speakers 7, 3 and 7 again (an engine's own numbers), or fails when told to.
class FakeDiarizer : public ext::DiarizationProvider {
public:
    ext::ProviderInfo info() const override { return {"test.speakers", "Speakers", ext::Category::Diarization, ext::LicenseTier::OpenSource, "", ""}; }
    std::vector<ext::SpeakerSegment> diarize(std::span<const float> samples, int sampleRate, const ext::DiarizationOptions& options,
                                             const ext::DiarizationProgress& progress) override {
        seconds = static_cast<double>(samples.size()) / sampleRate;
        asked = options.speakers;
        if (progress && !progress(0.5)) return {};
        if (failing) throw std::runtime_error("the models could not be loaded");
        return {{0.0, 1.0, 7}, {1.1, 2.0, 3}, {2.1, 3.0, 7}};
    }
    double seconds = 0;
    int asked = -1;
    bool failing = false;
};

} // namespace

class TestDiarization : public QObject {
    Q_OBJECT

private slots:
    // Each word takes the speaker covering most of it; IDs in the order the speakers first speak; a line ends where the
    // speaker changes; the transcription engine's own turns are not used once there are spans.
    void speakersGivenToWords() {
        const QList<model::EngineWord> words{word("Good", 0.0, 0.3, true), word("morning.", 0.3, 0.8), word("Hello", 1.0, 1.3),
                                             word("to", 1.3, 1.5), word("you.", 1.5, 1.9), word("Thanks.", 2.0, 2.4)};
        // Engine speakers 5, then 2, then 5 again; "to" mostly in 2's span though it touches 5's.
        const QList<model::SpeakerSpan> spans{{0.0, 0.9, 5}, {0.95, 1.95, 2}, {1.95, 2.5, 5}};
        QCOMPARE(speakersOf(model::linesBySpeaker(words, spans)),
                 (QStringList{QStringLiteral("1:Good morning."), QStringLiteral("2:Hello to you."), QStringLiteral("1:Thanks.")}));
        // A word no span touches takes the nearest within a second; before any, the first speaker found.
        const QList<model::EngineWord> gaps{word("Um", 0.0, 0.2), word("yes.", 3.0, 3.4), word("No.", 3.6, 3.9), word("Ah.", 9.0, 9.2)};
        const QList<model::SpeakerSpan> later{{2.9, 3.5, 4}, {3.55, 4.0, 1}};
        QCOMPARE(speakersOf(model::linesBySpeaker(gaps, later)),
                 (QStringList{QStringLiteral("1:Um"), QStringLiteral("1:yes."), QStringLiteral("2:No."), QStringLiteral("2:Ah.")}));
        // A pause still ends a line of one speaker.
        const QList<model::EngineWord> paused{word("One.", 0.0, 0.5), word("Two.", 4.0, 4.5)};
        QCOMPARE(model::linesBySpeaker(paused, {{0.0, 5.0, 0}}).size(), qsizetype(2));
        // No spans, or none near the words: as before, the engine's turns.
        QCOMPARE(model::linesBySpeaker(words, {}), model::transcriptLines(words));
        QCOMPARE(model::linesBySpeaker(words, {{50.0, 51.0, 0}}), model::transcriptLines(words));
    }

    // Identify Speakers Again (14.3): named speakers and lines the user set keep their speakers; the others are given
    // again, split where the speaker changes, an engine speaker heard over kept lines becoming that kept speaker and the
    // others new IDs after the kept and named ones. The flag survives saving.
    void reidentifiesKeepingTheUsers() {
        model::Transcript t;
        t.mob = QStringLiteral("m");
        t.lines = {{1, {{QStringLiteral("One"), 0.0, 0.5}, {QStringLiteral("two."), 0.6, 1.0}}, false},
                   {2, {{QStringLiteral("Three"), 1.2, 1.6}, {QStringLiteral("four."), 2.4, 2.8}}, false},
                   {1, {{QStringLiteral("Five."), 3.2, 3.6}}, false},
                   {2, {{QStringLiteral("Six."), 4.2, 4.6}}, false}};
        QVERIFY(model::renameSpeaker(t, 1, QStringLiteral("Ana"))); // lines 0 and 2 are Ana's: kept
        QVERIFY(model::correctSpeaker(t, 3, 2));                    // the user set line 3: kept
        QVERIFY(t.lines[3].speakerSet && !t.lines[1].speakerSet);
        // The engine: label 4 over Ana's lines, label 8 over "Three" and "Six." (2's), label 9 over "four.".
        const QList<model::SpeakerSpan> spans{{0.0, 1.1, 4}, {1.1, 2.0, 8}, {2.0, 3.0, 9}, {3.1, 3.7, 4}, {4.1, 4.7, 8}};
        QVERIFY(model::reidentifySpeakers(t, spans));
        QStringList got;
        for (const model::TranscriptLine& l : t.lines) got << QStringLiteral("%1:%2").arg(l.speaker).arg(l.text());
        QCOMPARE(got, (QStringList{QStringLiteral("1:One two."), QStringLiteral("2:Three"), QStringLiteral("3:four."),
                                   QStringLiteral("1:Five."), QStringLiteral("2:Six.")}));
        QCOMPARE(t.speakerName(1), QStringLiteral("Ana"));
        // Again with the same spans: nothing changes; no spans or none near: false.
        QVERIFY(!model::reidentifySpeakers(t, spans));
        QVERIFY(!model::reidentifySpeakers(t, {}));
        QVERIFY(!model::reidentifySpeakers(t, {{50.0, 51.0, 0}}));
        // Saved and read back with the flag.
        const auto back = model::Transcript::fromJson(t.toJson());
        QVERIFY(back);
        QCOMPARE(back->lines, t.lines);
        QVERIFY(back->lines.last().speakerSet);
    }

    void parsesDiarizerOutput() {
        const auto segments = media::parseDiarizationJson(
            R"({"speakers": 2, "segments": [{"start": 4.2, "end": 6.0, "speaker": 1}, {"start": 0.03, "end": 4.1, "speaker": 0},
                {"start": 7.0, "speaker": 1}]})");
        QCOMPARE(segments.size(), std::size_t(2)); // the third has no end
        QCOMPARE(segments[0].startSeconds, 0.03);  // sorted by start
        QCOMPARE(segments[0].speaker, 0);
        QCOMPARE(segments[1].endSeconds, 6.0);
        QVERIFY(media::parseDiarizationJson("not json").empty());
    }

    // transcribeClip with a diarizer: the clip's sound to both engines, the speakers from the diarizer, progress in two
    // parts; a diarizer that fails leaves the transcript with the transcription engine's turns and says why.
    void transcribesWithSpeakers() {
        QTemporaryDir dir;
        const QString wav = dir.filePath(QStringLiteral("talk.wav"));
        QVERIFY(writeTone(wav, 3.0));
        media::LinkOptions o;
        o.editRate = Rational(25);
        const QList<model::BinItem> clips = media::linkFiles({wav}, o);
        QCOMPARE(clips.size(), qsizetype(1));
        FakeTranscriber transcriber;
        FakeDiarizer diarizer;
        media::SpeakerIdentification speakers;
        speakers.engine = &diarizer;
        speakers.options.speakers = 2;
        QList<double> fractions;
        QString error, speakersError;
        const auto t = media::transcribeClip(clips[0], transcriber, {}, [&](double f) { fractions << f; return true; }, &error,
                                             speakers, &speakersError);
        QVERIFY2(t, qPrintable(error));
        QVERIFY(speakersError.isEmpty());
        QVERIFY(std::abs(diarizer.seconds - 3.0) < 0.05);
        QCOMPARE(diarizer.asked, 2);
        QCOMPARE(speakersOf(t->lines), (QStringList{QStringLiteral("1:Hello there."), QStringLiteral("2:Hi."), QStringLiteral("1:Again.")}));
        QVERIFY(fractions.contains(0.4) && fractions.contains(0.9) && fractions.last() == 1.0);
        QVERIFY(std::is_sorted(fractions.cbegin(), fractions.cend()));

        diarizer.failing = true;
        const auto kept = media::transcribeClip(clips[0], transcriber, {}, {}, &error, speakers, &speakersError);
        QVERIFY(kept);
        QCOMPARE(speakersError, QStringLiteral("the models could not be loaded"));
        // The transcription engine's turn after "Hello" (tinydiarize's), as without a diarizer.
        QCOMPARE(speakersOf(kept->lines), (QStringList{QStringLiteral("1:Hello"), QStringLiteral("2:there. Hi. Again.")}));

        // Cancelled while telling the speakers apart: no transcript.
        diarizer.failing = false;
        QVERIFY(!media::transcribeClip(clips[0], transcriber, {}, [](double f) { return f < 0.85; }, &error, speakers));
    }

    // SherpaDiarizer with a stand-in lumenis-diarize: its arguments, progress lines and JSON, and its failures.
    void runsLumenisDiarize() {
#ifdef Q_OS_WIN
        QSKIP("The stand-in lumenis-diarize is a shell script.");
#else
        QTemporaryDir dir;
        const QString tool = dir.filePath(QStringLiteral("lumenis-diarize"));
        const QString argsFile = dir.filePath(QStringLiteral("args.txt"));
        QFile script(tool);
        QVERIFY(script.open(QIODevice::WriteOnly));
        script.write(QStringLiteral("#!/bin/sh\necho \"$@\" > '%1'\necho 'progress 1 2' >&2\necho 'progress 2 2' >&2\n"
                                    "echo '{\"speakers\": 2, \"segments\": [{\"start\": 0.5, \"end\": 1.5, \"speaker\": 1}]}'\n")
                         .arg(argsFile).toUtf8());
        script.close();
        QVERIFY(script.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner));
        // The models beside it.
        for (const char* name : {media::kSegmentationModel, media::kEmbeddingModel}) {
            QFile m(dir.filePath(QString::fromLatin1(name)));
            QVERIFY(m.open(QIODevice::WriteOnly));
        }
        qputenv("LUMENIS_DIARIZE", tool.toLocal8Bit());
        media::SherpaDiarizer provider;
        QVERIFY2(provider.probe().available, provider.probe().reason.c_str());
        QCOMPARE(media::diarizationModels(), QDir(dir.path()).absolutePath());
        std::vector<float> samples(48000, 0.1f);
        ext::DiarizationOptions options;
        options.speakers = 3;
        options.threshold = 0.4;
        const auto segments = provider.diarize(samples, 48000, options, {});
        QCOMPARE(segments.size(), std::size_t(1));
        QCOMPARE(segments[0].speaker, 1);
        QFile args(argsFile);
        QVERIFY(args.open(QIODevice::ReadOnly));
        const QString line = QString::fromUtf8(args.readAll());
        QVERIFY2(line.contains(QStringLiteral("--speakers 3")) && line.contains(QStringLiteral("--threshold 0.4")) &&
                     line.contains(QString::fromLatin1(media::kEmbeddingModel)) && line.trimmed().endsWith(QStringLiteral(".wav")),
                 qPrintable(line));
        // A failing program: its last line (not a progress line) is the reason.
        QVERIFY(script.open(QIODevice::WriteOnly | QIODevice::Truncate));
        script.write("#!/bin/sh\necho 'progress 0 4' >&2\necho 'lumenis-diarize: the models could not be loaded (a, b)' >&2\nexit 1\n");
        script.close();
        try {
            provider.diarize(samples, 48000, {}, {});
            QFAIL("no exception");
        } catch (const std::runtime_error& e) {
            QCOMPARE(QString::fromUtf8(e.what()),
                     QStringLiteral("lumenis-diarize failed (exit code 1): lumenis-diarize: the models could not be loaded (a, b)"));
        }
        // Not found: the reasons say what to do.
        qputenv("LUMENIS_DIARIZE", dir.filePath(QStringLiteral("missing")).toLocal8Bit());
        QVERIFY(QString::fromStdString(media::SherpaDiarizer().probe().reason).startsWith(QStringLiteral("LUMENIS_DIARIZE names ")));
        QFile::remove(dir.filePath(QString::fromLatin1(media::kEmbeddingModel)));
        qputenv("LUMENIS_DIARIZE", tool.toLocal8Bit());
        if (media::diarizationModels().isEmpty()) {
            QVERIFY(QString::fromStdString(media::SherpaDiarizer().probe().reason).contains(QString::fromLatin1(media::kEmbeddingModel)));
        }
        qunsetenv("LUMENIS_DIARIZE");
#endif
    }
};

QTEST_GUILESS_MAIN(TestDiarization)
#include "tst_diarization.moc"
