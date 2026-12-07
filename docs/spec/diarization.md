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

### Checking it

`scripts/check-diarization.py` makes a conversation with the operating system's synthesiser (`say` on macOS, SAPI on
Windows, espeak-ng on Linux): a man's voice, a woman's, then the man's again, with pauses. With two speakers asked for,
the first and last turns must come out as one speaker and the middle one as the other. The workflow "Speaker
diarization engine" (`.github/workflows/diarization.yml`) builds the folder and runs the check on every platform when
these files change. The release workflow takes the folder up once that passes everywhere.

Open before the packages carry it: the CAM++ model's own page on ModelScope
(`https://www.modelscope.cn/models/iic/speech_campplus_sv_zh_en_16k-common_advanced`) is to be read for its licence;
the 3D-Speaker project that made it is Apache-2.0, and ModelScope could not be reached from the session that built
this.
