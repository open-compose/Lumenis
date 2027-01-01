// Export As QuickTime Reference (Editing Guide p.880, p.1173; ROADMAP 16.3c): the sequence (or a clip, through a sequence
// of its own) as a reference movie whose tracks point at the media its segments play (media::writeReferenceMovie). A
// reference movie composes nothing, so what it can hold is what plays straight from the media: one picture track, and
// sound tracks whose clips' channels are files or streams of their own, each segment without effects or transitions.
// Anything else is refused with what to do first (a mixdown, a render, a transcode). Filler is an empty edit.
#include "lumenis/ui/main_window.h"

#include "lumenis/media/link.h"
#include "lumenis/media/qt_reference.h"
#include "lumenis/ui/composer.h"

namespace lumenis::ui {

bool MainWindow::exportReferenceMovie(const model::Sequence& seq, const Rational& rate, std::int64_t start, std::int64_t end,
                                      const QStringList& videoTracks, const QStringList& audioTracks, const QString& path,
                                      QString* error) {
    auto fail = [&](const QString& text) {
        if (error) *error = text;
        return false;
    };
    // The spans of a track between `start` and `end`; `sound` picks the clip's channel from the segment's source track.
    auto spansOf = [&](const model::Track& track, bool sound, QList<media::ReferenceSpan>& out, QString* why) {
        std::int64_t at = 0;
        for (const model::Segment& s : track.segments) {
            const std::int64_t segStart = at;
            at += s.length;
            const std::int64_t from = std::max(segStart, start);
            const std::int64_t to = std::min(at, end);
            if (to <= from) continue;
            media::ReferenceSpan span;
            span.frames = to - from;
            if (s.isFiller()) {
                out << span;
                continue;
            }
            if (s.effect || s.transition || s.hasNest()) {
                *why = tr("%1 has an effect, transition or nest at %2: a reference movie points at media only. Render or "
                          "mix the sequence down first.").arg(track.name()).arg(segStart);
                return false;
            }
            const auto clip = composer_->resolve(s.binId, s.clipId);
            const auto link = clip ? media::linkOf(*clip) : std::nullopt;
            if (!clip || !link || link->unlinked) {
                *why = tr("%1's clip at %2 has no media.").arg(track.name()).arg(segStart);
                return false;
            }
            if (!link->conformed && !(link->rate == clip->editRate)) {
                *why = tr("%1's clip at %2 runs at another rate than its media: transcode it first.").arg(track.name()).arg(segStart);
                return false;
            }
            const std::int64_t clipFrame = s.sourceIn + (from - segStart);
            if (!sound) {
                if (link->videoStream < 0) {
                    *why = tr("%1's clip at %2 has no picture.").arg(track.name()).arg(segStart);
                    return false;
                }
                span.file = link->path;
                span.stream = link->videoStream;
                span.start = link->fileFrame(clipFrame, clip->editRate);
            } else {
                const int channel = s.sourceTrack.mid(1).toInt() - 1;
                const auto where = link->channelOf(std::max(channel, 0));
                const qsizetype streamIndex = where ? link->audioStreams.indexOf(where->first) : -1;
                if (!where || streamIndex < 0) {
                    *why = tr("%1's clip at %2 has no %3.").arg(track.name()).arg(segStart).arg(s.sourceTrack);
                    return false;
                }
                // QuickTime plays a stream's channels together: a channel of a stream of several cannot be pointed at alone.
                if (link->streamChannels.value(streamIndex, 1) != 1) {
                    *why = tr("%1's clip at %2 keeps its sound channels together in one stream: consolidate or transcode it "
                              "first, so each channel is a file of its own.").arg(track.name()).arg(segStart);
                    return false;
                }
                span.file = link->audioFile(std::max(channel, 0));
                span.stream = where->first;
                span.start = link->fileFrame(clipFrame, clip->editRate);
            }
            out << span;
        }
        return true;
    };
    QList<media::ReferenceTrack> tracks;
    QString why;
    // "Same as Source ... Media Composer links to the original media files" (p.880): one picture, so one video track.
    const model::Track* picture = nullptr;
    for (const QString& name : videoTracks) {
        const model::Track* t = seq.track(name);
        if (!t) continue;
        std::int64_t at = 0;
        bool used = false;
        for (const model::Segment& s : t->segments) {
            if (!s.isFiller() && at < end && at + s.length > start) used = true;
            at += s.length;
        }
        if (!used) continue;
        if (picture) return fail(tr("A reference movie holds one picture track, and %1 and %2 both have material: mix the video "
                                    "down first (Video Mixdown).").arg(picture->name(), t->name()));
        picture = t;
    }
    if (picture) {
        media::ReferenceTrack track;
        if (!spansOf(*picture, false, track.spans, &why)) return fail(why);
        tracks << track;
    }
    for (const QString& name : audioTracks) {
        const model::Track* t = seq.track(name);
        if (!t) continue;
        media::ReferenceTrack track;
        track.sound = true;
        if (!spansOf(*t, true, track.spans, &why)) return fail(why);
        tracks << track;
    }
    if (!media::writeReferenceMovie(path, tracks, rate, &why)) return fail(why);
    return true;
}

} // namespace lumenis::ui
