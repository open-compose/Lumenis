# Speaker diarization (Phase 14)

Who spoke when in a clip's sound, so that a transcript's lines come with their speakers already told apart:
"Speaker 1", "Speaker 2" ... until named (Editing Guide p.444-445, docs/spec/transcripts.md). whisper.cpp writes down
the words only; this is a second engine beside it. The plan and its steps are in ROADMAP Phase 14.

## The engine (14.1)

[sherpa-onnx](https://github.com/k2-fsa/sherpa-onnx) v2.0.3 (Apache-2.0), on the processor, with no account, key or
network. Its diarization has three stages:

1. **Segmentation**: pyannote's segmentation-3.0 model, converted to ONNX, finds speech and speaker changes in sliding
   windows of the recording.
2. **Voiceprints**: a speaker embedding model gives each stretch of speech a vector that is close for one voice and far
   apart for different ones: 3D-Speaker's CAM++ model trained on English and Chinese
   (`speech_campplus_sv_zh_en_16k-common_advanced`).
3. **Clustering**: the vectors grouped into speakers, to a number given (`--speakers`) or, when the number is not
   known, by a distance threshold (`--threshold`; smaller finds more speakers).

Not Picovoice Falcon: a closed engine and model needing each user's AccessKey, checked online (ROADMAP Phase 14).

### lumenis-diarize

Our program on sherpa-onnx's C API (`tools/diarize/diarize.c`), run by the editor as a separate process, as
whisper-cli is, so a failure in the engine never takes the editor down:

    lumenis-diarize --segmentation <model.onnx> --embedding <model.onnx> [--speakers <n>] [--threshold <t>]
                    [--threads <n>] [--min-on <seconds>] [--min-off <seconds>] <recording.wav>

- The recording is a mono 16-bit WAVE file at 16 kHz, the models' rate; the editor makes it from the clip's sound.
- Standard output: one JSON object, the segments in order of their start, times in seconds, speakers from 0:
  `{"speakers": 2, "segments": [{"start": 0.031, "end": 4.218, "speaker": 0}, ...]}`.
- Standard error: `progress <done> <total>` lines while it works (for the Background Queue), and a line saying why
  when it fails.
- Exit status 0 on success, 1 when the models or the recording cannot be read, 2 for a wrong command line.
- Defaults (ours, to be tuned in 14.4): threshold 0.5, segments shorter than 0.3 s dropped, gaps shorter than 0.5 s
  merged, two threads.

### Building and packaging

`scripts/build-diarization.sh` (macOS, Linux) and `scripts/build-diarization.ps1` (Windows) fill one folder:

- ONNX Runtime 1.28.0, Microsoft's own build, from its NuGet package `Microsoft.ML.OnnxRuntime` (the libraries for each
  platform, the headers, LICENSE and ThirdPartyNotices.txt in one file), checked against its SHA-256. sherpa-onnx's
  own build would download a third party's rebuild; it is pointed at Microsoft's instead
  (`SHERPA_ONNX_USE_PRE_INSTALLED_ONNXRUNTIME_IF_AVAILABLE` with `SHERPA_ONNXRUNTIME_INCLUDE_DIR`/`_LIB_DIR`).
- sherpa-onnx v2.0.3 as shared libraries with only its C API and speaker diarization: no text-to-speech, PortAudio,
  WebSocket, Python, JNI or demo programs. Its build fetches its dependencies at the versions and SHA-256s its cmake/
  files pin. `LUMENIS_SHERPA_CMAKE_ARGS` adds configuration arguments: where GitHub's source archives cannot be reached
  (a sandbox), `-DFETCHCONTENT_SOURCE_DIR_<NAME>=<folder>` for each, from git clones at the same tags.
- `lumenis-diarize`, the libraries, `pyannote-segmentation-3.0.onnx` (6 MB) and `3dspeaker-campplus-zh-en.onnx`
  (28 MB), the models from sherpa-onnx's model releases checked against their SHA-256s
  (`LUMENIS_DIARIZATION_MODELS` names a folder of copies), and every licence in `licenses/`.
- At the end the program runs on two seconds of silence: both models load and nobody is found speaking.

`cmake/Diarization.cmake` installs the folder that `LUMENIS_DIARIZATION_BUNDLE` names: `bin/diarization/` on
Windows; on macOS the program in `Contents/MacOS`, its libraries in `Contents/Frameworks` (the program's rpath
`@loader_path/../Frameworks`) and the models and licences in `Contents/Resources/diarization`; on Linux everything
in `libexec/<name>/diarization/`, the libraries found through `$ORIGIN`.

## Speakers in transcripts (14.2)

- **The engine.** `ext::DiarizationProvider` (lumenis/ext/diarization.h) is the extension point; built in is
  `media::SherpaDiarizer` (lumenis/media/diarization.h), registered with the other providers. It runs lumenis-diarize
  found as whisper-cli is: `LUMENIS_DIARIZE` (its folder holding the models too), the user's application data
  "Diarization" folder, then where the packages put it (`media::bundledDiarizationFolders()`); the models are the first
  folder of those holding both. `probe()` says what is missing and where it goes. The sound goes to it as the 16 kHz WAV
  file whisper-cli gets (`speech_audio.h`, shared with transcription.cpp); its progress lines are the job's progress.
- **When.** `media::transcribeClip()` takes a `SpeakerIdentification` (the engine and its options): after the words,
  the same sound goes to the diarization engine. Transcription is the first four fifths of the job's progress,
  diarization the rest; cancelling during either gives no transcript. `MainWindow::diarizer()` is the best usable
  provider (`setDiarizer` for tests), passed to every transcription job on the Background Queue.
- **The merge (ours; `model::linesBySpeaker`).** Each word takes the speaker whose segments cover most of it. A word no
  segment touches takes the nearest segment's speaker within a second, else the speaker of the word before (the first
  words, of the first word placed). A line ends where the speaker changes, and at pauses and long sentences as
  `model::transcriptLines` ends them; whisper.cpp's own turns are not used then. Speaker IDs are numbered 1, 2, ... in
  the order the speakers first speak, the engine's own numbers being only labels.
- **Failures.** When only the diarization engine fails, the transcript is made with whisper.cpp's turns (as without
  the engine) and the reason is told once a session through `reportFailure`, then only in the Console.
- **Settings (14.3; ours, the guide not saying how its speakers are found).** The Transcript setting's Identify
  Speakers (on: the engine is used when it is installed), Number of Speakers (Automatic, 2-10: `--speakers`) and
  Speaker Separation (Automatic) (10-90, the engine's distance threshold in hundredths, 50 by default: smaller finds
  more speakers). They go to every transcription job (`speakerOptions` in main_window_transcripts.cpp).

## Identify Speakers Again (14.3)

Ours: the Transcript Tool's Fast menu offers Identify Speakers Again... for the transcripts shown
(`TranscriptTool::identifySpeakersRequested`). It asks for the number of speakers (Automatic or 2-10, the Transcript
setting's choice offered first) and queues a Background Queue job for each clip (`MainWindow::identifySpeakersAgain`),
locking the transcript's entry as transcription does. The job runs the engine on the clip's sound
(`media::clipSpeakers`) and gives the transcript's speakers again (`model::reidentifySpeakers`), keeping what the user
did:

- A line whose speaker the user set (Identify Speaker, Correct Speaker ID: `TranscriptLine::speakerSet`, saved as
  "speakerSet" with the line) and every line of a named speaker keep their speaker.
- The other lines' words take the speakers the engine finds, each line splitting where its speaker changes.
- An engine speaker heard over kept lines is the kept speaker it shares most of that time with (at least 0.3 s, and
  more than half of it), so a named voice keeps its name on lines it was not given before. The others take new Speaker
  IDs after the kept and named ones, in the order they first speak; asking again with the same result changes nothing.
- The words, their times and the original transcript (Revert) are not changed. The transcript is read when the job
  ends, so edits made meanwhile are kept.

Without an engine it says why (`MainWindow::diarizationUnavailable`).

Tests: `tst_diarization`: the merge (overlaps, words between segments, the numbering, pauses, no segments near), the
program's output read, a clip transcribed through stand-in engines (the speakers, the progress in two parts, a failing
diarization engine keeping the transcript, cancelling), and `SherpaDiarizer` running a stand-in lumenis-diarize (its
arguments, its progress, its failure's reason, what is missing), Identify Speakers Again in the model (named and set
lines kept, the matching, the numbering, asking again, the flag saved); `tst_transcripts_ui identifiesSpeakers`: the
settings reaching the engine, Identify Speakers off, Identify Speakers Again keeping a named speaker and a set line, the
Fast menu's item, no engine.

### Checking it

`scripts/check-diarization.py` makes a conversation with the operating system's synthesiser (`say` on macOS, SAPI on
Windows, espeak-ng on Linux): a man's voice, a woman's, then the man's again, with pauses. With two speakers asked for,
the first and last turns must come out as one speaker and the middle one as the other. The workflow "Speaker
diarization engine" (`.github/workflows/diarization.yml`) builds the folder and runs the check on every platform when
these files change. The release workflow takes the folder up once that passes everywhere.

The CAM++ model's own page on ModelScope
(`https://www.modelscope.cn/models/iic/speech_campplus_sv_zh_en_16k-common_advanced`) gives Apache-2.0, as the
3D-Speaker project that made it is (the owner read it, 2026-12-07; ModelScope could not be reached from the session
that built this).

## Accuracy (14.4)

`scripts/diarization-corpus.py` measures the engine's diarization error rate (DER) on conversations made from
LibriSpeech's test-clean (CC BY 4.0): six utterances from each of eight readers, 48 FLAC files (6 MB) fetched from a
Hugging Face copy of test-clean that keeps one file per utterance (`JinchuanTian/librispeech-test-clean-plain-tts`, at
a fixed revision), each checked by its SHA-256, into `~/.cache/cutthulhu/diarization-corpus` (or
`LUMENIS_DIARIZATION_CORPUS`), never into the repository. Reading them takes the Python package soundfile.
(`hf-internal-testing/librispeech_asr_dummy`, tried first, has only one reader with more than one utterance.)
`--files <folder>` runs it on any `<reader>/.../<name>.flac` files instead.

The script makes six conversations, two each of two, three and four readers, the same every run: ten turns of one or
two utterances each, a speaker never following themself, with pauses of a quarter to a whole second. Each utterance's
speech, found by its loudness, is a reference turn. lumenis-diarize runs on each conversation twice, with the number of
speakers given and with it counted, as the Transcript setting's Number of Speakers allows. The rate is NIST's: missed
speech, false alarms and speech given the wrong speaker over the reference speech, each found speaker mapped one to one
to the reference speaker it overlaps most (the Hungarian method), a quarter second either side of each reference
boundary not scored, over all six conversations together. The readers never overlap, so the rate says nothing about
crosstalk; read speech is also cleaner than interviews. It is a check that a change of engine, model or setting does not
make things worse, not a measure of how editors' recordings will fare.

The first runs on the hosted runners (2026-12-07) gave the same figures on Linux and macOS: 6.2% with the number of
speakers given and 6.6% with it counted, of 570 seconds of reference speech. Nearly all of it is missed speech (32
seconds, most likely the pauses inside utterances, which the engine leaves out and the reference counts as speech); speech given the
wrong speaker was 3.3 and 5.7 seconds, and once in six conversations a reader was counted as two. It fails when either
rate is over its limit (`MAX_DER_GIVEN` 9%, `MAX_DER_COUNTED` 10%), about half as much again. The workflow "Speaker diarization engine" runs it on every platform after the voices check and uploads the
figures (`diarization-corpus-<platform>`); ctest `diarization_corpus` runs it where the build names the engine
(`LUMENIS_DIARIZATION_BUNDLE`) and is skipped where the corpus cannot be fetched or read.
