// Logged clips and Decompose (lumenis/model/capture_log.h).
#include "lumenis/model/capture_log.h"

#include "lumenis/core/mob_id.h"
#include "lumenis/core/timecode.h"
#include "lumenis/model/sequence.h"

#include <QDateTime>
#include <QRegularExpression>

#include <algorithm>
#include <map>

namespace lumenis::model {

namespace {

QString timecodeText(std::int64_t frames, const Rational& rate, bool drop) {
    return QString::fromStdString(Timecode(frames, TimecodeFormat::forRate(rate, drop)).toString());
}

std::optional<std::int64_t> timecodeFrames(const QString& text, const Rational& rate, bool* drop) {
    const bool d = text.contains(QLatin1Char(';'));
    if (drop) *drop = d;
    const auto tc = Timecode::parse(text.toStdString(), TimecodeFormat::forRate(rate, d));
    if (!tc) return std::nullopt;
    return tc->frameCount();
}

QString tapeOf(const BinItem& clip, ClipSource::Kind kind) {
    if (kind == ClipSource::Kind::Tape && !clip.fields.value(QStringLiteral("Tape")).isEmpty()) return clip.fields.value(QStringLiteral("Tape"));
    for (const ClipSource& s : clip.sources) {
        if (s.kind == kind) return kind == ClipSource::Kind::Import && !s.path.isEmpty() ? s.path : s.name;
    }
    return {};
}

} // namespace

std::optional<TapeRange> tapeRangeOf(const BinItem& clip) {
    TapeRange r;
    r.tape = tapeOf(clip, ClipSource::Kind::Tape);
    if (r.tape.isEmpty()) return std::nullopt;
    const auto start = timecodeFrames(clip.fields.value(QStringLiteral("Start")), clip.editRate, &r.drop);
    if (!start) return std::nullopt;
    r.start = *start;
    r.length = clip.durationFrames;
    return r;
}

BinItem loggedClip(const QString& name, const QString& tape, std::int64_t start, std::int64_t length, const Rational& rate,
                   bool drop, bool video, int audio, const QString& comment) {
    BinItem item;
    item.id = newItemId();
    item.mobId = MobId::generate();
    item.name = name;
    item.created = QDateTime::currentDateTimeUtc();
    item.modified = item.created;
    item.editRate = rate;
    item.durationFrames = std::max<std::int64_t>(length, 1);
    item.kind = video ? BinItemKind::MasterClip : BinItemKind::AudioClip;
    const QString startText = timecodeText(start, rate, drop);
    item.fields.insert(QStringLiteral("Start"), startText);
    item.fields.insert(QStringLiteral("End"), timecodeText(start + item.durationFrames, rate, drop));
    QStringList tracks;
    if (video) tracks << QStringLiteral("V1");
    for (int a = 1; a <= audio; ++a) tracks << QStringLiteral("A%1").arg(a);
    item.fields.insert(QStringLiteral("Tracks"), tracks.join(QLatin1Char(' ')));
    item.fields.insert(QStringLiteral("Tape"), tape);
    if (!comment.isEmpty()) item.fields.insert(QStringLiteral("Comments"), comment);
    ClipSource source;
    source.kind = ClipSource::Kind::Tape;
    source.mob = MobId::generate();
    source.name = tape;
    source.startTimecode = startText;
    item.sources << source;
    return item;
}

DecomposeResult decompose(BinItem& sequenceItem, const DecomposeLookup& lookup, const std::function<bool(const BinItem&)>& online,
                          const DecomposeOptions& options, const QStringList& names) {
    DecomposeResult result;
    Sequence seq = Sequence::fromItem(sequenceItem);
    // What each clip's segments use of it, in the clip's frames.
    struct Use {
        BinItem clip;
        std::int64_t first = 0;
        std::int64_t end = 0;
    };
    std::map<QString, Use> uses; // by clip id, in the order first met
    QStringList order;
    auto eligible = [&](const BinItem& clip) {
        if (clip.kind != BinItemKind::MasterClip && clip.kind != BinItemKind::AudioClip && clip.kind != BinItemKind::Subclip) return false;
        if (options.offlineOnly && online && online(clip)) return false;
        const bool tape = !tapeOf(clip, ClipSource::Kind::Tape).isEmpty();
        const bool file = !tape && !tapeOf(clip, ClipSource::Kind::Import).isEmpty();
        switch (options.sources) {
        case DecomposeOptions::Sources::Captured: return tape;
        case DecomposeOptions::Sources::Imported: return file;
        case DecomposeOptions::Sources::Both: return tape || file;
        }
        return false;
    };
    for (const Track& t : seq.tracks()) {
        for (const Segment& s : t.segments) {
            if (s.isFiller() || s.hasNest()) continue;
            const auto clip = lookup(s.binId, s.clipId);
            if (!clip || !eligible(*clip)) continue;
            auto it = uses.find(clip->id);
            if (it == uses.end()) {
                uses.emplace(clip->id, Use{*clip, s.sourceIn, s.sourceIn + s.length});
                order << clip->id;
            } else {
                it->second.first = std::min(it->second.first, s.sourceIn);
                it->second.end = std::max(it->second.end, s.sourceIn + s.length);
            }
        }
    }
    // The new clips: the use plus handles, inside the clip unless extending.
    std::map<QString, std::pair<BinItem, std::int64_t>> made; // old clip id -> new clip, its first frame in the old clip
    QStringList taken = names;
    for (const QString& id : order) {
        const Use& u = uses.at(id);
        std::int64_t first = u.first - options.handles;
        std::int64_t end = u.end + options.handles;
        if (!options.extend) {
            first = std::max<std::int64_t>(first, 0);
            end = std::min(end, std::max(u.clip.durationFrames, u.end));
        }
        int n = 1;
        QString name;
        do {
            name = QStringLiteral("%1.new.%2").arg(u.clip.name).arg(n++, 2, 10, QLatin1Char('0'));
        } while (taken.contains(name));
        taken << name;
        bool drop = false;
        const auto start = timecodeFrames(u.clip.fields.value(QStringLiteral("Start")), u.clip.editRate, &drop).value_or(0);
        const QString tracks = u.clip.fields.value(QStringLiteral("Tracks"));
        int audio = 0;
        for (const QString& t : tracks.split(QLatin1Char(' '), Qt::SkipEmptyParts)) {
            if (t.startsWith(QLatin1Char('A'))) audio = std::max(audio, t.mid(1).toInt());
        }
        const bool video = tracks.contains(QLatin1Char('V')) || u.clip.kind == BinItemKind::MasterClip;
        const QString tape = tapeOf(u.clip, ClipSource::Kind::Tape);
        BinItem clip = loggedClip(name, tape, start + first, end - first, u.clip.editRate, drop, video, audio,
                                  u.clip.fields.value(QStringLiteral("Comments")));
        if (tape.isEmpty()) {
            // An imported clip: its file is the source (Batch Import takes it again, p.236).
            clip.fields.remove(QStringLiteral("Tape"));
            clip.sources.clear();
            for (const ClipSource& s : u.clip.sources) {
                if (s.kind == ClipSource::Kind::Import) clip.sources << s;
            }
        }
        // Film and other columns the clip had go with it (p.183), but not the media's.
        for (auto f = u.clip.fields.cbegin(); f != u.clip.fields.cend(); ++f) {
            static const QStringList media{QStringLiteral("Start"), QStringLiteral("End"), QStringLiteral("Duration"), QStringLiteral("Tracks"),
                                           QStringLiteral("Video"), QStringLiteral("Drive"), QStringLiteral("Source File"),
                                           QStringLiteral("Source Path"), QStringLiteral("Offline")};
            if (!media.contains(f.key()) && !clip.fields.contains(f.key())) clip.fields.insert(f.key(), f.value());
        }
        made.emplace(id, std::make_pair(clip, first));
        result.clips << clip;
    }
    for (const Track& t : seq.tracks()) {
        Track* track = seq.track(t.name());
        for (Segment& s : track->segments) {
            if (s.isFiller()) continue;
            const auto it = made.find(s.clipId);
            if (it == made.end()) continue;
            s.clipId = it->second.first.id;
            s.sourceMob = it->second.first.mobId;
            s.name = it->second.first.name;
            s.sourceIn -= it->second.second;
            ++result.segments;
        }
    }
    if (result.segments > 0) seq.storeIn(sequenceItem);
    return result;
}

QChar pulldownPhaseAt(std::int64_t frame30, QChar zero) {
    static const QString cycle = QStringLiteral("ABXCD");
    const qsizetype at = std::max<qsizetype>(cycle.indexOf(zero.toUpper()), 0);
    const std::int64_t step = ((frame30 % 5) + 5) % 5;
    return cycle.at(static_cast<qsizetype>((at + step) % 5));
}

bool setPulldownPhase(BinItem& clip, QChar zero) {
    QString text = clip.fields.value(QStringLiteral("TC 30")).trimmed();
    if (text.isEmpty()) {
        const double fps = clip.editRate.toDouble();
        if (fps < 29.9 || fps > 30.01) return false;
        text = clip.fields.value(QStringLiteral("Start")).trimmed();
    }
    // The timecode's frame digits: "the last digit of its timecode" names the phase (p.209), with drop-frame too.
    static const QRegularExpression tc(QStringLiteral("^\\d{1,2}[:;.]\\d{2}[:;.]\\d{2}[:;.](\\d{2})$"));
    const auto m = tc.match(text);
    if (!m.hasMatch()) return false;
    const QChar phase = pulldownPhaseAt(m.captured(1).toInt(), zero);
    if (phase == QLatin1Char('X')) return false;
    clip.fields.insert(QStringLiteral("Pullin"), QString(phase));
    return true;
}

} // namespace lumenis::model
