# Third-party components

The application includes or links the following components. Their licences
are compatible with this project's GPL-3.0-or-later licence and allow
commercial distribution.

| Component | Version | Licence | Use |
|---|---|---|---|
| [Qt](https://www.qt.io) | 6.8 (6.4+ on Linux distributions) | LGPL-3.0, linked dynamically | GUI toolkit (Core, Gui, Widgets, Print Support, Network); QtGui's rendering hardware interface (QRhi) for the GPU path |
| [Inter](https://github.com/rsms/inter) | 4.1 | SIL Open Font License 1.1 (`src/ui/resources/fonts/Inter-LICENSE.txt`) | Interface font, embedded as a resource |
| [FFmpeg](https://ffmpeg.org) | 6.0 or later | LGPL-2.1-or-later (`packaging/licenses/FFmpeg-LGPL-2.1.txt`), linked dynamically | Reading and writing media (Phase 2) |
| [CLAP](https://github.com/free-audio/clap) | 1.2.9 | MIT (`packaging/licenses/clap-LICENSE.txt`); headers built in from `third_party/clap` | Hosting CLAP audio plug-ins (Phase 5.5b) |
| [OpenFX](https://github.com/AcademySoftwareFoundation/openfx) | 1.5.1 | BSD 3-Clause (`packaging/licenses/openfx-LICENSE.txt`); headers built in from `third_party/openfx` | Hosting OpenFX image effect plug-ins in place of AVX (Phase 6.11) |
| [OpenColorIO](https://opencolorio.org) | 2.1 or later, optional | BSD 3-Clause (`packaging/licenses/OpenColorIO-LICENSE.txt`), linked dynamically when the build finds it | Colour conversions for OFX plug-ins (Phase 6.11c3) |
| [miniaudio](https://miniaud.io) | 0.11.25 | Public domain (Unlicense) or MIT-0, at the user's choice (`packaging/licenses/miniaudio-LICENSE.txt`); built in from `third_party/miniaudio` | Sound output for playback (Phase 2.3) |
| [ThorVG](https://www.thorvg.org) | 1.1.4 | MIT, with RapidJSON (MIT), LodePNG (zlib) and jpgd (public domain) inside (`packaging/licenses/thorvg-LICENSE.txt`); built in from `third_party/thorvg` | Drawing Lottie animations for the Lottie effect (Phase 15.8) |

Qt's source is available from https://download.qt.io. Because Qt is linked
dynamically, users can replace the Qt libraries that ship with the
application with their own build. The GPU path (docs/spec/gpu.md) uses QRhi,
which before Qt 6.6 is QtGui's private part: a replacement Qt must then be the
same version.

Qt Shader Tools (its `qsb` baker, GPL-3.0 or Qt's commercial licence, with
glslang and SPIRV-Cross inside) is used only while building, to turn the GPU
path's shaders (`src/media/shaders/`, ours) into the forms each graphics
interface reads. Nothing of it is linked or shipped.

FFmpeg's source is available from https://ffmpeg.org. Development builds
use the platform's FFmpeg:
* the Linux distribution's packages;
* Homebrew on macOS;
* a GPL shared build from BtbN/FFmpeg-Builds on Windows (`scripts/get-ffmpeg.ps1`; it has the x264 and x265
  encoders, GPL-2.0-or-later; `-Variant lgpl` gets the LGPL build).

Some of these are built with GPL parts. That is compatible with this
project's GPL-3.0-or-later licence. Official releases will ship an LGPL-only
FFmpeg without the codecs awaiting legal review (docs/EXTENSIONS.md).

OpenColorIO is optional (`LUMENIS_OCIO`, `cmake/FindOpenColorIO.cmake`):
a build uses the platform's library when it finds one (Ubuntu's
`libopencolorio-dev`, Homebrew's `opencolorio`, vcpkg's `opencolorio`) and
installs its licence with the application. Its own dependencies (yaml-cpp,
pystring, expat, Imath, minizip-ng, all MIT, BSD or zlib licensed) come with
the platform's library. Its source is available from
https://github.com/AcademySoftwareFoundation/OpenColorIO.

ThorVG's sources are a subset of its 1.1.4 release kept unchanged in `third_party/thorvg` (its README lists what was
taken: the CPU renderer, the Lottie loader without its JavaScript expression engine, and the font, PNG, JPEG and raw
image loaders), with its build configuration as `config.h` and a CMake target of our own in place of its meson.build.

miniaudio is a single header kept unchanged in `third_party/miniaudio`
(SHA-256 `ac7af4de748b7e26b777f37e01cee313a308a7296a3eb080e2906b320cc55c89`).
It loads each platform's sound libraries (Core Audio, WASAPI, PulseAudio or
ALSA) at run time, so nothing needs installing to build or run.

CLAP's C headers are kept unchanged in `third_party/clap/include`, from the
1.2.9 tag of https://github.com/free-audio/clap. They are header-only: no
CLAP code is linked in, and plug-ins are loaded from the user's folders at
run time.

OpenFX's C headers are kept unchanged in `third_party/openfx/include`, from the
OFX_Release_1.5.1 tag of https://github.com/AcademySoftwareFoundation/openfx.
They are header-only: no OpenFX code is linked in, and plug-ins are loaded
from the user's folders at run time.

## Prior art for interchange

Cutthulhu's AAF and bin readers and writers (`src/interop`, ROADMAP Phase 3)
are written after the public specifications, with Mark Reid's
[pyaaf2](https://github.com/markreidvfx/pyaaf2) and
[pyavb](https://github.com/markreidvfx/pyavb), both MIT-licensed, as the
reference implementations. Where their design or tables are followed (the
built-in AAF model, `src/interop/aaf_model.inc`, is made from pyaaf2's, and
the bin reader `src/interop/avb.cpp` and writer `src/interop/avb_writer.cpp`
port pyavb's class layouts), the MIT
licence applies to that part (`packaging/licenses/pyaaf2-LICENSE.txt` and
`packaging/licenses/pyavb-LICENSE.txt`). Their test files are the
first interchange corpus. They are downloaded for testing
(`scripts/interop-corpus.py`) and not distributed.

The EDL and shot log readers and writers (`src/interop/edl.cpp`,
`src/interop/ale.cpp`, Phase 3.6a) follow the published CMX 3600 format and
the Editing Guide's Avid Log Specifications, with the behaviour of
OpenTimelineIO's [CMX 3600](https://github.com/OpenTimelineIO/otio-cmx3600-adapter)
and [ALE](https://github.com/OpenTimelineIO/otio-ale-adapter) adapters
(Apache-2.0, Copyright Contributors to the OpenTimelineIO project) as prior
art: how a transition's two lines relate, `M2` and `LOC` lines, and logs as
other programs write them. No code of theirs is copied. Their sample files
are downloaded for testing (`scripts/interop-corpus.py`) and not
distributed.

The OpenTimelineIO reader and writer (`src/interop/otio.cpp`, Phase 3.6b)
follow [OpenTimelineIO](https://github.com/AcademySoftwareFoundation/OpenTimelineIO)'s
published file format and schemas (Apache-2.0, Copyright Contributors to the
OpenTimelineIO project). No code of theirs is copied. Its sample files are
downloaded for testing (`scripts/interop-corpus.py`) and not distributed;
its Python package is used only by the checks (`scripts/otio-check.py`).

The FCP 7 XML reader and writer (`src/interop/fcp_xml.cpp`, Phase 3.6c)
follow Apple's published Final Cut Pro XML Interchange Format, with the
behaviour of OpenTimelineIO's [FCP 7 XML adapter](https://github.com/OpenTimelineIO/otio-fcp-adapter)
(Apache-2.0, Copyright Contributors to the OpenTimelineIO project) as prior
art: how Premiere Pro and Hiero write the format and how it maps to
OpenTimelineIO. No code of it is copied. Its sample files are downloaded for
testing (`scripts/interop-corpus.py`) and not distributed; the adapter itself
is used only by the checks.

## Tools run by the application

[bmx](https://github.com/bbc/bmx) (BSD-3-Clause, Copyright British Broadcasting
Corporation): its `bmxtranswrap` program rewraps our MXF OP1a as AS-11 and AS-02
(docs/spec/as11.md), and its `raw2bmx` wraps an IMF package's sound as track files
(docs/spec/imf.md). They are found on PATH, beside the application or through
`LUMENIS_BMXTRANSWRAP` and `LUMENIS_RAW2BMX`, and are not distributed yet; a package that ships it adds
bmx's licence text with it (`cmake/Packaging.cmake`).

[whisper.cpp](https://github.com/ggml-org/whisper.cpp) v1.9.6 (MIT, Copyright The ggml
authors; `packaging/licenses/whisper.cpp-LICENSE.txt`): its `whisper-cli` program turns
clips' speech into transcripts (docs/spec/transcripts.md). The release packages carry our
own build of it (`scripts/build-whisper.sh`, `scripts/build-whisper.ps1`: Metal on macOS,
Vulkan where the computer has it on Windows and Linux, the CPU otherwise) and the
`ggml-base.bin` Whisper model, OpenAI's weights converted by the whisper.cpp project
("Whisper's code and model weights are released under the MIT License", Copyright 2022
OpenAI; `packaging/licenses/whisper-models-LICENSE.txt`), kept as the `whisper-models-1`
pre-release of this repository (SHA-256
`60ed5bc3dd14eea856493d334349b405782ddcaf0028d4b5df4088345fba2efe`). The program is also
found on PATH, in the user's Whisper folder or through `LUMENIS_WHISPER`. Building it for
Windows and Linux uses the Vulkan SDK's shader compiler; nothing of it is shipped but
whisper.cpp's own code.

[sherpa-onnx](https://github.com/k2-fsa/sherpa-onnx) v2.0.3 (Apache-2.0, Copyright Xiaomi
Corporation and the k2-fsa authors) tells the speakers in a recording apart for the transcripts'
Speaker IDs (ROADMAP Phase 14; docs/spec/diarization.md). Our program `lumenis-diarize`
(`tools/diarize`) runs it through its C API. `scripts/build-diarization.sh` and
`scripts/build-diarization.ps1` build it with only its C API and speaker diarization, and the
folder they fill carries every licence below in `licenses/`, which `cmake/Diarization.cmake`
installs with the program. Built in:

- [ONNX Runtime](https://github.com/microsoft/onnxruntime) 1.28.0 (MIT, Copyright Microsoft
  Corporation), Microsoft's own build from its NuGet package `Microsoft.ML.OnnxRuntime` (SHA-256
  `769d1d3ea8ab6cd69f737c9dd4d4462aa4ad0ccfa106eaf506efc40d7bead5db`), with its
  ThirdPartyNotices.txt.
- sherpa-onnx's dependencies, at the versions its v2.0.3 pins: kaldi-native-fbank, kaldi-native-io,
  kaldifst, kaldi-decoder, kaldi-hmm-gmm, OpenFst and simple-sentencepiece (Apache-2.0), kissfft
  (BSD-3-Clause), utf8proc and nlohmann/json (MIT) and hclust-cpp (fastcluster, BSD-2-Clause).
- The models, from sherpa-onnx's model releases: pyannote's segmentation-3.0 converted to ONNX (MIT,
  Copyright 2022 CNRS; SHA-256 of the archive
  `24615ee884c897d9d2ba09bb4d30da6bb1b15e685065962db5b02e76e4996488`) and 3D-Speaker's CAM++
  voiceprint model for English and Chinese, `speech_campplus_sv_zh_en_16k-common_advanced` (the
  3D-Speaker project is Apache-2.0, Copyright Alibaba; SHA-256
  `53cab20ba8f2eb2f6e2d89ecc18e88ef3222169b61b4419cbc13666744a4574b`). The model's own page on
  ModelScope gives Apache-2.0 too (the owner, 2026-12-07); `licenses/` carries the Apache-2.0 text for it.

It is not in the release packages yet: the release workflow takes it up once the workflow
"Speaker diarization engine" (`.github/workflows/diarization.yml`) passes on every platform.

[asdcplib](https://github.com/cinecert/asdcplib) (BSD-3-Clause, Copyright John
Hurst and CineCert): its `asdcp-wrap` program wraps our JPEG 2000 frames and WAVE
sound as the SMPTE MXF track files of a DCP (docs/spec/dcp.md). It is found on
PATH, beside the application or through `LUMENIS_ASDCP_WRAP`, and is not
distributed yet; a package that ships it adds asdcplib's licence text with it.

## Development tools

[actionlint](https://github.com/rhysd/actionlint) (MIT, Copyright rhysd)
checks the CI workflows (`scripts/check-workflows.py`, which downloads its
pinned release). It is used only by the checks and not distributed.

When a component is added, also add it to this table and install its licence
text (see `cmake/Packaging.cmake`).
