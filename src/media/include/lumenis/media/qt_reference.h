#pragma once

#include "lumenis/core/rational.h"

#include <QList>
#include <QString>

#include <cstdint>

// QuickTime Reference movies (Editing Guide p.880, the Export setting's Export As, p.1173; ROADMAP 16.3c): "A QuickTime
// reference movie contains composition information but no movie data. Instead, the movie contains pointers to the
// original media in ... the Avid MediaFiles directory ... the file is much smaller than a QuickTime movie, usually only a
// few kilobytes per file".
//
// writeReferenceMovie() writes a MOV whose tracks have no media of their own: each track's sample table lists the frames
// (or sound samples) of the files its spans name, at their byte offsets in those files (read from FFmpeg's demuxer,
// which gives each packet's place), and each file is a data reference: a Macintosh alias record with the file's absolute
// path and its place relative to the movie (the levels up from the movie's folder and down to the file), as QuickTime
// writes them and FFmpeg's MOV demuxer reads them (it follows them with enable_drefs; openInput() asks it to). Filler is
// an empty edit. Only what QuickTime can point at goes in: intra-frame pictures (Avid DNx, ProRes, Motion JPEG, PNG) and
// uncompressed PCM sound; anything else is refused, with the reason.
namespace lumenis::media {

// A run of a track: `frames` frames of the movie (at its rate) from `file`'s stream `stream`, starting at the file's
// frame `start` (a picture track) or, for a sound track, at the time of `start` frames of the movie's rate into the file
// (its sample rate is the file's). An empty file is nothing: filler.
struct ReferenceSpan {
    QString file;
    int stream = -1;
    std::int64_t start = 0;
    std::int64_t frames = 0;
};

// One track of the movie: a picture or a sound track, its spans one after another from the start.
struct ReferenceTrack {
    bool sound = false;
    QList<ReferenceSpan> spans;
};

// Writes the reference movie at `rate` (frames a second). False, with `error` saying why and no file left, when a file
// cannot be read, a stream is not one QuickTime can point at, or the movie cannot be written.
bool writeReferenceMovie(const QString& path, const QList<ReferenceTrack>& tracks, const Rational& rate, QString* error = nullptr);

} // namespace lumenis::media
