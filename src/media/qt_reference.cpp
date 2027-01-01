// QuickTime reference movies (lumenis/media/qt_reference.h; ROADMAP 16.3c). The atoms follow Apple's QuickTime File
// Format Specification (the public "QuickTime File Format" reference): ftyp, then a moov of mvhd and one trak per track,
// each trak's mdia/minf/dinf/dref naming the files by alias records and its stbl listing where their samples are.
#include "lumenis/media/qt_reference.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QObject>
#include <QSaveFile>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>
#include <memory>
#include <optional>
#include <vector>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
}

namespace lumenis::media {

namespace {

// ---------------------------------------------------------------- what the files hold

// One packet of a stream: where it is in its file and how long it is.
struct Packet {
    std::int64_t pos = 0;
    int size = 0;
};

// A stream as a reference movie needs it: its kind and format, and its packets in order.
struct StreamMedia {
    bool sound = false;
    QByteArray fourcc;     // a picture's sample description type ("AVdn", "apch", ...)
    int width = 0;
    int height = 0;
    int sampleRate = 0;    // sound
    int channels = 0;
    int bitsPerSample = 0; // sound: 16, 24 or 32
    bool bigEndian = false;
    bool floating = false;
    std::vector<Packet> packets;
    // Sound: the first sample of each packet, and the samples in all.
    std::vector<std::int64_t> firstSample;
    std::int64_t samples = 0;
};

// QuickTime's type for an intra-frame picture, empty for one it cannot point at.
QByteArray pictureFourcc(const AVCodecParameters* p) {
    switch (p->codec_id) {
    case AV_CODEC_ID_DNXHD: return "AVdn";
    case AV_CODEC_ID_MJPEG: return "jpeg";
    case AV_CODEC_ID_PNG: return "png ";
    case AV_CODEC_ID_PRORES:
        switch (p->profile) {
        case 0: return "apco"; // Proxy
        case 1: return "apcs"; // LT
        case 3: return "apch"; // HQ
        case 4: return "ap4h"; // 4444
        case 5: return "ap4x"; // 4444 XQ
        default: return "apcn"; // 422
        }
    default: return {};
    }
}

// The file's stream read through: its format and every packet's place. Nothing, with `error`, for a file that cannot be
// read or a stream a reference movie cannot point at.
std::optional<StreamMedia> readStream(const QString& path, int stream, QString* error) {
    AVFormatContext* raw = nullptr;
    if (avformat_open_input(&raw, QFile::encodeName(path).constData(), nullptr, nullptr) < 0) {
        *error = QObject::tr("QuickTime Reference: %1 cannot be read.").arg(QDir::toNativeSeparators(path));
        return std::nullopt;
    }
    std::unique_ptr<AVFormatContext, void (*)(AVFormatContext*)> in(raw, [](AVFormatContext* c) { avformat_close_input(&c); });
    if (avformat_find_stream_info(in.get(), nullptr) < 0 || stream < 0 || stream >= static_cast<int>(in->nb_streams)) {
        *error = QObject::tr("QuickTime Reference: %1 has no such stream.").arg(QDir::toNativeSeparators(path));
        return std::nullopt;
    }
    const AVCodecParameters* p = in->streams[stream]->codecpar;
    StreamMedia m;
    if (p->codec_type == AVMEDIA_TYPE_VIDEO) {
        m.fourcc = pictureFourcc(p);
        if (m.fourcc.isEmpty()) {
            *error = QObject::tr("QuickTime Reference: %1's pictures are %2, which a reference movie cannot point at; only "
                                 "intra-frame media (Avid DNx, Apple ProRes, Motion JPEG, PNG) can be. Transcode it first.")
                         .arg(QFileInfo(path).fileName(), QString::fromLatin1(avcodec_get_name(p->codec_id)));
            return std::nullopt;
        }
        m.width = p->width;
        m.height = p->height;
    } else if (p->codec_type == AVMEDIA_TYPE_AUDIO) {
        m.sound = true;
        switch (p->codec_id) {
        case AV_CODEC_ID_PCM_S16LE: m.bitsPerSample = 16; break;
        case AV_CODEC_ID_PCM_S24LE: m.bitsPerSample = 24; break;
        case AV_CODEC_ID_PCM_S32LE: m.bitsPerSample = 32; break;
        case AV_CODEC_ID_PCM_S16BE: m.bitsPerSample = 16; m.bigEndian = true; break;
        case AV_CODEC_ID_PCM_S24BE: m.bitsPerSample = 24; m.bigEndian = true; break;
        case AV_CODEC_ID_PCM_S32BE: m.bitsPerSample = 32; m.bigEndian = true; break;
        case AV_CODEC_ID_PCM_F32LE: m.bitsPerSample = 32; m.floating = true; break;
        default:
            *error = QObject::tr("QuickTime Reference: %1's sound is %2, which a reference movie cannot point at; only "
                                 "uncompressed PCM can be. Transcode it first.")
                         .arg(QFileInfo(path).fileName(), QString::fromLatin1(avcodec_get_name(p->codec_id)));
            return std::nullopt;
        }
        m.sampleRate = p->sample_rate;
        m.channels = p->ch_layout.nb_channels;
        if (m.sampleRate <= 0 || m.channels <= 0) {
            *error = QObject::tr("QuickTime Reference: %1's sound has no rate or channels.").arg(QFileInfo(path).fileName());
            return std::nullopt;
        }
    } else {
        *error = QObject::tr("QuickTime Reference: %1's stream %2 is neither picture nor sound.").arg(QFileInfo(path).fileName()).arg(stream);
        return std::nullopt;
    }
    const int frameBytes = m.sound ? m.channels * m.bitsPerSample / 8 : 0;
    AVPacket* packet = av_packet_alloc();
    while (av_read_frame(in.get(), packet) >= 0) {
        if (packet->stream_index == stream && packet->size > 0) {
            if (packet->pos < 0) {
                av_packet_free(&packet);
                *error = QObject::tr("QuickTime Reference: the places of %1's frames cannot be read.").arg(QFileInfo(path).fileName());
                return std::nullopt;
            }
            m.packets.push_back({packet->pos, packet->size});
            if (m.sound) {
                m.firstSample.push_back(m.samples);
                m.samples += packet->size / frameBytes;
            }
        }
        av_packet_unref(packet);
    }
    av_packet_free(&packet);
    if (m.packets.empty()) {
        *error = QObject::tr("QuickTime Reference: %1 holds no media.").arg(QFileInfo(path).fileName());
        return std::nullopt;
    }
    return m;
}

// ---------------------------------------------------------------- atoms

void be16(QByteArray& b, std::uint32_t v) {
    b.append(static_cast<char>((v >> 8) & 0xFF));
    b.append(static_cast<char>(v & 0xFF));
}
void be32(QByteArray& b, std::uint32_t v) {
    for (int s = 24; s >= 0; s -= 8) b.append(static_cast<char>((v >> s) & 0xFF));
}
void be64(QByteArray& b, std::uint64_t v) {
    for (int s = 56; s >= 0; s -= 8) b.append(static_cast<char>((v >> s) & 0xFF));
}
void zeros(QByteArray& b, int n) {
    b.append(QByteArray(n, '\0'));
}
// An atom of `type` around `body`.
QByteArray atom(const char* type, const QByteArray& body) {
    QByteArray out;
    be32(out, static_cast<std::uint32_t>(body.size() + 8));
    out.append(type, 4);
    out.append(body);
    return out;
}
// A full atom: version 0 and no flags before the body.
QByteArray fullAtom(const char* type, std::uint32_t flags, const QByteArray& body) {
    QByteArray b;
    be32(b, flags & 0x00FFFFFF);
    b.append(body);
    return atom(type, b);
}
// The unity matrix of mvhd and tkhd.
void matrix(QByteArray& b) {
    for (std::uint32_t v : {0x00010000u, 0u, 0u, 0u, 0x00010000u, 0u, 0u, 0u, 0x40000000u}) be32(b, v);
}

// A Macintosh alias record to `file` from a movie in `movieDir`: the file's name, its absolute path (tagged record 2),
// and how many levels up from the movie's folder (nlvl_from, counting the folder itself as one) and down to the file
// (nlvl_to, counting the file) the path between them takes, which is how FFmpeg and QuickTime find it when both have
// moved together.
QByteArray aliasRecord(const QString& file, const QString& movieDir) {
    const QString target = QDir::cleanPath(QFileInfo(file).absoluteFilePath());
    const QStringList to = target.split(QLatin1Char('/'), Qt::SkipEmptyParts);
    const QStringList from = QDir::cleanPath(QFileInfo(movieDir).absoluteFilePath()).split(QLatin1Char('/'), Qt::SkipEmptyParts);
    int common = 0;
    while (common < from.size() && common < to.size() - 1 &&
           from.at(common).compare(to.at(common), Qt::CaseSensitivity::CaseSensitive) == 0) {
        ++common;
    }
    const int nlvlFrom = static_cast<int>(from.size()) - common + 1;
    const int nlvlTo = static_cast<int>(to.size()) - common;
    const QByteArray name = QFileInfo(target).fileName().toUtf8().left(63);
    const QByteArray volume = QByteArrayLiteral("Volume");
    QByteArray r;
    r.append("\0\0\0\0", 4);          // creator code
    be16(r, 0);                       // record size: filled in below
    be16(r, 2);                       // version
    be16(r, 0);                       // kind: a file
    r.append(static_cast<char>(volume.size()));
    r.append(volume.leftJustified(27, '\0'));
    zeros(r, 4);                      // volume created
    r.append("H+", 2);                // file system
    be16(r, 0);                       // disk type
    zeros(r, 4);                      // parent folder id
    r.append(static_cast<char>(name.size()));
    r.append(name.leftJustified(63, '\0'));
    zeros(r, 4);                      // file id
    zeros(r, 4);                      // created
    zeros(r, 8);                      // file type and creator
    be16(r, static_cast<std::uint32_t>(std::max(nlvlFrom, 0)));
    be16(r, static_cast<std::uint32_t>(std::max(nlvlTo, 0)));
    zeros(r, 16);                     // volume attributes, file system id, reserved
    // Tagged records: 2, the absolute path.
    QByteArray path = target.toUtf8();
    be16(r, 2);
    be16(r, static_cast<std::uint32_t>(path.size()));
    if (path.size() % 2) path.append('\0');
    r.append(path);
    be16(r, 0xFFFF);                  // the end
    be16(r, 0);
    r[4] = static_cast<char>((r.size() >> 8) & 0xFF);
    r[5] = static_cast<char>(r.size() & 0xFF);
    return r;
}

// One sample of a track's media: a picture (one packet) or a run of sound samples in one packet.
struct Chunk {
    std::int64_t offset = 0;
    std::int64_t samples = 1; // sound: how many; pictures: 1
    int size = 0;             // pictures: the packet's bytes
    int description = 1;      // the sample description (and so the file) it comes from, from 1
};

// A track's stbl, mdhd and edit list built from its spans.
struct TrackTables {
    QByteArray stbl;
    QByteArray dref;
    std::uint32_t timescale = 1;
    std::uint64_t mediaDuration = 0;
    QByteArray elst;
    std::uint64_t movieDuration = 0; // in the movie's timescale
    int width = 0;
    int height = 0;
};

bool buildTrack(const ReferenceTrack& track, const Rational& rate, const QString& movieDir, std::map<QString, StreamMedia>& cache,
                TrackTables& out, QString* error) {
    const std::int64_t num = rate.num();
    const std::int64_t den = std::max<std::int64_t>(rate.den(), 1);
    // The files, in the order first named: each a data reference and a sample description.
    QList<QString> files;
    std::vector<const StreamMedia*> media;
    std::vector<Chunk> chunks;
    QList<QPair<std::int64_t, std::int64_t>> edits; // (duration in movie units, media time or -1)
    std::int64_t mediaTime = 0;
    for (const ReferenceSpan& span : track.spans) {
        if (span.frames <= 0) continue;
        const std::int64_t duration = span.frames * den;
        if (span.file.isEmpty()) {
            edits.append({duration, -1});
            continue;
        }
        const QString key = span.file + QLatin1Char('#') + QString::number(span.stream);
        // Kept in a map, whose values stay where they are, so `media` may hold their addresses.
        auto found = cache.find(key);
        if (found == cache.end()) {
            auto m = readStream(span.file, span.stream, error);
            if (!m) return false;
            found = cache.emplace(key, std::move(*m)).first;
        }
        const StreamMedia& m = found->second;
        if (m.sound != track.sound) {
            *error = QObject::tr("QuickTime Reference: %1 is not %2.").arg(QFileInfo(span.file).fileName(),
                                                                             track.sound ? QObject::tr("sound") : QObject::tr("a picture"));
            return false;
        }
        qsizetype index = files.indexOf(key);
        if (index < 0) {
            files << key;
            media.push_back(&m);
            index = files.size() - 1;
        }
        const int description = static_cast<int>(index) + 1;
        if (!track.sound) {
            if (span.start < 0 || span.start + span.frames > static_cast<std::int64_t>(m.packets.size())) {
                *error = QObject::tr("QuickTime Reference: %1 has no frames %2 to %3.")
                             .arg(QFileInfo(span.file).fileName())
                             .arg(span.start)
                             .arg(span.start + span.frames - 1);
                return false;
            }
            edits.append({duration, mediaTime * den});
            for (std::int64_t f = span.start; f < span.start + span.frames; ++f) {
                const Packet& p = m.packets[static_cast<std::size_t>(f)];
                chunks.push_back({p.pos, 1, p.size, description});
            }
            mediaTime += span.frames;
        } else {
            // The span's samples at the file's rate: from the time of its start, as many as its frames last.
            const std::int64_t first = (span.start * m.sampleRate * den + num / 2) / num;
            const std::int64_t count = (span.frames * m.sampleRate * den + num / 2) / num;
            if (first < 0 || first + count > m.samples) {
                *error = QObject::tr("QuickTime Reference: %1 has no sound there.").arg(QFileInfo(span.file).fileName());
                return false;
            }
            if (out.timescale <= 1) out.timescale = static_cast<std::uint32_t>(m.sampleRate);
            if (static_cast<std::uint32_t>(m.sampleRate) != out.timescale) {
                *error = QObject::tr("QuickTime Reference: the sound of one track is at more than one sample rate.");
                return false;
            }
            edits.append({duration, mediaTime});
            const int frameBytes = m.channels * m.bitsPerSample / 8;
            std::int64_t at = first;
            const std::int64_t end = first + count;
            auto it = std::upper_bound(m.firstSample.begin(), m.firstSample.end(), at);
            std::size_t packet = static_cast<std::size_t>(std::max<std::ptrdiff_t>(it - m.firstSample.begin() - 1, 0));
            while (at < end && packet < m.packets.size()) {
                const std::int64_t packetFirst = m.firstSample[packet];
                const std::int64_t packetEnd = packetFirst + m.packets[packet].size / frameBytes;
                const std::int64_t take = std::min(end, packetEnd) - at;
                if (take > 0) chunks.push_back({m.packets[packet].pos + (at - packetFirst) * frameBytes, take, 0, description});
                at += std::max<std::int64_t>(take, 0);
                ++packet;
            }
            mediaTime += count;
        }
    }
    if (files.isEmpty()) {
        *error = QObject::tr("QuickTime Reference: a track has no media to point at.");
        return false;
    }
    if (!track.sound) out.timescale = static_cast<std::uint32_t>(num);
    out.mediaDuration = static_cast<std::uint64_t>(track.sound ? mediaTime : mediaTime * den);

    // dref: each file as an alias record.
    QByteArray dref;
    be32(dref, static_cast<std::uint32_t>(files.size()));
    for (const QString& key : files) dref.append(fullAtom("alis", 0, aliasRecord(key.section(QLatin1Char('#'), 0, -2), movieDir)));
    out.dref = fullAtom("dref", 0, dref);

    // stsd: a description per file.
    QByteArray stsd;
    be32(stsd, static_cast<std::uint32_t>(media.size()));
    for (std::size_t i = 0; i < media.size(); ++i) {
        const StreamMedia& m = *media[i];
        QByteArray d;
        zeros(d, 6);
        be16(d, static_cast<std::uint32_t>(i + 1)); // data reference index
        if (!m.sound) {
            be16(d, 0); // version
            be16(d, 0); // revision
            zeros(d, 4); // vendor
            be32(d, 0); // temporal quality
            be32(d, 0); // spatial quality
            be16(d, static_cast<std::uint32_t>(m.width));
            be16(d, static_cast<std::uint32_t>(m.height));
            be32(d, 0x00480000); // 72 dpi
            be32(d, 0x00480000);
            be32(d, 0);
            be16(d, 1); // frames a sample
            zeros(d, 32); // compressor name
            be16(d, 24); // depth
            be16(d, 0xFFFF); // no colour table
            stsd.append(atom(m.fourcc.constData(), d));
            out.width = std::max(out.width, m.width);
            out.height = std::max(out.height, m.height);
        } else {
            // A version 2 sound description of linear PCM ("lpcm"): its rate as a double, the channels, the bits, and
            // the flags (signed integer or float, packed, big-endian where it is).
            be16(d, 2);
            be16(d, 0);
            zeros(d, 4);
            be16(d, 3);
            be16(d, 16);
            be16(d, 0xFFFE);
            be16(d, 0);
            be32(d, 0x00010000);
            be32(d, 72);
            std::uint64_t rateBits = 0;
            const double sampleRate = m.sampleRate;
            std::memcpy(&rateBits, &sampleRate, sizeof rateBits);
            be64(d, rateBits);
            be32(d, static_cast<std::uint32_t>(m.channels));
            be32(d, 0x7F000000);
            be32(d, static_cast<std::uint32_t>(m.bitsPerSample));
            const std::uint32_t flags = (m.floating ? 0x1u : 0x4u) | 0x8u | (m.bigEndian ? 0x2u : 0u);
            be32(d, flags);
            be32(d, static_cast<std::uint32_t>(m.channels * m.bitsPerSample / 8));
            be32(d, 1);
            stsd.append(atom("lpcm", d));
        }
    }

    QByteArray stts;
    be32(stts, 1);
    if (track.sound) {
        be32(stts, static_cast<std::uint32_t>(mediaTime));
        be32(stts, 1);
    } else {
        be32(stts, static_cast<std::uint32_t>(chunks.size()));
        be32(stts, static_cast<std::uint32_t>(den));
    }
    // stsc: runs of chunks with the same samples per chunk and description.
    QByteArray stscBody;
    std::uint32_t runs = 0;
    for (std::size_t i = 0; i < chunks.size(); ++i) {
        if (i > 0 && chunks[i].samples == chunks[i - 1].samples && chunks[i].description == chunks[i - 1].description) continue;
        be32(stscBody, static_cast<std::uint32_t>(i + 1));
        be32(stscBody, static_cast<std::uint32_t>(chunks[i].samples));
        be32(stscBody, static_cast<std::uint32_t>(chunks[i].description));
        ++runs;
    }
    QByteArray stsc;
    be32(stsc, runs);
    stsc.append(stscBody);
    QByteArray stsz;
    if (track.sound) {
        const StreamMedia& m = *media.front();
        be32(stsz, static_cast<std::uint32_t>(m.channels * m.bitsPerSample / 8));
        be32(stsz, static_cast<std::uint32_t>(mediaTime));
    } else {
        be32(stsz, 0);
        be32(stsz, static_cast<std::uint32_t>(chunks.size()));
        for (const Chunk& c : chunks) be32(stsz, static_cast<std::uint32_t>(c.size));
    }
    QByteArray co64;
    be32(co64, static_cast<std::uint32_t>(chunks.size()));
    for (const Chunk& c : chunks) be64(co64, static_cast<std::uint64_t>(c.offset));
    out.stbl = atom("stbl", fullAtom("stsd", 0, stsd) + fullAtom("stts", 0, stts) + fullAtom("stsc", 0, stsc) +
                                fullAtom("stsz", 0, stsz) + fullAtom("co64", 0, co64));

    // The edit list, and the track's length in the movie's timescale.
    QByteArray elst;
    be32(elst, static_cast<std::uint32_t>(edits.size()));
    for (const auto& [duration, time] : edits) {
        be32(elst, static_cast<std::uint32_t>(duration));
        be32(elst, static_cast<std::uint32_t>(time));
        be32(elst, 0x00010000); // rate 1.0
        out.movieDuration += static_cast<std::uint64_t>(duration);
    }
    out.elst = fullAtom("elst", 0, elst);
    return true;
}

} // namespace

bool writeReferenceMovie(const QString& path, const QList<ReferenceTrack>& tracks, const Rational& rate, QString* error) {
    QString why;
    auto fail = [&](const QString& text) {
        if (error) *error = text;
        QFile::remove(path);
        return false;
    };
    if (rate.num() <= 0 || rate.den() <= 0) return fail(QObject::tr("QuickTime Reference: the movie has no frame rate."));
    const QString movieDir = QFileInfo(path).absolutePath();
    std::map<QString, StreamMedia> cache;
    std::vector<TrackTables> built;
    for (const ReferenceTrack& track : tracks) {
        TrackTables t;
        bool any = false;
        for (const ReferenceSpan& s : track.spans) any = any || (!s.file.isEmpty() && s.frames > 0);
        if (!any) continue;
        if (!buildTrack(track, rate, movieDir, cache, t, &why)) return fail(why);
        built.push_back(std::move(t));
    }
    if (built.empty()) return fail(QObject::tr("QuickTime Reference: there is no media to point at."));

    const auto timescale = static_cast<std::uint32_t>(rate.num());
    std::uint64_t duration = 0;
    for (const TrackTables& t : built) duration = std::max(duration, t.movieDuration);
    QByteArray moov;
    {
        QByteArray mvhd;
        be32(mvhd, 0); // created
        be32(mvhd, 0); // modified
        be32(mvhd, timescale);
        be32(mvhd, static_cast<std::uint32_t>(duration));
        be32(mvhd, 0x00010000); // rate
        be16(mvhd, 0x0100);     // volume
        zeros(mvhd, 10);
        matrix(mvhd);
        zeros(mvhd, 24); // preview, poster, selection, current time
        be32(mvhd, static_cast<std::uint32_t>(built.size() + 1)); // next track id
        moov.append(fullAtom("mvhd", 0, mvhd));
    }
    for (std::size_t i = 0; i < built.size(); ++i) {
        const TrackTables& t = built[i];
        const bool sound = t.width == 0;
        QByteArray tkhd;
        be32(tkhd, 0);
        be32(tkhd, 0);
        be32(tkhd, static_cast<std::uint32_t>(i + 1));
        be32(tkhd, 0);
        be32(tkhd, static_cast<std::uint32_t>(t.movieDuration));
        zeros(tkhd, 8);
        be16(tkhd, 0); // layer
        be16(tkhd, 0); // alternate group
        be16(tkhd, sound ? 0x0100 : 0);
        be16(tkhd, 0);
        matrix(tkhd);
        be32(tkhd, static_cast<std::uint32_t>(t.width) << 16);
        be32(tkhd, static_cast<std::uint32_t>(t.height) << 16);
        QByteArray mdhd;
        be32(mdhd, 0);
        be32(mdhd, 0);
        be32(mdhd, t.timescale);
        be32(mdhd, static_cast<std::uint32_t>(t.mediaDuration));
        be16(mdhd, 0); // language
        be16(mdhd, 0); // quality
        auto handler = [](const char* component, const char* subtype, const char* name) {
            QByteArray h;
            h.append(component, 4);
            h.append(subtype, 4);
            zeros(h, 12);
            h.append(static_cast<char>(std::strlen(name)));
            h.append(name);
            return fullAtom("hdlr", 0, h);
        };
        QByteArray header;
        if (sound) {
            be16(header, 0);
            be16(header, 0);
            header = fullAtom("smhd", 0, header);
        } else {
            be16(header, 0x40); // copy
            zeros(header, 6);
            header = fullAtom("vmhd", 1, header);
        }
        const QByteArray minf = atom("minf", header + handler("dhlr", "alis", "Alias Data Handler") + atom("dinf", t.dref) + t.stbl);
        const QByteArray mdia = atom("mdia", fullAtom("mdhd", 0, mdhd) +
                                                 handler("mhlr", sound ? "soun" : "vide", sound ? "Sound Media Handler" : "Video Media Handler") +
                                                 minf);
        moov.append(atom("trak", fullAtom("tkhd", 0xF, tkhd) + atom("edts", t.elst) + mdia));
    }
    QByteArray ftyp;
    ftyp.append("qt  ", 4);
    be32(ftyp, 0x20050300);
    ftyp.append("qt  ", 4);
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly)) return fail(QObject::tr("QuickTime Reference: %1 cannot be written.").arg(QDir::toNativeSeparators(path)));
    file.write(atom("ftyp", ftyp));
    file.write(atom("moov", moov));
    if (!file.commit()) return fail(QObject::tr("QuickTime Reference: %1 cannot be written.").arg(QDir::toNativeSeparators(path)));
    return true;
}

} // namespace lumenis::media
