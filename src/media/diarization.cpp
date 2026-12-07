// lumenis-diarize as the speaker diarization engine (lumenis/media/diarization.h; docs/spec/diarization.md).
#include "lumenis/media/diarization.h"

#include "lumenis/core/branding.h"

#include "speech_audio.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QThread>

#include <algorithm>
#include <stdexcept>

namespace lumenis::media {

QString diarizationFolder() {
    return QDir(QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation)).filePath(QStringLiteral("Diarization"));
}

QStringList bundledDiarizationFolders() {
    if (!QCoreApplication::instance()) return {};
    const QDir app(QCoreApplication::applicationDirPath());
    // Where the packages put it (cmake/Diarization.cmake): Windows and the .zip "diarization" beside the executable, the
    // macOS bundle's Contents/MacOS (the program) and Contents/Resources/diarization (the models), Linux's
    // libexec/<name>/diarization.
    return {app.filePath(QStringLiteral("diarization")), app.absolutePath(),
            app.filePath(QStringLiteral("../Resources/diarization")),
            app.filePath(QStringLiteral("../libexec/%1/diarization").arg(QString::fromUtf8(branding::kExecutableName)))};
}

namespace {

// The folders looked in, the user's own first (a build they put there), then the package's.
QStringList searchedFolders() {
    QStringList folders{diarizationFolder()};
    // LUMENIS_DIARIZE's own folder holds its models too (a build of scripts/build-diarization.* used as it is).
    const QString env = qEnvironmentVariable("LUMENIS_DIARIZE");
    if (!env.isEmpty()) folders.prepend(QFileInfo(env).absolutePath());
    return folders + bundledDiarizationFolders();
}

} // namespace

QString diarizationExecutable() {
    const QString env = qEnvironmentVariable("LUMENIS_DIARIZE");
    if (!env.isEmpty()) return QFileInfo(env).isExecutable() ? env : QString();
    for (const QString& folder : searchedFolders()) {
        if (const QString found = QStandardPaths::findExecutable(QStringLiteral("lumenis-diarize"), {folder}); !found.isEmpty()) {
            return found;
        }
    }
    return {};
}

QString diarizationModels() {
    for (const QString& folder : searchedFolders()) {
        const QDir dir(folder);
        if (QFileInfo::exists(dir.filePath(QString::fromLatin1(kSegmentationModel))) &&
            QFileInfo::exists(dir.filePath(QString::fromLatin1(kEmbeddingModel)))) {
            return dir.absolutePath();
        }
    }
    return {};
}

std::vector<ext::SpeakerSegment> parseDiarizationJson(const QByteArray& json) {
    std::vector<ext::SpeakerSegment> out;
    const QJsonDocument doc = QJsonDocument::fromJson(json);
    if (!doc.isObject()) return out;
    for (const QJsonValue& v : doc.object().value(QStringLiteral("segments")).toArray()) {
        const QJsonObject o = v.toObject();
        if (!o.contains(QStringLiteral("start")) || !o.contains(QStringLiteral("end")) || !o.contains(QStringLiteral("speaker"))) {
            continue;
        }
        ext::SpeakerSegment s;
        s.startSeconds = o.value(QStringLiteral("start")).toDouble();
        s.endSeconds = std::max(s.startSeconds, o.value(QStringLiteral("end")).toDouble());
        s.speaker = o.value(QStringLiteral("speaker")).toInt();
        out.push_back(s);
    }
    std::stable_sort(out.begin(), out.end(), [](const auto& a, const auto& b) { return a.startSeconds < b.startSeconds; });
    return out;
}

ext::ProviderInfo SherpaDiarizer::info() const {
    return {"org.k2fsa.sherpa-onnx.diarization", "sherpa-onnx speaker diarization", ext::Category::Diarization,
            ext::LicenseTier::OpenSource, "k2-fsa", ""};
}

ext::Availability SherpaDiarizer::probe() const {
    const QString folder = QDir::toNativeSeparators(diarizationFolder());
    if (const QString env = qEnvironmentVariable("LUMENIS_DIARIZE"); !env.isEmpty() && diarizationExecutable().isEmpty()) {
        return {false, QStringLiteral("LUMENIS_DIARIZE names %1, which is not a program.").arg(QDir::toNativeSeparators(env)).toStdString()};
    }
    if (diarizationExecutable().isEmpty()) {
        return {false, QStringLiteral("Telling speakers apart needs lumenis-diarize, which was not found. Put it (with its "
                                      "libraries and models) in %1; the packages carry it (docs/spec/diarization.md).")
                           .arg(folder).toStdString()};
    }
    if (diarizationModels().isEmpty()) {
        return {false, QStringLiteral("Telling speakers apart needs the models %1 and %2 beside lumenis-diarize or in %3.")
                           .arg(QString::fromLatin1(kSegmentationModel), QString::fromLatin1(kEmbeddingModel), folder).toStdString()};
    }
    return {};
}

std::vector<ext::SpeakerSegment> SherpaDiarizer::diarize(std::span<const float> samples, int sampleRate,
                                                         const ext::DiarizationOptions& options,
                                                         const ext::DiarizationProgress& progress) {
    const auto fail = [](const QString& why) { throw std::runtime_error(why.toStdString()); };
    const QString tool = diarizationExecutable();
    const QString models = diarizationModels();
    if (tool.isEmpty() || models.isEmpty()) fail(QString::fromStdString(probe().reason));
    QTemporaryDir dir;
    if (!dir.isValid()) fail(QStringLiteral("No temporary folder for lumenis-diarize's recording."));
    const QString wav = dir.filePath(QStringLiteral("sound.wav"));
    if (!detail::writeSpeechWav(wav, detail::resampledSpeech(samples, sampleRate, detail::kSpeechRate), detail::kSpeechRate)) {
        fail(QStringLiteral("The sound could not be written for lumenis-diarize."));
    }
    const QDir m(models);
    QStringList args{QStringLiteral("--segmentation"), m.filePath(QString::fromLatin1(kSegmentationModel)),
                     QStringLiteral("--embedding"), m.filePath(QString::fromLatin1(kEmbeddingModel)),
                     QStringLiteral("--threshold"), QString::number(options.threshold),
                     QStringLiteral("--threads"), QString::number(std::clamp(QThread::idealThreadCount() / 2, 1, 8))};
    if (options.speakers > 0) args << QStringLiteral("--speakers") << QString::number(options.speakers);
    args << wav;
    QProcess process;
    process.start(tool, args);
    if (!process.waitForStarted()) fail(QStringLiteral("%1 could not be started: %2").arg(QDir::toNativeSeparators(tool), process.errorString()));
    // It prints "progress <done> <total>" lines while it works; what it printed last says why when it fails.
    QString printed;
    while (!process.waitForFinished(250)) {
        const QString err = QString::fromUtf8(process.readAllStandardError());
        printed = (printed + err).right(4000);
        double done = 0.0;
        if (const qsizetype at = err.lastIndexOf(QStringLiteral("progress ")); at >= 0) {
            const QStringList parts = err.mid(at + 9).section(QLatin1Char('\n'), 0, 0).split(QLatin1Char(' '), Qt::SkipEmptyParts);
            if (parts.size() == 2 && parts.at(1).toDouble() > 0) done = parts.at(0).toDouble() / parts.at(1).toDouble();
        }
        if (progress && !progress(done)) {
            process.kill();
            process.waitForFinished();
            return {};
        }
    }
    printed = (printed + QString::fromUtf8(process.readAllStandardError())).right(4000);
    if (process.exitStatus() != QProcess::NormalExit || process.exitCode() != 0) {
        QStringList lines = printed.split(QLatin1Char('\n'), Qt::SkipEmptyParts);
        lines.removeIf([](const QString& l) { return l.startsWith(QStringLiteral("progress ")) || l.trimmed().isEmpty(); });
        fail(QStringLiteral("lumenis-diarize failed (exit code %1)%2").arg(process.exitCode())
                 .arg(lines.isEmpty() ? QStringLiteral(".") : QStringLiteral(": ") + lines.last().trimmed()));
    }
    const QByteArray out = process.readAllStandardOutput();
    if (!QJsonDocument::fromJson(out).isObject()) fail(QStringLiteral("lumenis-diarize gave no result."));
    return parseDiarizationJson(out);
}

} // namespace lumenis::media
