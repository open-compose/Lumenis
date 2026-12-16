#include "lumenis/media/mixdown.h"

#include "lumenis/model/multichannel.h"
#include "lumenis/model/sequence.h"

#include <QJsonArray>
#include <QObject>

#include <algorithm>
#include <cmath>

// Audio Mixdown (mixdown.h). The pieces are those playback mixes; a mono mixdown gives each piece
// its own gain on one channel, the others the playback mix through the matrix of their format.
namespace lumenis::media {

QString mixdownFormatName(MixdownFormat format) {
    switch (format) {
    case MixdownFormat::Mono: return QStringLiteral("Mono");
    case MixdownFormat::DualMono: return QStringLiteral("Dual Mono");
    case MixdownFormat::Stereo: return QStringLiteral("Stereo");
    case MixdownFormat::Surround51: return QStringLiteral("5.1");
    case MixdownFormat::Surround71: return QStringLiteral("7.1");
    case MixdownFormat::Adaptive: return QStringLiteral("Adaptive");
    }
    return QStringLiteral("Stereo");
}

std::optional<MixdownFormat> mixdownFormatFromName(const QString& name) {
    for (MixdownFormat f : {MixdownFormat::Mono, MixdownFormat::DualMono, MixdownFormat::Stereo, MixdownFormat::Surround51,
                            MixdownFormat::Surround71, MixdownFormat::Adaptive}) {
        if (mixdownFormatName(f) == name) return f;
    }
    return std::nullopt;
}

QJsonObject MultiMix::toJson() const {
    QJsonArray outs;
    for (const MixOutput& o : outputs) {
        QJsonObject j;
        if (!o.name.isEmpty()) j.insert(QStringLiteral("name"), o.name);
        j.insert(QStringLiteral("format"), mixdownFormatName(o.format));
        if (o.masterFader) j.insert(QStringLiteral("master"), true);
        j.insert(QStringLiteral("inputs"), QJsonArray::fromStringList(o.inputs));
        outs.append(j);
    }
    QJsonObject j;
    j.insert(QStringLiteral("outputs"), outs);
    j.insert(QStringLiteral("useMarks"), useMarks);
    j.insert(QStringLiteral("newSequence"), newSequence);
    if (!sequenceName.isEmpty()) j.insert(QStringLiteral("sequenceName"), sequenceName);
    if (excludeVideoAndData) j.insert(QStringLiteral("excludeVideoAndData"), true);
    return j;
}

MultiMix MultiMix::fromJson(const QJsonObject& o) {
    MultiMix m;
    for (const QJsonValue& v : o.value(QStringLiteral("outputs")).toArray()) {
        const QJsonObject j = v.toObject();
        MixOutput out;
        out.name = j.value(QStringLiteral("name")).toString();
        out.format = mixdownFormatFromName(j.value(QStringLiteral("format")).toString()).value_or(MixdownFormat::Stereo);
        out.masterFader = j.value(QStringLiteral("master")).toBool();
        for (const QJsonValue& t : j.value(QStringLiteral("inputs")).toArray()) out.inputs << t.toString();
        m.outputs << out;
    }
    m.useMarks = o.value(QStringLiteral("useMarks")).toBool(true);
    m.newSequence = o.value(QStringLiteral("newSequence")).toBool(true);
    m.sequenceName = o.value(QStringLiteral("sequenceName")).toString();
    m.excludeVideoAndData = o.value(QStringLiteral("excludeVideoAndData")).toBool();
    return m;
}

int multiMixTracks(const MultiMix& mix) {
    int n = 0;
    for (const MixOutput& o : mix.outputs) n += o.format == MixdownFormat::DualMono ? 2 : 1;
    return n;
}

int multiMixTrackNumber(const MultiMix& mix, int output) {
    int n = 1;
    for (int i = 0; i < output && i < mix.outputs.size(); ++i) n += mix.outputs.at(i).format == MixdownFormat::DualMono ? 2 : 1;
    return n;
}

QString multiMixProblem(const MultiMix& mix) {
    if (mix.outputs.isEmpty()) return QObject::tr("Add an output.");
    if (multiMixTracks(mix) > kMultiMixTracks) return QObject::tr("A mix has at most %1 output tracks.").arg(kMultiMixTracks);
    for (int i = 0; i < mix.outputs.size(); ++i) {
        const MixOutput& o = mix.outputs.at(i);
        const int number = multiMixTrackNumber(mix, i);
        if (o.inputs.isEmpty()) return QObject::tr("Output %1 has no inputs.").arg(number);
        if (o.format == MixdownFormat::DualMono && number % 2 == 0) {
            return QObject::tr("Only odd-numbered tracks can be set to Dual Mono (output %1).").arg(number);
        }
    }
    return {};
}

namespace {

std::vector<AudioPiece> piecesFor(const MixdownRequest& r) {
    const QStringList tracks = r.tracks;
    std::vector<AudioPiece> pieces =
        audioPieces(r.sequence, r.clips, [&tracks](const QString& t) { return tracks.contains(t); }, r.alternatingPan);
    const float master = !r.includeMaster ? 1.0f
                         : r.masterGainDb <= model::kGainOff
                             ? 0.0f
                             : static_cast<float>(std::pow(10.0, r.masterGainDb / 20.0));
    for (AudioPiece& p : pieces) {
        if (r.format == MixdownFormat::Mono) {
            // All on the left, which the mono output takes alone.
            p.left = p.gain;
            p.right = 0.0f;
            p.monoGain = true;
            p.speaker = -1;
            p.surround.reset();
        }
        p.left *= master;
        p.right *= master;
        p.scale = master;
    }
    return pieces;
}

// The Audio Track Effects of the tracks mixed down: they are heard in the mix, so they go into it.
TrackInserts insertsFor(const MixdownRequest& r) {
    TrackInserts all = trackInserts(r.sequence);
    for (auto it = all.begin(); it != all.end();) {
        // A multichannel track's channels are "A1", "A1#2" ... (channelTrackKey()).
        it = r.tracks.contains(it->first.section(QLatin1Char('#'), 0, 0)) ? std::next(it) : all.erase(it);
    }
    return all;
}

} // namespace

int mixdownChannels(MixdownFormat format) {
    switch (format) {
    case MixdownFormat::Mono: return 1;
    case MixdownFormat::DualMono:
    case MixdownFormat::Stereo: return 2;
    case MixdownFormat::Surround51: return 6;
    case MixdownFormat::Surround71: return 8;
    case MixdownFormat::Adaptive: return 1;
    }
    return 2;
}

model::AudioFormat mixdownTrackFormat(MixdownFormat format) {
    switch (format) {
    case MixdownFormat::Mono:
    case MixdownFormat::DualMono: return model::AudioFormat::Mono;
    case MixdownFormat::Stereo: return model::AudioFormat::Stereo;
    case MixdownFormat::Surround51: return model::AudioFormat::Surround51;
    case MixdownFormat::Surround71: return model::AudioFormat::Surround71;
    case MixdownFormat::Adaptive: return model::AudioFormat::Adaptive;
    }
    return model::AudioFormat::Mono;
}

namespace {

// The output's gains from the bus: L alone for Mono (each piece's gain is there), else the track
// format's fold of the sequence's mix.
std::vector<SpeakerGains> matrixFor(const MixdownRequest& r) {
    if (r.format == MixdownFormat::Mono) {
        SpeakerGains left{};
        left[static_cast<std::size_t>(Speaker::L)] = 1.0f;
        return {left};
    }
    const model::AudioFormat target =
        r.format == MixdownFormat::DualMono ? model::AudioFormat::Stereo : mixdownTrackFormat(r.format);
    return trackMatrix(model::Sequence::fromItem(r.sequence).mixFormat(), target);
}

} // namespace

QStringList adaptiveMixdownTracks(const MixdownRequest& request) {
    QStringList out;
    const model::Sequence seq = model::Sequence::fromItem(request.sequence);
    for (const model::Track& t : seq.tracks()) {
        if (t.kind == model::TrackKind::Audio && request.tracks.contains(t.name()) && out.size() < kAdaptiveMixdownChannels) {
            out << t.name();
        }
    }
    return out;
}

int mixdownChannels(const MixdownRequest& request) {
    if (request.direct) return static_cast<int>(directOutChannels(request).size());
    if (request.format == MixdownFormat::Adaptive) return std::max(1, static_cast<int>(adaptiveMixdownTracks(request).size()));
    return mixdownChannels(request.format);
}

QStringList directOutChannels(const MixdownRequest& request) {
    QStringList out;
    const model::Sequence seq = model::Sequence::fromItem(request.sequence);
    for (const model::Track& t : seq.tracks()) {
        if (t.kind != model::TrackKind::Audio || !request.tracks.contains(t.name())) continue;
        const int n = std::max(1, model::trackChannels(t));
        for (int c = 0; c < n && out.size() < kDirectOutChannels; ++c) out << channelTrackKey(t.name(), c);
    }
    return out;
}

MixdownRenderer::MixdownRenderer(const MixdownRequest& request)
    : channels_(mixdownChannels(request.format)),
      offset_(framesToSamples(request.start, request.sequence.editRate)),
      samples_(std::max<std::int64_t>(framesToSamples(request.end, request.sequence.editRate) - offset_, 0)),
      mix_(request.direct || request.format == MixdownFormat::Adaptive ? std::vector<AudioPiece>{} : piecesFor(request),
           request.direct || request.format == MixdownFormat::Adaptive ? TrackInserts{} : insertsFor(request)) {
    const bool adaptive = !request.direct && request.format == MixdownFormat::Adaptive;
    if (!request.direct && !adaptive) {
        mix_.setOutput(matrixFor(request));
        return;
    }
    // Direct Out: each output plays its channel's pieces at their volume, on the left alone, without their pan, and
    // through that track's inserts. An Adaptive mixdown: each output a track's channels so, summed.
    const QStringList keys = adaptive ? adaptiveMixdownTracks(request) : directOutChannels(request);
    const auto belongs = [adaptive](const QString& pieceTrack, const QString& key) {
        return pieceTrack == key || (adaptive && pieceTrack.section(QLatin1Char('#'), 0, 0) == key);
    };
    const float master = !adaptive || !request.includeMaster ? 1.0f
                         : request.masterGainDb <= model::kGainOff
                             ? 0.0f
                             : static_cast<float>(std::pow(10.0, request.masterGainDb / 20.0));
    channels_ = static_cast<int>(keys.size());
    const std::vector<AudioPiece> all = audioPieces(
        request.sequence, request.clips, [&request](const QString& t) { return request.tracks.contains(t); }, request.alternatingPan);
    const TrackInserts inserts = insertsFor(request);
    SpeakerGains left{};
    left[static_cast<std::size_t>(Speaker::L)] = 1.0f;
    for (const QString& key : keys) {
        std::vector<AudioPiece> pieces;
        for (AudioPiece p : all) {
            if (!belongs(p.track, key)) continue;
            p.left = p.gain * master;
            p.scale *= master;
            p.right = 0.0f;
            p.monoGain = true;
            p.speaker = -1;
            p.surround.reset();
            pieces.push_back(std::move(p));
        }
        TrackInserts own;
        for (const auto& insert : inserts) {
            if (belongs(insert.first, key)) own.insert(insert);
        }
        auto mix = std::make_unique<AudioMix>(std::move(pieces), own);
        mix->setOutput(std::vector<SpeakerGains>{left});
        direct_.push_back(std::move(mix));
    }
}

void MixdownRenderer::render(std::int64_t at, int count, std::vector<std::vector<float>>& out) {
    if (!direct_.empty()) {
        out.resize(direct_.size());
        for (std::size_t c = 0; c < direct_.size(); ++c) {
            out[c].assign(static_cast<std::size_t>(std::max(count, 0)), 0.0f);
            if (count > 0) direct_[c]->render(offset_ + at, count, out[c].data());
        }
        return;
    }
    const auto chs = static_cast<std::size_t>(channels_);
    std::vector<float> mixed(chs * static_cast<std::size_t>(std::max(count, 0)));
    if (count > 0) mix_.render(offset_ + at, count, mixed.data());
    out.resize(chs);
    for (std::size_t c = 0; c < chs; ++c) {
        std::vector<float>& o = out[c];
        o.resize(static_cast<std::size_t>(std::max(count, 0)));
        for (int i = 0; i < count; ++i) o[static_cast<std::size_t>(i)] = mixed[chs * static_cast<std::size_t>(i) + c];
    }
}

std::optional<model::BinItem> mixdownClip(const MixdownRequest& request, const QString& name, const QString& startTimecode,
                                          const MediaCreation& creation, QString* error) {
    if (request.end <= request.start) {
        if (error) *error = QObject::tr("There is nothing to mix down between the marks.");
        return std::nullopt;
    }
    if (request.tracks.isEmpty()) {
        if (error) *error = QObject::tr("Select the audio tracks to mix down.");
        return std::nullopt;
    }
    MixdownRenderer renderer(request);
    auto clip = renderedAudioClip(
        name, request.sequence.editRate, request.end - request.start, renderer.channels(),
        [&renderer](std::int64_t at, int count, std::vector<std::vector<float>>& out) { renderer.render(at, count, out); },
        startTimecode, creation, error);
    // A stereo or surround mixdown is one multichannel track (p.732), an Adaptive one one Adaptive group.
    const model::AudioFormat format = mixdownTrackFormat(request.format);
    const int count = format == model::AudioFormat::Adaptive ? renderer.channels() : 0;
    if (clip && format != model::AudioFormat::Mono && !model::setTrackFormats(*clip, {model::ChannelGroup{format, 1, count}}, error)) {
        return std::nullopt;
    }
    return clip;
}

} // namespace lumenis::media
