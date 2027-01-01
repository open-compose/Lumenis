// Capture from tape (lumenis/media/capture.h). The deck's frames and sound are written to a movie of our own first, with
// the tape's name and timecode in it (lossless FFV1 pictures and 24-bit PCM, in the system's temporary folder), then that
// movie is linked and transcoded into managed media, so capture makes its media as Import does: the Capture resolution on
// the Capture drives, every track its own file, the Tape and Start columns and a tape source kept. The movie goes after.
#include "lumenis/media/capture.h"

#include "lumenis/core/timecode.h"
#include "lumenis/media/link.h"
#include "lumenis/media/media.h"

#include <QDir>
#include <QImage>
#include <QObject>
#include <QTemporaryDir>

#include <algorithm>

namespace lumenis::media {

std::optional<model::BinItem> captureClip(ext::DeckPlayback& deck, const CaptureRequest& r, const MediaCreation& creation,
                                          QString* error) {
    auto fail = [&](const QString& text) -> std::optional<model::BinItem> {
        if (error) *error = text;
        return std::nullopt;
    };
    const ext::DeckTape tape = deck.tape();
    if (tape.name.empty()) return fail(QObject::tr("There is no tape in the deck."));
    if (r.out < r.in) return fail(QObject::tr("Mark an IN point before the OUT point."));
    if (!r.video && r.audio.isEmpty()) return fail(QObject::tr("Select a track to capture."));
    const Rational rate(tape.rateNum, std::max(tape.rateDen, 1));
    QTemporaryDir temp(QDir(QDir::tempPath()).filePath(QStringLiteral("cutthulhu-capture-XXXXXX")));
    if (!temp.isValid()) return fail(QObject::tr("There is no temporary folder to capture through."));
    const QString path = temp.filePath(QStringLiteral("capture.mov"));

    // The first frame tells the picture's size.
    std::vector<unsigned char> rgba;
    std::vector<float> sound;
    int width = 0;
    int height = 0;
    std::string why;
    if (!deck.read(r.in, rgba, width, height, sound, &why)) return fail(QString::fromStdString(why));
    WriterSettings w;
    w.format = QStringLiteral("mov");
    w.frameRate = rate;
    w.reelName = QString::fromStdString(tape.name);
    w.startTimecode = QString::fromStdString(Timecode(r.in, TimecodeFormat::forRate(rate, false)).toString());
    if (r.video) {
        w.videoCodec = QStringLiteral("ffv1");
        w.pixelFormat = QStringLiteral("bgr0");
        w.width = width + width % 2;
        w.height = height + height % 2;
    }
    QList<int> channels;
    for (int c : r.audio) {
        if (c >= 1 && c <= tape.channels) channels << c;
    }
    if (!channels.isEmpty()) {
        w.audioCodec = QStringLiteral("pcm_s24le");
        w.channels = static_cast<int>(channels.size());
        w.sampleRate = 48000;
    }
    if (w.videoCodec.isEmpty() && w.audioCodec.isEmpty()) return fail(QObject::tr("The tape has none of the tracks selected."));
    MediaWriter writer;
    QString wrote;
    if (!writer.open(path, w, &wrote)) return fail(wrote);
    const std::int64_t frames = r.out - r.in + 1;
    std::int64_t made = 0;
    std::vector<float> picked;
    for (std::int64_t f = 0; f < frames; ++f) {
        if (f > 0 && !deck.read(r.in + f, rgba, width, height, sound, &why)) {
            writer.finish();
            return fail(QString::fromStdString(why));
        }
        if (r.video) {
            const QImage frame(rgba.data(), width, height, width * 4, QImage::Format_RGBA8888);
            const QImage sized = frame.scaled(w.width, w.height);
            if (!writer.writeVideo(r.adjust ? r.adjust(sized) : sized)) return fail(writer.lastError());
        }
        if (!channels.isEmpty() && tape.channels > 0) {
            const int samples = static_cast<int>(sound.size() / static_cast<std::size_t>(tape.channels));
            picked.assign(static_cast<std::size_t>(samples) * static_cast<std::size_t>(channels.size()), 0.0f);
            for (int i = 0; i < samples; ++i) {
                for (qsizetype k = 0; k < channels.size(); ++k) {
                    picked[static_cast<std::size_t>(i) * static_cast<std::size_t>(channels.size()) + static_cast<std::size_t>(k)] =
                        sound[static_cast<std::size_t>(i) * static_cast<std::size_t>(tape.channels) + static_cast<std::size_t>(channels.at(k) - 1)];
                }
            }
            if (samples > 0 && !writer.writeAudio(picked.data(), samples)) return fail(writer.lastError());
        }
        ++made;
        if (r.progress && !r.progress(static_cast<double>(f + 1) / static_cast<double>(frames))) {
            if (!r.keepOnCancel) {
                writer.finish();
                return fail(QObject::tr("The capture was stopped."));
            }
            break;
        }
    }
    if (!writer.finish(&wrote)) return fail(wrote);
    if (made == 0) return fail(QObject::tr("Nothing was captured."));

    const auto info = probe(path, &wrote);
    if (!info) return fail(wrote);
    LinkOptions options;
    options.editRate = rate;
    auto linked = linkClip(*info, options, &wrote);
    if (!linked) return fail(wrote);
    linked->name = r.name.isEmpty() ? QString::fromStdString(tape.name) : r.name;
    MediaCreation c = creation;
    c.progress = {};
    if (!r.master.isNull()) c.master = r.master;
    auto clip = transcodeClip(*linked, 0, -1, c, &wrote);
    if (!clip) return fail(wrote);
    clip->name = linked->name;
    clip->fields.insert(QStringLiteral("Tape"), QString::fromStdString(tape.name));
    if (!r.comment.isEmpty()) clip->fields.insert(QStringLiteral("Comments"), r.comment);
    // The movie captured through names nothing: the clip is its managed media's (and its tape's).
    clip->fields.remove(QStringLiteral("Source File"));
    clip->fields.remove(QStringLiteral("Source Path"));
    return clip;
}

} // namespace lumenis::media
