#pragma once

#include "lumenis/ext/provider.h"

#include <functional>
#include <span>
#include <vector>

namespace lumenis::ext {

// Extension point for speaker diarization: who spoke when in a recording, so that a transcript's lines come with their
// speakers told apart (ROADMAP Phase 14; docs/spec/diarization.md). Built in is sherpa-onnx through our lumenis-diarize
// (media::SherpaDiarizer); another engine, such as a licensed one the user installs, is another provider without
// changing callers.

// How to tell the speakers apart.
struct DiarizationOptions {
    int speakers = 0;        // the number of speakers when it is known; 0: the engine decides by `threshold`
    double threshold = 0.5;  // the voiceprints' distance that makes two speakers (smaller: more speakers)
};

// A stretch of one speaker's speech, its times in seconds from the start of the samples. Speakers are numbered from 0
// in the engine's own order; the numbers only tell the speakers apart.
struct SpeakerSegment {
    double startSeconds = 0.0;
    double endSeconds = 0.0;
    int speaker = 0;
};

// Returns false to cancel.
using DiarizationProgress = std::function<bool(double fraction)>;

// A diarization engine (Category::Diarization). diarize() runs synchronously on mono float samples at the given rate,
// calls progress from time to time and stops early when it returns false (returning no segments). When the engine
// fails it throws std::runtime_error (or another std::exception) whose what() tells the user why.
class DiarizationProvider : public Provider {
public:
    virtual std::vector<SpeakerSegment> diarize(std::span<const float> samples, int sampleRate,
                                                const DiarizationOptions& options, const DiarizationProgress& progress) = 0;
};

} // namespace lumenis::ext
