// The built-in record deck, a tape kept in a folder (lumenis/media/tape_deck.h).
#include "lumenis/media/tape_deck.h"

#include "lumenis/media/media.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QObject>
#include <QSaveFile>

#include <algorithm>
#include <cstring>
#include <map>
#include <memory>

namespace lumenis::media {

namespace {

QStringList& extraDecks() {
    static QStringList folders;
    return folders;
}

QString modeName(ext::DeckRecordMode mode) {
    switch (mode) {
    case ext::DeckRecordMode::Insert: return QStringLiteral("insert");
    case ext::DeckRecordMode::Assemble: return QStringLiteral("assemble");
    case ext::DeckRecordMode::Crash: return QStringLiteral("crash");
    }
    return QStringLiteral("insert");
}

QJsonObject readTape(const QString& folder) {
    QFile f(QDir(folder).filePath(QStringLiteral("tape.json")));
    if (!f.open(QIODevice::ReadOnly)) return {};
    return QJsonDocument::fromJson(f.readAll()).object();
}

bool writeTape(const QString& folder, const QJsonObject& tape) {
    QSaveFile f(QDir(folder).filePath(QStringLiteral("tape.json")));
    if (!f.open(QIODevice::WriteOnly)) return false;
    f.write(QJsonDocument(tape).toJson());
    return f.commit();
}

class FolderTapeSession : public ext::DeckSession {
public:
    explicit FolderTapeSession(QString folder) : folder_(std::move(folder)), position_(tapePosition(folder_)) {}
    ~FolderTapeSession() override {
        if (writer_) halt();
    }

    std::int64_t position() const override { return position_; }
    bool cue(std::int64_t frame) override {
        position_ = std::max<std::int64_t>(0, frame);
        storePosition();
        return true;
    }

    bool beginRecord(const ext::DeckRecording& r, std::string* error) override {
        if (writer_) return fail(error, QObject::tr("The deck is recording already."));
        recording_ = r;
        if (r.mode == ext::DeckRecordMode::Crash || r.in < 0) recording_.in = position_;
        QJsonObject tape = readTape(folder_);
        const int n = static_cast<int>(tape.value(QStringLiteral("recordings")).toArray().size()) + 1;
        file_ = QStringLiteral("rec_%1.mov").arg(n, 4, 10, QLatin1Char('0'));
        WriterSettings w;
        w.format = QStringLiteral("mov");
        if (r.video) {
            w.videoCodec = QStringLiteral("png");
            w.pixelFormat = QStringLiteral("rgb24");
            w.width = r.width;
            w.height = r.height;
        }
        w.frameRate = Rational(r.rateNum, std::max(1, r.rateDen));
        if (r.channels > 0 && !r.audio.empty()) {
            w.audioCodec = QStringLiteral("pcm_s24le");
            w.channels = r.channels;
            w.sampleRate = 48000;
        }
        if (w.videoCodec.isEmpty() && w.audioCodec.isEmpty()) return fail(error, QObject::tr("No tracks are enabled to record onto."));
        writer_ = std::make_unique<MediaWriter>();
        QString why;
        if (!writer_->open(QDir(folder_).filePath(file_), w, &why)) {
            writer_.reset();
            return fail(error, why);
        }
        frames_ = 0;
        return true;
    }

    bool writeFrame(const unsigned char* rgba, int stride, const float* sound, int samples, std::string* error) override {
        if (!writer_) return fail(error, QObject::tr("The deck is not recording."));
        if (recording_.video && rgba) {
            const QImage frame(rgba, recording_.width, recording_.height, stride, QImage::Format_RGBA8888);
            if (!writer_->writeVideo(frame)) return fail(error, writer_->lastError());
        }
        if (!recording_.audio.empty() && sound && samples > 0 && !writer_->writeAudio(sound, samples)) return fail(error, writer_->lastError());
        ++frames_;
        return true;
    }

    bool finish(std::string* error) override {
        if (!writer_) return true;
        QString why;
        const bool ok = writer_->finish(&why);
        writer_.reset();
        if (!ok) return fail(error, why);
        return store(error);
    }

    void halt() override {
        if (!writer_) return;
        writer_->finish();
        writer_.reset();
        store(nullptr);
    }

private:
    static bool fail(std::string* error, const QString& text) {
        if (error) *error = text.toStdString();
        return false;
    }

    void storePosition() {
        QJsonObject tape = readTape(folder_);
        tape.insert(QStringLiteral("position"), static_cast<double>(position_));
        writeTape(folder_, tape);
    }

    // The recording made: added to the tape; an assemble edit blanks the tape after its OUT (recordings that start
    // later go, ones running past it are cut short).
    bool store(std::string* error) {
        if (frames_ == 0) {
            QFile::remove(QDir(folder_).filePath(file_));
            return true;
        }
        QJsonObject tape = readTape(folder_);
        QJsonArray list = tape.value(QStringLiteral("recordings")).toArray();
        const std::int64_t out = recording_.in + frames_;
        if (recording_.mode == ext::DeckRecordMode::Assemble) {
            QJsonArray kept;
            for (const QJsonValue& v : list) {
                QJsonObject o = v.toObject();
                const auto in = static_cast<std::int64_t>(o.value(QStringLiteral("in")).toDouble());
                const auto length = static_cast<std::int64_t>(o.value(QStringLiteral("length")).toDouble());
                if (in >= out) continue;
                if (in + length > out) o.insert(QStringLiteral("length"), static_cast<double>(out - in));
                kept << o;
            }
            list = kept;
        }
        QJsonArray audio;
        for (int t : recording_.audio) audio << t;
        list << QJsonObject{{QStringLiteral("in"), static_cast<double>(recording_.in)},
                            {QStringLiteral("length"), static_cast<double>(frames_)},
                            {QStringLiteral("file"), file_},
                            {QStringLiteral("video"), recording_.video},
                            {QStringLiteral("audio"), audio},
                            {QStringLiteral("mode"), modeName(recording_.mode)}};
        tape.insert(QStringLiteral("recordings"), list);
        position_ = out;
        tape.insert(QStringLiteral("position"), static_cast<double>(position_));
        if (!writeTape(folder_, tape)) return fail(error, QObject::tr("The tape's index could not be written."));
        return true;
    }

    QString folder_;
    std::int64_t position_ = 0;
    ext::DeckRecording recording_;
    QString file_;
    std::int64_t frames_ = 0;
    std::unique_ptr<MediaWriter> writer_;
};

// A folder tape played back for capture: each recording's readers opened as needed.
class FolderTapePlayback : public ext::DeckPlayback {
public:
    explicit FolderTapePlayback(QString folder) : folder_(std::move(folder)), recordings_(tapeRecordings(folder_)) {
        tape_.name = tapeName(folder_).toStdString();
        bool any = false;
        for (const TapeRecording& r : recordings_) {
            tape_.first = any ? std::min(tape_.first, r.in) : r.in;
            tape_.end = std::max(tape_.end, r.in + r.length);
            any = true;
            const auto info = probe(QDir(folder_).filePath(r.file));
            if (!info) continue;
            if (r.video && tape_.width == 0) {
                if (const StreamInfo* v = info->firstVideo()) {
                    tape_.width = v->width;
                    tape_.height = v->height;
                    tape_.rateNum = static_cast<int>(v->frameRate.num());
                    tape_.rateDen = static_cast<int>(std::max<std::int64_t>(v->frameRate.den(), 1));
                }
            }
            if (tape_.channels == 0 && !info->audio().empty()) tape_.channels = info->audio().front()->channels;
        }
    }

    ext::DeckTape tape() const override { return tape_; }

    bool read(std::int64_t frame, std::vector<unsigned char>& rgba, int& width, int& height, std::vector<float>& sound,
              std::string* error) override {
        if (recordings_.isEmpty()) {
            if (error) *error = QObject::tr("There is no tape in the deck.").toStdString();
            return false;
        }
        width = std::max(tape_.width, 2);
        height = std::max(tape_.height, 2);
        QImage picture;
        std::vector<float> heard;
        const std::int64_t perFrameNum = 48000LL * tape_.rateDen;
        // The last recording covering the frame is what the tape holds there (an insert edit covers what it overlaps).
        for (int i = static_cast<int>(recordings_.size()) - 1; i >= 0; --i) {
            const TapeRecording& r = recordings_.at(i);
            if (frame < r.in || frame >= r.in + r.length) continue;
            const QString file = QDir(folder_).filePath(r.file);
            if (r.video && picture.isNull()) {
                VideoReader& v = videoReader(file);
                if (v.info().width > 0) picture = v.frame(frame - r.in);
            }
            if (!r.audio.isEmpty() && heard.empty() && tape_.channels > 0) {
                AudioReader& a = audioReader(file);
                const std::int64_t from = (frame - r.in) * perFrameNum / std::max(tape_.rateNum, 1);
                const std::int64_t to = (frame - r.in + 1) * perFrameNum / std::max(tape_.rateNum, 1);
                heard = a.samples(from, static_cast<int>(to - from));
            }
            if (!picture.isNull() && (!heard.empty() || tape_.channels == 0)) break;
        }
        QImage out(width, height, QImage::Format_RGBA8888);
        out.fill(Qt::black);
        if (!picture.isNull()) out = picture.convertToFormat(QImage::Format_RGBA8888).scaled(width, height);
        rgba.resize(static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 4);
        for (int y = 0; y < height; ++y) {
            std::memcpy(rgba.data() + static_cast<std::size_t>(y) * static_cast<std::size_t>(width) * 4, out.constScanLine(y),
                        static_cast<std::size_t>(width) * 4);
        }
        const std::int64_t count = (frame + 1) * perFrameNum / std::max(tape_.rateNum, 1) - frame * perFrameNum / std::max(tape_.rateNum, 1);
        sound.assign(static_cast<std::size_t>(count) * static_cast<std::size_t>(std::max(tape_.channels, 0)), 0.0f);
        std::copy_n(heard.begin(), std::min(heard.size(), sound.size()), sound.begin());
        return true;
    }

private:
    VideoReader& videoReader(const QString& file) {
        auto& r = videos_[file];
        if (!r) {
            r = std::make_unique<VideoReader>();
            r->open(file);
        }
        return *r;
    }
    AudioReader& audioReader(const QString& file) {
        auto& r = audios_[file];
        if (!r) {
            r = std::make_unique<AudioReader>();
            r->open(file);
        }
        return *r;
    }

    QString folder_;
    QList<TapeRecording> recordings_;
    ext::DeckTape tape_;
    std::map<QString, std::unique_ptr<VideoReader>> videos_;
    std::map<QString, std::unique_ptr<AudioReader>> audios_;
};

} // namespace

QString tapeName(const QString& folder) {
    const QString name = readTape(folder).value(QStringLiteral("name")).toString();
    return name.isEmpty() ? QFileInfo(folder).fileName() : name;
}

void setTapeName(const QString& folder, const QString& name) {
    QJsonObject tape = readTape(folder);
    tape.insert(QStringLiteral("name"), name);
    writeTape(folder, tape);
}

ext::ProviderInfo FolderTapeCaptureProvider::info() const {
    return {"org.cutthulhu.folder-tape-capture", "Tapes kept in folders (capture)", ext::Category::Deck, ext::LicenseTier::OpenSource,
            "Cutthulhu", "1"};
}

std::vector<ext::DeckInfo> FolderTapeCaptureProvider::decks() const {
    return FolderTapeDeckProvider().decks();
}

std::unique_ptr<ext::DeckPlayback> FolderTapeCaptureProvider::openPlayback(const std::string& id, std::string* error) {
    const QString folder = QString::fromStdString(id);
    if (!QFileInfo(folder).isDir()) {
        if (error) *error = QObject::tr("The deck %1 is not connected.").arg(QDir::toNativeSeparators(folder)).toStdString();
        return nullptr;
    }
    return std::make_unique<FolderTapePlayback>(folder);
}

void setTapeDeckFolders(const QStringList& folders) { extraDecks() = folders; }

QStringList tapeDeckFolders() {
    QStringList out = extraDecks();
    const QString env = qEnvironmentVariable("LUMENIS_TAPE_DECKS");
    if (!env.isEmpty()) out << env.split(QDir::listSeparator(), Qt::SkipEmptyParts);
    return out;
}

QList<TapeRecording> tapeRecordings(const QString& folder) {
    QList<TapeRecording> out;
    for (const QJsonValue& v : readTape(folder).value(QStringLiteral("recordings")).toArray()) {
        const QJsonObject o = v.toObject();
        TapeRecording r;
        r.in = static_cast<std::int64_t>(o.value(QStringLiteral("in")).toDouble());
        r.length = static_cast<std::int64_t>(o.value(QStringLiteral("length")).toDouble());
        r.file = o.value(QStringLiteral("file")).toString();
        r.video = o.value(QStringLiteral("video")).toBool(true);
        for (const QJsonValue& t : o.value(QStringLiteral("audio")).toArray()) r.audio << t.toInt();
        const QString mode = o.value(QStringLiteral("mode")).toString();
        r.mode = mode == QLatin1String("assemble") ? ext::DeckRecordMode::Assemble
                 : mode == QLatin1String("crash")  ? ext::DeckRecordMode::Crash
                                                   : ext::DeckRecordMode::Insert;
        out << r;
    }
    return out;
}

QImage tapeFrameAt(const QString& folder, std::int64_t frame) {
    const QList<TapeRecording> all = tapeRecordings(folder);
    for (auto it = all.rbegin(); it != all.rend(); ++it) {
        if (!it->video || frame < it->in || frame >= it->in + it->length) continue;
        VideoReader reader;
        if (!reader.open(QDir(folder).filePath(it->file))) return {};
        return reader.frame(frame - it->in);
    }
    return {};
}

std::int64_t tapePosition(const QString& folder) {
    return static_cast<std::int64_t>(readTape(folder).value(QStringLiteral("position")).toDouble());
}

ext::ProviderInfo FolderTapeDeckProvider::info() const {
    return {"org.cutthulhu.folder-tape", "Tapes kept in folders", ext::Category::Deck, ext::LicenseTier::OpenSource, "Cutthulhu", "1"};
}

std::vector<ext::DeckInfo> FolderTapeDeckProvider::decks() const {
    std::vector<ext::DeckInfo> out;
    for (const QString& f : tapeDeckFolders()) {
        ext::DeckInfo d;
        d.id = QFileInfo(f).absoluteFilePath().toStdString();
        d.name = QFileInfo(f).fileName().toStdString();
        d.online = QFileInfo(f).isDir();
        out.push_back(std::move(d));
    }
    return out;
}

std::unique_ptr<ext::DeckSession> FolderTapeDeckProvider::open(const std::string& id, std::string* error) {
    const QString folder = QString::fromStdString(id);
    if (!QFileInfo(folder).isDir()) {
        if (error) *error = QObject::tr("The deck %1 is not connected.").arg(QDir::toNativeSeparators(folder)).toStdString();
        return nullptr;
    }
    return std::make_unique<FolderTapeSession>(folder);
}

} // namespace lumenis::media
