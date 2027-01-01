// Windows Media export (Editing Guide p.881-882, p.1182-1184; ROADMAP 16.3): "Exporting as Windows Media (Windows Only)".
// Media Composer writes it with Microsoft's own Windows Media encoders, and so do we: Media Foundation's sink writer
// makes an ASF file (.wmv) with Windows Media Video 9 and Windows Media Audio 9, the encoders Windows licenses (the
// licensed-technology rule in CLAUDE.md: what the operating system provides, where no open implementation may be used;
// FFmpeg's own WMV and WMA encoders are not used). On other systems it is not offered (the Export setting's choice is
// dimmed) and exportWindowsMedia() says why.
//
// Media Foundation's encoders open only outside a single-threaded COM apartment, which Qt's GUI thread is, so every call
// into Media Foundation runs on a thread of its own (MfThread, as MediaWriter's EncoderThread does for FFmpeg's _mf
// encoders), while the pictures and sound are made on the caller's thread.
#include "lumenis/media/movie_export.h"

#include <QFile>
#include <QImage>
#include <QObject>

#include <algorithm>
#include <cmath>
#include <cstring>

#if defined(_WIN32)
#    ifndef NOMINMAX
#        define NOMINMAX
#    endif
#    include <windows.h>
#    include <mfapi.h>
#    include <mferror.h>
#    include <mfidl.h>
#    include <mfreadwrite.h>
#    include <wrl/client.h>

#    include <condition_variable>
#    include <functional>
#    include <mutex>
#    include <thread>
#endif

namespace lumenis::media {

#if defined(_WIN32)

namespace {

using Microsoft::WRL::ComPtr;

// One thread, in a multithreaded COM apartment with Media Foundation started, that runs the calls given to it one at a
// time while the caller waits.
class MfThread {
public:
    MfThread() : thread_([this] { loop(); }) {}
    ~MfThread() {
        {
            const std::lock_guard<std::mutex> hold(lock_);
            stop_ = true;
        }
        wake_.notify_all();
        thread_.join();
    }
    MfThread(const MfThread&) = delete;
    MfThread& operator=(const MfThread&) = delete;

    void run(const std::function<void()>& task) {
        std::unique_lock<std::mutex> hold(lock_);
        task_ = &task;
        wake_.notify_all();
        done_.wait(hold, [this] { return task_ == nullptr; });
    }

private:
    void loop() {
        const bool com = SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED));
        const bool mf = SUCCEEDED(MFStartup(MF_VERSION, MFSTARTUP_LITE));
        std::unique_lock<std::mutex> hold(lock_);
        for (;;) {
            wake_.wait(hold, [this] { return stop_ || task_ != nullptr; });
            if (task_) {
                const std::function<void()>* task = task_;
                hold.unlock();
                (*task)();
                hold.lock();
                task_ = nullptr;
                done_.notify_all();
            } else if (stop_) {
                break;
            }
        }
        hold.unlock();
        if (mf) MFShutdown();
        if (com) CoUninitialize();
    }

    std::mutex lock_;
    std::condition_variable wake_;
    std::condition_variable done_;
    const std::function<void()>* task_ = nullptr;
    bool stop_ = false;
    std::thread thread_; // last: started once the members above are made
};

QString hresultText(HRESULT hr) {
    return QStringLiteral("0x%1").arg(static_cast<quint32>(hr), 8, 16, QLatin1Char('0'));
}

// 100-nanosecond units, Media Foundation's time.
LONGLONG hundredNs(std::int64_t count, std::int64_t num, std::int64_t den) {
    return static_cast<LONGLONG>(std::llround(static_cast<double>(count) * 1e7 * static_cast<double>(den) / static_cast<double>(num)));
}

// The WMA output type nearest what is asked: the channels and sample rate, the highest bit rate up to `kbps`. Windows
// Media Audio's encoder takes only the types it lists.
ComPtr<IMFMediaType> wmaType(int channels, int sampleRate, int kbps, HRESULT* why) {
    ComPtr<IMFCollection> types;
    HRESULT hr = MFTranscodeGetAudioOutputAvailableTypes(MFAudioFormat_WMAudioV9, MFT_ENUM_FLAG_ALL, nullptr, &types);
    if (FAILED(hr)) hr = MFTranscodeGetAudioOutputAvailableTypes(MFAudioFormat_WMAudioV8, MFT_ENUM_FLAG_ALL, nullptr, &types);
    if (FAILED(hr)) {
        *why = hr;
        return nullptr;
    }
    DWORD count = 0;
    types->GetElementCount(&count);
    ComPtr<IMFMediaType> best;
    UINT32 bestRate = 0;
    const UINT32 limit = static_cast<UINT32>(std::max(kbps, 32)) * 1000 / 8;
    for (DWORD i = 0; i < count; ++i) {
        ComPtr<IUnknown> item;
        if (FAILED(types->GetElement(i, &item))) continue;
        ComPtr<IMFMediaType> type;
        if (FAILED(item.As(&type))) continue;
        UINT32 ch = 0, rate = 0, bytes = 0;
        type->GetUINT32(MF_MT_AUDIO_NUM_CHANNELS, &ch);
        type->GetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, &rate);
        type->GetUINT32(MF_MT_AUDIO_AVG_BYTES_PER_SECOND, &bytes);
        if (ch != static_cast<UINT32>(channels) || rate != static_cast<UINT32>(sampleRate) || bytes > limit) continue;
        if (!best || bytes > bestRate) {
            best = type;
            bestRate = bytes;
        }
    }
    if (!best) *why = MF_E_INVALIDMEDIATYPE;
    return best;
}

} // namespace

bool windowsMediaAvailable() {
    return true;
}

bool exportWindowsMedia(const QString& path, const MovieSource& source, const MovieExportOptions& o,
                        const std::function<bool(double)>& progress, QString* error) {
    auto fail = [&](const QString& text) {
        if (error) *error = text;
        QFile::remove(path);
        return false;
    };
    const bool video = o.video && source.picture;
    const bool audio = o.audio && source.sound && o.audioChannels > 0;
    if ((!video && !audio) || source.frames <= 0) return fail(QObject::tr("There is nothing to export."));
    QSize size = o.size.isValid() && !o.size.isEmpty() ? o.size : source.raster;
    size = QSize(size.width() + size.width() % 2, size.height() + size.height() % 2);
    if (video && size.isEmpty()) return fail(QObject::tr("The picture has no size."));
    const std::int64_t rateNum = source.frameRate.num() > 0 ? source.frameRate.num() : 25;
    const std::int64_t rateDen = source.frameRate.den() > 0 ? source.frameRate.den() : 1;
    // Windows Media Audio takes 44.1 or 48 kHz, one or two channels (ours: a surround mix is folded to stereo by the caller).
    const int channels = std::clamp(o.audioChannels, 1, 2);
    const int sampleRate = o.sampleRate == 44100 ? 44100 : 48000;

    MfThread mf;
    ComPtr<IMFSinkWriter> writer;
    DWORD videoStream = 0;
    DWORD audioStream = 0;
    QString problem;
    auto check = [&](HRESULT hr, const char* what) {
        if (SUCCEEDED(hr)) return true;
        if (problem.isEmpty()) problem = QObject::tr("Windows Media: %1 failed (%2).").arg(QString::fromLatin1(what), hresultText(hr));
        return false;
    };
    mf.run([&] {
        ComPtr<IMFAttributes> attributes;
        if (!check(MFCreateAttributes(&attributes, 1), "MFCreateAttributes")) return;
        attributes->SetUINT32(MF_READWRITE_ENABLE_HARDWARE_TRANSFORMS, TRUE);
        const std::wstring file = QString(path).replace(QLatin1Char('/'), QLatin1Char('\\')).toStdWString();
        if (!check(MFCreateSinkWriterFromURL(file.c_str(), nullptr, attributes.Get(), &writer), "creating the file")) return;
        if (video) {
            // Windows Media Video 9 at the Windows Media tab's bit rate (p.1184: "Bit Rate ... in megabits per second").
            ComPtr<IMFMediaType> out;
            if (!check(MFCreateMediaType(&out), "MFCreateMediaType")) return;
            out->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
            out->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_WMV3);
            out->SetUINT32(MF_MT_AVG_BITRATE, static_cast<UINT32>(std::max(o.bitRateMbps, 1)) * 1000000u);
            out->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
            MFSetAttributeSize(out.Get(), MF_MT_FRAME_SIZE, static_cast<UINT32>(size.width()), static_cast<UINT32>(size.height()));
            MFSetAttributeRatio(out.Get(), MF_MT_FRAME_RATE, static_cast<UINT32>(rateNum), static_cast<UINT32>(rateDen));
            MFSetAttributeRatio(out.Get(), MF_MT_PIXEL_ASPECT_RATIO, 1, 1);
            if (!check(writer->AddStream(out.Get(), &videoStream), "adding the video stream")) return;
            ComPtr<IMFMediaType> in;
            if (!check(MFCreateMediaType(&in), "MFCreateMediaType")) return;
            in->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
            in->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_RGB32);
            in->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
            // Top-down rows, as QImage has them.
            in->SetUINT32(MF_MT_DEFAULT_STRIDE, static_cast<UINT32>(size.width() * 4));
            MFSetAttributeSize(in.Get(), MF_MT_FRAME_SIZE, static_cast<UINT32>(size.width()), static_cast<UINT32>(size.height()));
            MFSetAttributeRatio(in.Get(), MF_MT_FRAME_RATE, static_cast<UINT32>(rateNum), static_cast<UINT32>(rateDen));
            MFSetAttributeRatio(in.Get(), MF_MT_PIXEL_ASPECT_RATIO, 1, 1);
            if (!check(writer->SetInputMediaType(videoStream, in.Get(), nullptr), "setting the picture's format")) return;
        }
        if (audio) {
            HRESULT why = S_OK;
            const ComPtr<IMFMediaType> out = wmaType(channels, sampleRate, 192, &why);
            if (!out) {
                check(why, "finding a Windows Media Audio format");
                return;
            }
            if (!check(writer->AddStream(out.Get(), &audioStream), "adding the audio stream")) return;
            ComPtr<IMFMediaType> in;
            if (!check(MFCreateMediaType(&in), "MFCreateMediaType")) return;
            in->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio);
            in->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_PCM);
            in->SetUINT32(MF_MT_AUDIO_NUM_CHANNELS, static_cast<UINT32>(channels));
            in->SetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, static_cast<UINT32>(sampleRate));
            in->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, 16);
            in->SetUINT32(MF_MT_AUDIO_BLOCK_ALIGNMENT, static_cast<UINT32>(channels * 2));
            in->SetUINT32(MF_MT_AUDIO_AVG_BYTES_PER_SECOND, static_cast<UINT32>(sampleRate * channels * 2));
            if (!check(writer->SetInputMediaType(audioStream, in.Get(), nullptr), "setting the sound's format")) return;
        }
        check(writer->BeginWriting(), "starting to write");
    });
    if (!problem.isEmpty()) {
        mf.run([&] { writer.Reset(); });
        return fail(problem);
    }

    // A sample of `bytes` at `time` for `duration`, written to `stream`.
    auto writeSample = [&](DWORD stream, const QByteArray& bytes, LONGLONG time, LONGLONG duration) {
        mf.run([&] {
            ComPtr<IMFMediaBuffer> buffer;
            if (!check(MFCreateMemoryBuffer(static_cast<DWORD>(bytes.size()), &buffer), "MFCreateMemoryBuffer")) return;
            BYTE* data = nullptr;
            if (!check(buffer->Lock(&data, nullptr, nullptr), "locking a buffer")) return;
            std::memcpy(data, bytes.constData(), static_cast<std::size_t>(bytes.size()));
            buffer->Unlock();
            buffer->SetCurrentLength(static_cast<DWORD>(bytes.size()));
            ComPtr<IMFSample> sample;
            if (!check(MFCreateSample(&sample), "MFCreateSample")) return;
            sample->AddBuffer(buffer.Get());
            sample->SetSampleTime(time);
            sample->SetSampleDuration(duration);
            check(writer->WriteSample(stream, sample.Get()), "writing a sample");
        });
        return problem.isEmpty();
    };

    // The sound at 48 kHz from the source, resampled to 44.1 kHz where asked (linear; ours), as 16-bit PCM.
    std::int64_t soundAt = 0; // samples written, at the output rate
    const double soundStep = 48000.0 / sampleRate;
    std::vector<std::vector<float>> block;
    for (std::int64_t f = 0; f < source.frames; ++f) {
        if (video) {
            QImage picture = source.picture(f);
            picture = fitMoviePicture(picture, size, o.scaling).convertToFormat(QImage::Format_RGB32);
            QByteArray bytes(static_cast<qsizetype>(size.width()) * size.height() * 4, Qt::Uninitialized);
            for (int y = 0; y < size.height(); ++y) {
                std::memcpy(bytes.data() + static_cast<qsizetype>(y) * size.width() * 4, picture.constScanLine(y),
                            static_cast<std::size_t>(size.width()) * 4);
            }
            if (!writeSample(videoStream, bytes, hundredNs(f, rateNum, rateDen), hundredNs(1, rateNum, rateDen))) break;
        }
        if (audio) {
            // The output samples up to the end of this frame.
            const auto end = static_cast<std::int64_t>(std::llround(static_cast<double>(f + 1) * sampleRate * static_cast<double>(rateDen) /
                                                                     static_cast<double>(rateNum)));
            const int count = static_cast<int>(end - soundAt);
            if (count > 0) {
                const auto from = static_cast<std::int64_t>(std::floor(static_cast<double>(soundAt) * soundStep));
                const int need = static_cast<int>(std::ceil(static_cast<double>(count) * soundStep)) + 2;
                source.sound(from, need, block);
                if (block.empty()) block.assign(1, std::vector<float>());
                QByteArray bytes(count * channels * 2, Qt::Uninitialized);
                auto* out = reinterpret_cast<qint16*>(bytes.data());
                for (int i = 0; i < count; ++i) {
                    const double at = static_cast<double>(soundAt + i) * soundStep - static_cast<double>(from);
                    const int k = std::clamp(static_cast<int>(at), 0, need - 2);
                    const double t = at - k;
                    for (int c = 0; c < channels; ++c) {
                        const std::vector<float>& ch = block.at(std::min(static_cast<std::size_t>(c), block.size() - 1));
                        const auto sampleAt = [&](int n) {
                            return n < static_cast<int>(ch.size()) ? static_cast<double>(ch[static_cast<std::size_t>(n)]) : 0.0;
                        };
                        const double v = sampleAt(k) * (1.0 - t) + sampleAt(std::min(k + 1, need - 1)) * t;
                        out[i * channels + c] = static_cast<qint16>(std::lround(std::clamp(v, -1.0, 1.0) * 32767.0));
                    }
                }
                if (!writeSample(audioStream, bytes, hundredNs(soundAt, sampleRate, 1), hundredNs(count, sampleRate, 1))) break;
                soundAt = end;
            }
        }
        if (progress && !progress(static_cast<double>(f + 1) / static_cast<double>(source.frames))) {
            mf.run([&] { writer.Reset(); });
            return fail(QObject::tr("The export was cancelled."));
        }
    }
    if (problem.isEmpty()) mf.run([&] { check(writer->Finalize(), "finishing the file"); });
    mf.run([&] { writer.Reset(); });
    if (!problem.isEmpty()) return fail(problem);
    return true;
}

#else

bool windowsMediaAvailable() {
    return false;
}

bool exportWindowsMedia(const QString& path, const MovieSource&, const MovieExportOptions&, const std::function<bool(double)>&,
                        QString* error) {
    if (error) *error = QObject::tr("Windows Media is exported on Windows only, with the Windows Media encoders Windows provides.");
    QFile::remove(path);
    return false;
}

#endif

} // namespace lumenis::media
