#pragma once

// Sound for the speech engines (transcription.cpp's whisper-cli, diarization.cpp's lumenis-diarize): both read a mono
// 16-bit WAVE file at 16 kHz. Private to lumenis_media.

#include <QString>

#include <span>
#include <vector>

namespace lumenis::media::detail {

constexpr int kSpeechRate = 16000; // whisper.cpp's and the diarization models' rate

// Linear interpolation to `to` samples a second (speech needs nothing better).
std::vector<float> resampledSpeech(std::span<const float> in, int from, int to);
// A 16-bit PCM mono WAV file; false when it cannot be written.
bool writeSpeechWav(const QString& path, const std::vector<float>& samples, int rate);

} // namespace lumenis::media::detail
