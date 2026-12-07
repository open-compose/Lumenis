// whisper-cli as the transcription engine, and clips to transcripts (lumenis/media/transcription.h).
#include "lumenis/media/transcription.h"

#include "lumenis/core/branding.h"
#include "lumenis/media/waveform_sync.h"

#include "speech_audio.h"

#include <QCoreApplication>
#include <QDataStream>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QStandardPaths>
#include <QTemporaryDir>

#include <algorithm>
#include <cmath>
#include <mutex>
#include <stdexcept>

namespace lumenis::media {

namespace detail {

std::vector<float> resampledSpeech(std::span<const float> in, int from, int to) {
    if (from == to || from <= 0 || in.empty()) return {in.begin(), in.end()};
    const auto count = static_cast<std::size_t>(static_cast<double>(in.size()) * to / from);
    std::vector<float> out(count);
    const double step = static_cast<double>(from) / to;
    for (std::size_t i = 0; i < count; ++i) {
        const double x = static_cast<double>(i) * step;
        const auto j = static_cast<std::size_t>(x);
        const float a = in[std::min(j, in.size() - 1)];
        const float b = in[std::min(j + 1, in.size() - 1)];
        const auto t = static_cast<float>(x - static_cast<double>(j));
        out[i] = a + (b - a) * t;
    }
    return out;
}

bool writeSpeechWav(const QString& path, const std::vector<float>& samples, int rate) {
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly)) return false;
    QDataStream out(&f);
    out.setByteOrder(QDataStream::LittleEndian);
    const auto bytes = static_cast<quint32>(samples.size() * 2);
    out.writeRawData("RIFF", 4);
    out << quint32(36 + bytes);
    out.writeRawData("WAVEfmt ", 8);
    out << quint32(16) << quint16(1) << quint16(1) << quint32(rate) << quint32(rate * 2) << quint16(2) << quint16(16);
    out.writeRawData("data", 4);
    out << bytes;
    for (const float s : samples) out << static_cast<qint16>(std::lround(std::clamp(s, -1.0f, 1.0f) * 32767.0f));
    return out.status() == QDataStream::Ok;
}

} // namespace detail

QString whisperFolder() {
    return QDir(QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation)).filePath(QStringLiteral("Whisper"));
}

QStringList bundledWhisperFolders() {
    if (!QCoreApplication::instance()) return {};
    const QDir app(QCoreApplication::applicationDirPath());
    // Where the packages put it (cmake/Whisper.cmake): Windows and the .zip "whisper" beside the executable, the macOS
    // bundle's Contents/MacOS (the program) and Contents/Resources/whisper (the model), Linux's libexec/<name>/whisper.
    return {app.filePath(QStringLiteral("whisper")), app.absolutePath(),
            app.filePath(QStringLiteral("../Resources/whisper")),
            app.filePath(QStringLiteral("../libexec/%1/whisper").arg(QString::fromUtf8(branding::kExecutableName)))};
}

QString whisperExecutable() {
    const QString env = qEnvironmentVariable("LUMENIS_WHISPER");
    if (!env.isEmpty()) return QFileInfo(env).isExecutable() ? env : QString();
    const QString name = QStringLiteral("whisper-cli");
    // The user's own first (a build they put there), then the one the package carries.
    const QStringList folders = QStringList{whisperFolder()} + bundledWhisperFolders();
    for (const QString& folder : folders) {
        if (const QString found = QStandardPaths::findExecutable(name, {folder}); !found.isEmpty()) return found;
    }
    if (const QString found = QStandardPaths::findExecutable(name); !found.isEmpty()) return found;
    // An application opened from the Finder does not get the shell's PATH, so Homebrew's folders are not on it
    // (`brew install whisper-cpp` puts whisper-cli in /opt/homebrew/bin on Apple silicon).
#ifdef Q_OS_MACOS
    return QStandardPaths::findExecutable(name, {QStringLiteral("/opt/homebrew/bin"), QStringLiteral("/usr/local/bin")});
#else
    return {};
#endif
}

namespace {

// setWhisperModelChoice(), written on the UI thread and read where transcription runs (the Background Queue's thread).
std::mutex chosenMutex;
QString chosenModel;

// whisper.cpp's model names (models/README.md): "ggml-<size>[.en][-<version>][-turbo][-q<n>_<m>][-tdrz].bin".
struct ModelRank {
    int size = 0;      // tiny 1, base 2, small 3, medium 4, large 5; 0 for a name we do not know
    int version = 0;   // large-v1/v2/v3
    bool turbo = false;
    bool quantised = false;
    qint64 bytes = 0;
};

ModelRank rankOf(const QFileInfo& file) {
    ModelRank r;
    const QString name = file.fileName().toLower();
    const QStringList sizes{QStringLiteral("tiny"), QStringLiteral("base"), QStringLiteral("small"), QStringLiteral("medium"),
                            QStringLiteral("large")};
    for (int i = 0; i < sizes.size(); ++i) {
        if (name.startsWith(QStringLiteral("ggml-") + sizes.at(i))) r.size = i + 1;
    }
    for (int v = 9; v >= 1; --v) {
        if (name.contains(QStringLiteral("-v%1").arg(v))) {
            r.version = v;
            break;
        }
    }
    r.turbo = name.contains(QStringLiteral("turbo"));
    r.quantised = name.contains(QStringLiteral("-q"));
    r.bytes = file.size();
    return r;
}

// Better first: the bigger model; full precision over quantised; turbo (a faster, smaller decoder) after its plain
// version; the newer large version; then the bigger file.
bool better(const QFileInfo& a, const QFileInfo& b) {
    const ModelRank x = rankOf(a);
    const ModelRank y = rankOf(b);
    if (x.size != y.size) return x.size > y.size;
    if (x.quantised != y.quantised) return !x.quantised;
    if (x.turbo != y.turbo) return !x.turbo;
    if (x.version != y.version) return x.version > y.version;
    if (x.bytes != y.bytes) return x.bytes > y.bytes;
    return a.fileName() < b.fileName();
}

} // namespace

QStringList whisperModels() {
    QList<QFileInfo> found;
    QStringList names;
    // The user's folder first: a model of the same name there stands for the bundled one.
    for (const QString& folder : QStringList{whisperFolder()} + bundledWhisperFolders()) {
        for (const QFileInfo& f : QDir(folder).entryInfoList({QStringLiteral("ggml-*.bin")}, QDir::Files)) {
            if (names.contains(f.fileName())) continue;
            names << f.fileName();
            found << f;
        }
    }
    std::stable_sort(found.begin(), found.end(), better);
    QStringList out;
    for (const QFileInfo& f : found) out << f.absoluteFilePath();
    return out;
}

void setWhisperModelChoice(const QString& fileName) {
    const std::lock_guard<std::mutex> lock(chosenMutex);
    chosenModel = fileName;
}

QString whisperModel() {
    const QString env = qEnvironmentVariable("LUMENIS_WHISPER_MODEL");
    if (!env.isEmpty()) return QFileInfo::exists(env) ? env : QString();
    const QStringList models = whisperModels();
    QString chosen;
    {
        const std::lock_guard<std::mutex> lock(chosenMutex);
        chosen = chosenModel;
    }
    // The Transcript setting's Transcription Model when it is there, else the largest.
    if (!chosen.isEmpty()) {
        for (const QString& m : models) {
            if (QFileInfo(m).fileName() == chosen) return m;
        }
    }
    return models.value(0);
}

QList<model::EngineWord> parseWhisperJson(const QByteArray& json, QString* language) {
    QList<model::EngineWord> out;
    const QJsonObject root = QJsonDocument::fromJson(json).object();
    if (language) *language = root.value(QStringLiteral("result")).toObject().value(QStringLiteral("language")).toString();
    for (const QJsonValue& v : root.value(QStringLiteral("transcription")).toArray()) {
        const QJsonObject seg = v.toObject();
        const QJsonObject offsets = seg.value(QStringLiteral("offsets")).toObject();
        model::EngineWord w;
        w.text = seg.value(QStringLiteral("text")).toString().trimmed();
        w.start = offsets.value(QStringLiteral("from")).toDouble() / 1000.0;
        w.end = offsets.value(QStringLiteral("to")).toDouble() / 1000.0;
        w.turnAfter = seg.value(QStringLiteral("speaker_turn_next")).toBool();
        // whisper.cpp marks a turn with a "[_TT_...]" token in the text too.
        if (w.text.contains(QStringLiteral("[_TT_"))) {
            w.turnAfter = true;
            w.text = w.text.left(w.text.indexOf(QStringLiteral("[_TT_"))).trimmed();
        }
        if (w.text.isEmpty()) {
            if (w.turnAfter && !out.isEmpty()) out.last().turnAfter = true;
            continue;
        }
        out << w;
    }
    return out;
}

ext::ProviderInfo WhisperProvider::info() const {
    return {"org.ggml.whisper-cli", "whisper.cpp", ext::Category::Transcription, ext::LicenseTier::OpenSource, "ggml", ""};
}

ext::Availability WhisperProvider::probe() const {
    // Said to the user when they ask for a transcript (MainWindow::transcriptionUnavailable), so each says what to do.
    const QString folder = QDir::toNativeSeparators(whisperFolder());
    if (const QString env = qEnvironmentVariable("LUMENIS_WHISPER"); !env.isEmpty() && whisperExecutable().isEmpty()) {
        return {false, QStringLiteral("LUMENIS_WHISPER names %1, which is not a program that can be run.")
                           .arg(QDir::toNativeSeparators(env)).toStdString()};
    }
    if (whisperExecutable().isEmpty()) {
        return {false, QStringLiteral("Transcription needs whisper.cpp's whisper-cli, which was not found. Put it (with its "
                                      "libraries) in %1 or on the PATH; the packages carry it (INSTALL.md, \"Transcription\").")
                           .arg(folder).toStdString()};
    }
    if (const QString env = qEnvironmentVariable("LUMENIS_WHISPER_MODEL"); !env.isEmpty() && whisperModel().isEmpty()) {
        return {false, QStringLiteral("LUMENIS_WHISPER_MODEL names %1, which does not exist.").arg(QDir::toNativeSeparators(env)).toStdString()};
    }
    if (whisperModel().isEmpty()) {
        return {false, QStringLiteral("Transcription needs a whisper.cpp model file, such as ggml-base.bin, in %1 "
                                      "(INSTALL.md, \"Transcription\").").arg(folder).toStdString()};
    }
    return {};
}

ext::Transcript WhisperProvider::transcribe(std::span<const float> samples, int sampleRate,
                                            const ext::TranscriptionOptions& options, const ext::TranscriptionProgress& progress) {
    ext::Transcript out;
    const QString tool = whisperExecutable();
    const QString model = whisperModel();
    QTemporaryDir dir;
    const auto fail = [](const QString& why) { throw std::runtime_error(why.toStdString()); };
    if (tool.isEmpty() || model.isEmpty()) fail(QString::fromStdString(probe().reason));
    if (!dir.isValid()) fail(QStringLiteral("No temporary folder for whisper-cli's files."));
    const QString wav = dir.filePath(QStringLiteral("sound.wav"));
    if (!detail::writeSpeechWav(wav, detail::resampledSpeech(samples, sampleRate, detail::kSpeechRate), detail::kSpeechRate)) fail(QStringLiteral("The sound could not be written for whisper-cli."));
    QStringList args{QStringLiteral("-m"), model, QStringLiteral("-f"), wav, QStringLiteral("-oj"), QStringLiteral("-of"),
                     dir.filePath(QStringLiteral("words")), QStringLiteral("-ml"), QStringLiteral("1"), QStringLiteral("-sow"),
                     QStringLiteral("-l"), options.language.empty() ? QStringLiteral("auto") : QString::fromStdString(options.language),
                     QStringLiteral("-pp")};
    if (QFileInfo(model).fileName().contains(QStringLiteral("tdrz"))) args << QStringLiteral("-tdrz");
    QProcess process;
    process.start(tool, args);
    if (!process.waitForStarted()) fail(QStringLiteral("%1 could not be started: %2").arg(QDir::toNativeSeparators(tool), process.errorString()));
    // whisper-cli prints "progress = n%" with -pp; what it printed last says why when it fails.
    QString printed;
    while (!process.waitForFinished(250)) {
        const QString err = QString::fromUtf8(process.readAllStandardError());
        printed = (printed + err).right(4000);
        const qsizetype at = err.lastIndexOf(QStringLiteral("progress ="));
        double done = 0.0;
        if (at >= 0) done = err.mid(at + 10).section(QLatin1Char('%'), 0, 0).trimmed().toDouble() / 100.0;
        if (progress && !progress(done)) {
            process.kill();
            process.waitForFinished();
            return out;
        }
    }
    printed = (printed + QString::fromUtf8(process.readAllStandardError())).right(4000);
    if (process.exitStatus() != QProcess::NormalExit || process.exitCode() != 0) {
        // Its last "error" line (it prints its usage after some), else its last line.
        QStringList lines = printed.split(QLatin1Char('\n'), Qt::SkipEmptyParts);
        while (!lines.isEmpty() && lines.last().trimmed().isEmpty()) lines.removeLast();
        QString why = lines.isEmpty() ? QString() : lines.last().trimmed();
        for (auto it = lines.crbegin(); it != lines.crend(); ++it) {
            if (it->contains(QStringLiteral("error"), Qt::CaseInsensitive)) {
                why = it->trimmed();
                break;
            }
        }
        fail(QStringLiteral("whisper-cli failed (exit code %1)%2").arg(process.exitCode())
                 .arg(why.isEmpty() ? QStringLiteral(".") : QStringLiteral(": ") + why));
    }
    QFile json(dir.filePath(QStringLiteral("words.json")));
    if (!json.open(QIODevice::ReadOnly)) fail(QStringLiteral("whisper-cli wrote no transcript."));
    QString language;
    for (const model::EngineWord& w : parseWhisperJson(json.readAll(), &language)) {
        ext::TranscribedWord t;
        t.text = w.text.toStdString();
        t.startSeconds = w.start;
        t.endSeconds = w.end;
        t.confidence = 1.0f;
        t.speakerTurnAfter = w.turnAfter;
        out.words.push_back(std::move(t));
    }
    out.language = language.toStdString();
    return out;
}

std::optional<model::Transcript> transcribeClip(const model::BinItem& clip, ext::TranscriptionProvider& provider,
                                                const ext::TranscriptionOptions& options,
                                                const ext::TranscriptionProgress& progress, QString* error,
                                                const SpeakerIdentification& speakers, QString* speakersError) {
    const auto fail = [&](const QString& why) -> std::optional<model::Transcript> {
        if (error) *error = why;
        return std::nullopt;
    };
    // Up to the clip's own length.
    const double seconds = clip.editRate.toDouble() > 0 ? static_cast<double>(clip.durationFrames) / clip.editRate.toDouble() : 3600.0;
    QString why;
    const ClipSound sound = clipSound(clip, seconds > 0 ? seconds : 3600.0, &why);
    if (sound.samples.empty() || sound.rate <= 0) return fail(why.isEmpty() ? QStringLiteral("\"%1\" has no sound.").arg(clip.name) : why);
    // With speakers told apart, transcription is the first four fifths of the progress and diarization the rest.
    const double share = speakers.engine ? 0.8 : 1.0;
    const auto part = [&progress](double from, double size) -> ext::TranscriptionProgress {
        if (!progress) return {};
        return [&progress, from, size](double f) { return progress(from + size * std::clamp(f, 0.0, 1.0)); };
    };
    ext::Transcript words;
    try {
        words = provider.transcribe(sound.samples, sound.rate, options, part(0.0, share));
    } catch (const std::exception& e) {
        return fail(QString::fromStdString(e.what()));
    }
    if (progress && !progress(share)) return fail(QStringLiteral("Transcription was cancelled."));
    QList<model::SpeakerSpan> spans;
    if (speakers.engine && !words.words.empty()) {
        try {
            for (const ext::SpeakerSegment& s : speakers.engine->diarize(sound.samples, sound.rate, speakers.options, part(share, 1.0 - share))) {
                spans << model::SpeakerSpan{s.startSeconds, s.endSeconds, s.speaker};
            }
        } catch (const std::exception& e) {
            // The words are kept: their speakers come from the transcription engine's turns.
            if (speakersError) *speakersError = QString::fromStdString(e.what());
        }
    }
    if (progress && !progress(1.0)) return fail(QStringLiteral("Transcription was cancelled."));
    QList<model::EngineWord> engine;
    for (const ext::TranscribedWord& w : words.words) {
        engine << model::EngineWord{QString::fromStdString(w.text), w.startSeconds, w.endSeconds, w.speakerTurnAfter};
    }
    model::Transcript t;
    t.mob = QString::fromStdString(model::mobIdOf(clip).toString());
    t.clipName = clip.name;
    t.language = QString::fromStdString(words.language);
    t.created = QDateTime::currentDateTimeUtc();
    t.lines = spans.isEmpty() ? model::transcriptLines(engine) : model::linesBySpeaker(engine, spans);
    return t;
}

std::optional<QList<model::SpeakerSpan>> clipSpeakers(const model::BinItem& clip, ext::DiarizationProvider& engine,
                                                      const ext::DiarizationOptions& options,
                                                      const ext::DiarizationProgress& progress, QString* error) {
    const auto fail = [&](const QString& why) -> std::optional<QList<model::SpeakerSpan>> {
        if (error) *error = why;
        return std::nullopt;
    };
    const double seconds = clip.editRate.toDouble() > 0 ? static_cast<double>(clip.durationFrames) / clip.editRate.toDouble() : 3600.0;
    QString why;
    const ClipSound sound = clipSound(clip, seconds > 0 ? seconds : 3600.0, &why);
    if (sound.samples.empty() || sound.rate <= 0) return fail(why.isEmpty() ? QStringLiteral("\"%1\" has no sound.").arg(clip.name) : why);
    QList<model::SpeakerSpan> spans;
    try {
        for (const ext::SpeakerSegment& s : engine.diarize(sound.samples, sound.rate, options, progress)) {
            spans << model::SpeakerSpan{s.startSeconds, s.endSeconds, s.speaker};
        }
    } catch (const std::exception& e) {
        return fail(QString::fromStdString(e.what()));
    }
    if (progress && !progress(1.0)) return fail(QStringLiteral("Identifying speakers was cancelled."));
    return spans;
}

} // namespace lumenis::media
