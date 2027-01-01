// Exporting a sequence's picture and sound as a movie file (Phase 7.1a; docs/spec/movie-export.md): File > Output >
// Export to File with the Export setting's Export As MOV, MP4 or QuickTime Movie (Editing Guide p.879-881, p.893-899,
// p.1179-1180). The caller (MainWindow::exportToFile) composes the frames (media::composeImage) and mixes the sound
// (MixdownRenderer); this file fits each frame to the output raster, resamples the sound and writes both through
// MediaWriter (FFmpeg). 7.1b adds the Graphic, DPX and OpenEXR stills and image sequences (p.890, p.900,
// p.1185-1187) and the Audio export's WAVE and AIFF-C files (p.1185).
#pragma once

#include "lumenis/core/rational.h"

#include <QImage>
#include <QList>
#include <QPair>
#include <QSize>
#include <QString>
#include <QStringList>

#include <cstdint>
#include <functional>
#include <optional>
#include <vector>

namespace lumenis::media {

// MOV and MP4 (7.1a); MXF OP1a, XDCAM MXF OP1a and MXF OP1a (legacy) (7.2a, p.886-890, p.1174), all three written by
// FFmpeg's OP1a muxer, which differ in the compressions they offer.
// AVI (Export Settings: AVI, p.1181-1182; ROADMAP 11.6e) through FFmpeg's AVI muxer.
enum class MovieContainer { Mov, Mp4, Mxf, Xdcam, MxfLegacy, Avi, WindowsMedia };

// Source Scaling (p.895): how a frame is fitted to an output raster of another shape.
enum class MovieScaling {
    Stretch,        // "source gets stretched to output geometry"
    Letterbox,      // "Pillarbox/letterbox - source is scaled uniformly to match either the width or the height"
    CenterCrop,     // "Center crop - source is scaled uniformly to match the width of the output raster" (ours: to
                    // fill it, cropping what is outside)
    CenterKeepSize, // "Center keep size - source's size in pixels is mapped 1:1 to output geometry"
};

// One entry of the Export setting's Compression menu (p.895, "Select the Codec Family, Compression, and Color
// Depth"): its family, its FFmpeg encoder and profile, its colour depth and the containers it goes in (ours).
struct MovieCompression {
    QString id;          // the setting's value, "dnxhr_hq"
    QString family;      // "Avid DNxHR", "Apple ProRes", "H.264", "HEVC", "AV1", "Motion JPEG", "PNG", "Uncompressed"
    QString label;       // "Avid DNxHR HQ"
    QString encoder;     // FFmpeg's encoder name, "dnxhd"
    QString profile;     // its "profile" option, "dnxhr_hq"
    QString pixelFormat; // FFmpeg's pixel format, "yuv422p"
    int depth = 8;       // the Color Depth, bits
    bool mov = true, mp4 = false;
    bool bitRate = false; // takes the Bit Rate option
    // MXF OP1a (7.2a): DNxHR, ProRes, the XDCAM HD and Panasonic AVC Long-GOP resolutions go in MXF OP1a; the XDCAM
    // ones also in XDCAM MXF OP1a; JPEG 2000 only in MXF OP1a (legacy) ("available when exporting J2K", p.1174).
    bool op1a = false, xdcam = false, legacy = false;
    int fixedMbps = 0;   // a resolution's own bit rate, e.g. XDCAM-50's 50 Mb/s
    QSize raster{};      // a resolution's own raster for a project of this height (XDCAM-25 and -17: 1440 x 1080)
    QList<QPair<QString, QString>> options{}; // the encoder's options, e.g. MPEG-2's GOP
    // AVI (11.6e): DNxHR, H.264, Motion JPEG, PNG and the uncompressed ones, which AVI files carry by their codec tags
    // (ours: not ProRes, HEVC or AV1, which have no common AVI tag).
    bool avi = false;
};

// Every compression we offer, in the menu's order.
const QList<MovieCompression>& movieCompressions();
const MovieCompression* findMovieCompression(const QString& id);
// The encoder a compression is written with here: its own (libx264, prores_ks, dnxhd) where the codec policy allows
// it, else the operating system's for the same codec (VideoToolbox or Media Foundation's H.264 and HEVC,
// VideoToolbox's ProRes; docs/spec/release-codecs.md); empty when there is none.
QString movieEncoder(const MovieCompression& c);
// Why a compression cannot be exported here, as a sentence for the message ("H.264 cannot be made here: the operating
// system's encoder h264_mf does not open here (...)."); empty when it can.
QString movieCompressionProblem(const MovieCompression& c);
// Whether this build can write it: FFmpeg has the encoder, and it is not a codec awaiting legal review in a build
// without them (codecAllowed, docs/EXTENSIONS.md).
bool movieCompressionAvailable(const MovieCompression& compression);
// Whether `compression` goes in `container`.
bool movieCompressionFits(const MovieCompression& compression, MovieContainer container);

struct MovieExportOptions {
    MovieContainer container = MovieContainer::Mov;
    bool video = true; // Video and Audio, Video Only, Audio Only (p.880)
    bool audio = true;
    QString compression = QStringLiteral("dnxhr_hq");
    int bitRateMbps = 0;      // 0: the encoder's own choice
    QSize size;               // Image Size; empty: the source raster
    MovieScaling scaling = MovieScaling::Letterbox;
    bool fullRange = false;   // Color Levels: RGB (full range) or 601/709 (legal range) (p.881)
    int audioChannels = 2;    // Audio Format: Mono 1, Stereo 2, 5.1 6, 7.1 8 (p.1180)
    bool aac = false;         // AAC rather than PCM (p.897); an MP4 is always AAC, or Opus without AAC (ours)
    int sampleRate = 48000;   // 48 kHz or 44.1 kHz ("does not support sample rates higher than 48kHz", p.879); MXF 48 kHz
    int bitDepth = 24;        // PCM's, 16 or 24
    QString startTimecode;    // embedded in the movie (p.881)
    // AVI's File Field Order (p.1181) for an interlaced project: the project's own order (Project), "Odd (Upper Field
    // First)", "Even (Lower Field First)", or "Single Field ... resizes the single field ... to fit the frame".
    enum class FieldOrder { Project, Upper, Lower, Single };
    FieldOrder fieldOrder = FieldOrder::Project;
    // The project's fields: none when progressive, else whether its upper field comes first.
    std::optional<bool> projectTopFirst;
    // AVI Video Compression (p.1182): "Key Frame Every n frames" (0: the encoder's own) and "Limit Data Rate" in
    // kilobytes a second (0: none), for the long-GOP compressions; the Compression Quality slider (1-100) for Motion JPEG.
    int keyFrameEvery = 0;
    int dataRateKBps = 0;
    int quality = 0; // 0: the encoder's own
};

// What to export: `frames` frames at `frameRate`, each `picture(f)` (any size; fitted to the output raster), and
// the sound at 48 kHz in options' audioChannels channels, `sound(at, count, out)` filling out[channel] with `count`
// samples from sample `at`.
struct MovieSource {
    std::int64_t frames = 0;
    Rational frameRate{25, 1};
    QSize raster;
    std::function<QImage(std::int64_t frame)> picture;
    std::function<void(std::int64_t at, int count, std::vector<std::vector<float>>& out)> sound;
};

// An interlaced project's frame with AVI's File Field Order (MovieExportOptions::fieldOrder): its fields woven the
// other way round, or its first field alone made into a frame; as it is otherwise.
QImage fileFields(const QImage& picture, const MovieExportOptions& options);

// `picture` drawn into an `out` raster by `scaling`, on black.
QImage fitMoviePicture(const QImage& picture, QSize out, MovieScaling scaling);

// Writes the movie. `progress` gets 0 to 1 and returns false to cancel. On failure or cancel the file is removed
// and `error` says why.
bool exportMovie(const QString& path, const MovieSource& source, const MovieExportOptions& options,
                 const std::function<bool(double)>& progress = {}, QString* error = nullptr);

// Windows Media (Editing Guide p.881-882, p.1182-1184; 16.3, windows_media.cpp): "Exporting as Windows Media (Windows
// Only)". An ASF file (.wmv) with Windows Media Video 9 at options' bitRateMbps and Windows Media Audio 9 (mono or
// stereo, 44.1 or 48 kHz), through Media Foundation's encoders, which Windows licenses. exportMovie() sends
// MovieContainer::WindowsMedia here. Elsewhere windowsMediaAvailable() is false and the export fails saying so.
bool windowsMediaAvailable();
bool exportWindowsMedia(const QString& path, const MovieSource& source, const MovieExportOptions& options,
                        const std::function<bool(double)>& progress = {}, QString* error = nullptr);

// ---------------------------------------------------------------- stills and sound files (7.1b)

// The Graphic export's formats (p.1186-1187) and the DPX and OpenEXR exports (p.890, p.900). Cineon through our own
// writer (cineon.h), Photoshop as a one-layer file through our PSD writer (psd.h).
enum class StillFormat { Png, Jpeg, Tiff, Bmp, Pict, Dpx, OpenExr, Cineon, Photoshop };

struct StillOptions {
    StillFormat format = StillFormat::Png;
    QSize size;               // Width x Height; empty: the picture's
    MovieScaling scaling = MovieScaling::Stretch; // Size to Fit (Stretch) or Crop/Pad (CenterKeepSize), p.1186
    bool legalRange = false;  // Color Levels "Keep as Legal Range": RGB squeezed into 16-235
    int depth = 8;            // PNG and TIFF 8 or 16; DPX 8, 10 or 16; OpenEXR 16 (half) or 32 (float)
    int quality = 90;         // JPEG's Quality, 1-100
    // DPX's "Include in Header (Input Device)", at most 32 ASCII characters (field 38), and FPS, "a frame rate ...
    // embed[ded] into the DPX header" (p.891); empty and 0 for none.
    QString dpxInputDevice;
    double dpxFrameRate = 0;
};

// The file name extension of a format: "png", "jpg", "tif", "bmp", "pct", "dpx", "exr", "cin", "psd".
QString stillSuffix(StillFormat format);
// RGB from 0-255 into the legal 16-235.
QImage legalRangePicture(const QImage& picture);
// Writes one still, fitted to the options' size. False with the reason in `error`; nothing is left on failure.
bool writeStill(const QString& path, const QImage& picture, const StillOptions& options, QString* error = nullptr);
// The file of image `number` in a sequence named after `path`: "<folder>/<name>.<number>.<suffix>", the number with at
// least `digits` digits ("Digits in File Name ... The default is 7 ... If the count reached 99 an additional digit is
// added", p.891).
QString numberedStillPath(const QString& path, std::int64_t number, int digits = 7);
// Writes the input device (orientation header, offset 1556) and the frame rate (film header 1724, television header
// 1940; SMPTE 268M) into a DPX file, adding the film and television headers when the file has none (FFmpeg writes a
// 1664-byte header). False with the reason in `error`.
bool setDpxHeaderInfo(const QString& path, const QString& inputDevice, double frameRate, QString* error = nullptr);

// Export Settings: Audio (p.1185): WAVE or AIFF-C, mono or stereo, a sample rate and a bit depth.
struct AudioFileOptions {
    bool aiff = false;
    int channels = 2;       // the source's sound comes in this many channels
    int sampleRate = 48000; // 32, 44.1, 48, 88.2 or 96 kHz; the source's 48 kHz is resampled
    int bitDepth = 24;      // 16 or 24
};

// Writes `source`'s sound (its picture is not used) as one audio file. Same contract as exportMovie.
bool exportAudioFile(const QString& path, const MovieSource& source, const AudioFileOptions& options,
                     const std::function<bool(double)>& progress = {}, QString* error = nullptr);

} // namespace lumenis::media
