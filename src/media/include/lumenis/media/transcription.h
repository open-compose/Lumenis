#pragma once

#include "lumenis/ext/diarization.h"
#include "lumenis/ext/transcription.h"
#include "lumenis/model/bin.h"
#include "lumenis/model/transcript.h"

#include <QByteArray>
#include <QList>
#include <QString>

#include <optional>

// Speech to text for transcripts (Editing Guide ch.14; docs/spec/transcripts.md, 8.2a).
//
// The engine is an ext::TranscriptionProvider. Built in is WhisperProvider: whisper.cpp's command-line program
// `whisper-cli` (MIT), found through LUMENIS_WHISPER, in the user's application data "Whisper" folder, where the package
// put it (bundledWhisperFolders(); the release builds carry our own build, with the GPU backends, and ggml-base.bin)
// or on the PATH (and Homebrew's folders on macOS), with a ggml model file (LUMENIS_WHISPER_MODEL, else the Transcript
// setting's Transcription Model, else the largest "ggml-*.bin" in those folders). "PhraseFind AI
// does not require an Internet connection. All processing is done on your local system" (p.436): so does whisper.cpp.
// transcribeClip() reads a clip's sound and makes its model::Transcript through any provider.
namespace lumenis::media {

// The user's application data "Whisper" folder, where whisper-cli and its model can be put; it need not exist.
QString whisperFolder();
// The folders a package puts whisper-cli and ggml-base.bin in, beside the application (cmake/Whisper.cmake); they need
// not exist.
QStringList bundledWhisperFolders();
// whisper-cli and the model transcription uses, or empty paths when not found.
QString whisperExecutable();
QString whisperModel();
// Every "ggml-*.bin" model in the user's Whisper folder and the bundled folders, best first: the largest model
// (tiny < base < small < medium < large), full precision before quantised, turbo after its plain version, the newer
// large version; a name in the user's folder hides the same name bundled.
QStringList whisperModels();
// The Transcript setting's Transcription Model: a model's file name, used while it is found; empty ("Largest Found"):
// whisperModels()'s first.
void setWhisperModelChoice(const QString& fileName);

// whisper-cli's JSON output (-oj, one word per segment with -ml 1 -sow) as words; a segment with "speaker_turn_next"
// (its -tdrz option) ends a speaker's turn. Times are its "offsets" in milliseconds. Empty for anything else.
QList<model::EngineWord> parseWhisperJson(const QByteArray& json, QString* language = nullptr);

class WhisperProvider : public ext::TranscriptionProvider {
public:
    ext::ProviderInfo info() const override;
    // Unavailable without whisper-cli or its model, with the reason.
    ext::Availability probe() const override;
    // Runs whisper-cli on the samples (written as a 16 kHz WAV file) and waits for it; progress is asked between its
    // output lines. Speaker turns come back in TranscribedWord::speakerTurnAfter when the model is a tinydiarize one
    // ("tdrz" in its file name). Throws std::runtime_error with the reason (whisper-cli's last line) when it fails; an
    // empty transcript when progress cancels it.
    ext::Transcript transcribe(std::span<const float> samples, int sampleRate, const ext::TranscriptionOptions& options,
                               const ext::TranscriptionProgress& progress) override;
};

// Telling the speakers apart while transcribing (Phase 14, docs/spec/diarization.md): the engine (none: the
// transcription engine's own speaker turns, model::transcriptLines) and how it is asked.
struct SpeakerIdentification {
    ext::DiarizationProvider* engine = nullptr;
    ext::DiarizationOptions options;
};

// A master clip's transcript: its first audio track, as mono samples at the media's rate, through `provider`, its
// speakers told apart by `speakers.engine` when there is one (its words take the speakers it finds,
// model::linesBySpeaker). The transcript's mob is the clip's MobID. Nothing, with the reason, when the clip
// has no sound, the transcription engine fails or progress cancels it. When only the diarization engine fails, the
// transcript is made with the transcription engine's turns and `speakersError` says why.
std::optional<model::Transcript> transcribeClip(const model::BinItem& clip, ext::TranscriptionProvider& provider,
                                                const ext::TranscriptionOptions& options,
                                                const ext::TranscriptionProgress& progress = {}, QString* error = nullptr,
                                                const SpeakerIdentification& speakers = {}, QString* speakersError = nullptr);

// Identify Speakers Again (Phase 14.3, docs/spec/diarization.md): who spoke when in a master clip's sound (as
// transcribeClip() reads it) through `engine`, for model::reidentifySpeakers. Nothing, with the reason, when the clip
// has no sound, the engine fails or progress cancels it.
std::optional<QList<model::SpeakerSpan>> clipSpeakers(const model::BinItem& clip, ext::DiarizationProvider& engine,
                                                      const ext::DiarizationOptions& options,
                                                      const ext::DiarizationProgress& progress = {}, QString* error = nullptr);

} // namespace lumenis::media
