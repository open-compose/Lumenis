#pragma once

#include "lumenis/ext/diarization.h"

#include <QByteArray>
#include <QString>
#include <QStringList>

#include <vector>

// Who spoke when, for the transcripts' Speaker IDs (ROADMAP Phase 14; docs/spec/diarization.md).
//
// The engine is an ext::DiarizationProvider. Built in is SherpaDiarizer: our program lumenis-diarize (tools/diarize) on
// sherpa-onnx, with pyannote's segmentation model and 3D-Speaker's CAM++ voiceprint model, run as a separate process
// as whisper-cli is. The release packages carry all three (cmake/Diarization.cmake); LUMENIS_DIARIZE names another
// lumenis-diarize, and the user's application data "Diarization" folder can hold the program and models instead.
// Everything runs on this computer.
namespace lumenis::media {

// The user's application data "Diarization" folder, where lumenis-diarize and its models can be put; it need not exist.
QString diarizationFolder();
// The folders a package puts lumenis-diarize and its models in, beside the application (cmake/Diarization.cmake); they
// need not exist.
QStringList bundledDiarizationFolders();
// lumenis-diarize, and the folder holding both its models, or empty when not found.
QString diarizationExecutable();
QString diarizationModels();

// The model files lumenis-diarize is given (in diarizationModels()).
inline constexpr const char* kSegmentationModel = "pyannote-segmentation-3.0.onnx";
inline constexpr const char* kEmbeddingModel = "3dspeaker-campplus-zh-en.onnx";

// lumenis-diarize's standard output ({"speakers": n, "segments": [{"start", "end", "speaker"}, ...]}) as segments;
// nothing for anything else.
std::vector<ext::SpeakerSegment> parseDiarizationJson(const QByteArray& json);

class SherpaDiarizer : public ext::DiarizationProvider {
public:
    ext::ProviderInfo info() const override;
    // Unavailable without lumenis-diarize or its models, with the reason.
    ext::Availability probe() const override;
    // Runs lumenis-diarize on the samples (written as a 16 kHz WAV file) and waits for it; progress is asked between its
    // progress lines. Throws std::runtime_error with the reason (its last line) when it fails; no segments when
    // progress cancels it.
    std::vector<ext::SpeakerSegment> diarize(std::span<const float> samples, int sampleRate,
                                             const ext::DiarizationOptions& options,
                                             const ext::DiarizationProgress& progress) override;
};

} // namespace lumenis::media
