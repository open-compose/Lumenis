#!/usr/bin/env bash
# Builds the speaker diarization engine for the release packages (ROADMAP Phase 14; docs/spec/diarization.md,
# cmake/Diarization.cmake): sherpa-onnx's libraries, our lumenis-diarize on its C API (tools/diarize), ONNX Runtime and
# the two models, all in one folder, which -DLUMENIS_DIARIZATION_BUNDLE=<folder> installs.
#
#   scripts/build-diarization.sh <folder>
#
# macOS and Linux; Windows has its own script, scripts/build-diarization.ps1.
#
# - ONNX Runtime is Microsoft's own build, from its NuGet package (Microsoft.ML.OnnxRuntime: the libraries for each
#   platform, the headers, LICENSE and ThirdPartyNotices.txt), checked against its SHA-256. sherpa-onnx's build would
#   otherwise download a third party's rebuild.
# - sherpa-onnx at a pinned tag, with only its C API and speaker diarization: no text-to-speech, PortAudio, WebSocket,
#   Python or demo programs. Its build downloads its own dependencies at the versions and SHA-256s its cmake/ files pin.
#   LUMENIS_SHERPA_CMAKE_ARGS adds arguments to its configuration (a build without GitHub's source archives passes
#   -DFETCHCONTENT_SOURCE_DIR_<NAME>=<folder> for each, from git clones at the same versions).
# - The models: pyannote's segmentation-3.0 as sherpa-onnx converts it (MIT) and 3D-Speaker's CAM++ voiceprint model
#   for English and Chinese (the 3D-Speaker project, Apache-2.0), from sherpa-onnx's model releases, each checked
#   against its SHA-256. LUMENIS_DIARIZATION_MODELS names a folder holding copies of the two downloads to use instead.
# - The licences of all of these go into <folder>/licenses.
set -euo pipefail

out="${1:?usage: build-diarization.sh <folder>}"

sherpa_version=v2.0.3
ort_version=1.28.0
ort_sha256=769d1d3ea8ab6cd69f737c9dd4d4462aa4ad0ccfa106eaf506efc40d7bead5db
segmentation_file=sherpa-onnx-pyannote-segmentation-3-0.tar.bz2
segmentation_url=https://github.com/k2-fsa/sherpa-onnx/releases/download/speaker-segmentation-models/$segmentation_file
segmentation_sha256=24615ee884c897d9d2ba09bb4d30da6bb1b15e685065962db5b02e76e4996488
embedding_file=3dspeaker_speech_campplus_sv_zh_en_16k-common_advanced.onnx
embedding_url=https://github.com/k2-fsa/sherpa-onnx/releases/download/speaker-recongition-models/$embedding_file
embedding_sha256=53cab20ba8f2eb2f6e2d89ecc18e88ef3222169b61b4419cbc13666744a4574b

here="$(cd "$(dirname "$0")/.." && pwd)"
work="$(mktemp -d)"
trap 'rm -rf "$work"' EXIT
mkdir -p "$out/licenses"
out="$(cd "$out" && pwd)"

sha256() { if command -v sha256sum >/dev/null; then sha256sum "$1"; else shasum -a 256 "$1"; fi | cut -d' ' -f1; }
# fetch <url> <file> <sha256>: downloads (or copies from LUMENIS_DIARIZATION_MODELS) and checks.
fetch() {
    local name; name="$(basename "$2")"
    if [ -n "${LUMENIS_DIARIZATION_MODELS:-}" ] && [ -f "$LUMENIS_DIARIZATION_MODELS/$name" ]; then
        cp "$LUMENIS_DIARIZATION_MODELS/$name" "$2"
    else
        curl -fsSL --retry 4 -o "$2" "$1"
    fi
    if [ "$(sha256 "$2")" != "$3" ]; then
        echo "build-diarization: $name does not match its SHA-256" >&2
        exit 1
    fi
}

case "$(uname -s)" in
Darwin)
    rid=osx-arm64; ort_lib=libonnxruntime.dylib; deployment=(-DCMAKE_OSX_DEPLOYMENT_TARGET=12.0)
    # Microsoft's package has no CoreML header, which sherpa-onnx includes on macOS for its CoreML provider; only the
    # processor is used here, so that provider is left out (sherpa-onnx's own switch).
    sherpa_flags=(-DCMAKE_CXX_FLAGS=-DSHERPA_ONNX_DISABLE_COREML)
    ;;
Linux) rid=linux-x64; ort_lib=libonnxruntime.so; deployment=(); sherpa_flags=() ;;
*) echo "build-diarization.sh is for macOS and Linux; Windows uses scripts/build-diarization.ps1" >&2; exit 1 ;;
esac

# ONNX Runtime from Microsoft's NuGet package.
ort_package="$work/onnxruntime.nupkg"
if [ -n "${LUMENIS_ONNXRUNTIME_NUPKG:-}" ]; then
    cp "$LUMENIS_ONNXRUNTIME_NUPKG" "$ort_package"
else
    curl -fsSL --retry 4 -o "$ort_package" \
        "https://api.nuget.org/v3-flatcontainer/microsoft.ml.onnxruntime/$ort_version/microsoft.ml.onnxruntime.$ort_version.nupkg"
fi
if [ "$(sha256 "$ort_package")" != "$ort_sha256" ]; then
    echo "build-diarization: the ONNX Runtime package does not match its SHA-256" >&2
    exit 1
fi
mkdir -p "$work/ort"
(cd "$work/ort" && unzip -q "$ort_package" "build/native/include/*" "runtimes/$rid/native/*" LICENSE ThirdPartyNotices.txt)
ort_include="$work/ort/build/native/include"
ort_libdir="$work/ort/runtimes/$rid/native"
if [ "$(uname -s)" = Darwin ]; then
    # The library names itself @rpath/...: found beside the programs through their @loader_path rpath.
    install_name_tool -id "@rpath/$ort_lib" "$ort_libdir/$ort_lib"
    # Changing it breaks Microsoft's signature, and Apple silicon runs no unsigned code: signed again, ad hoc, as the
    # application's packages are.
    codesign --force --sign - "$ort_libdir/$ort_lib"
else
    # The package's libonnxruntime.so names itself libonnxruntime.so.1 (its SONAME), which is what sherpa-onnx's
    # library then asks the loader for.
    ln -sf "$ort_lib" "$ort_libdir/libonnxruntime.so.1"
fi

# sherpa-onnx with only the C API and speaker diarization.
git clone --quiet --depth 1 --branch "$sherpa_version" https://github.com/k2-fsa/sherpa-onnx "$work/sherpa"
rpath='$ORIGIN'
[ "$(uname -s)" = Darwin ] && rpath='@loader_path'
# shellcheck disable=SC2086 # LUMENIS_SHERPA_CMAKE_ARGS is a list of arguments
SHERPA_ONNXRUNTIME_INCLUDE_DIR="$ort_include" SHERPA_ONNXRUNTIME_LIB_DIR="$ort_libdir" \
cmake -S "$work/sherpa" -B "$work/sherpa-build" -G Ninja -DCMAKE_BUILD_TYPE=Release "${deployment[@]}" "${sherpa_flags[@]}" \
    -DCMAKE_INSTALL_PREFIX="$work/sherpa-install" -DBUILD_SHARED_LIBS=ON \
    -DCMAKE_BUILD_WITH_INSTALL_RPATH=ON "-DCMAKE_INSTALL_RPATH=$rpath" -DCMAKE_MACOSX_RPATH=ON \
    -DSHERPA_ONNX_USE_PRE_INSTALLED_ONNXRUNTIME_IF_AVAILABLE=ON \
    -DSHERPA_ONNX_ENABLE_C_API=ON -DSHERPA_ONNX_ENABLE_SPEAKER_DIARIZATION=ON \
    -DSHERPA_ONNX_ENABLE_TTS=OFF -DSHERPA_ONNX_ENABLE_PORTAUDIO=OFF -DSHERPA_ONNX_ENABLE_WEBSOCKET=OFF \
    -DSHERPA_ONNX_ENABLE_PYTHON=OFF -DSHERPA_ONNX_ENABLE_JNI=OFF -DSHERPA_ONNX_ENABLE_BINARY=OFF \
    -DSHERPA_ONNX_ENABLE_TESTS=OFF -DSHERPA_ONNX_ENABLE_CHECK=OFF -DSHERPA_ONNX_ENABLE_GPU=OFF \
    ${LUMENIS_SHERPA_CMAKE_ARGS:-} >/dev/null
cmake --build "$work/sherpa-build"
cmake --install "$work/sherpa-build" >/dev/null

# Our program on its C API.
cmake -S "$here/tools/diarize" -B "$work/diarize-build" -G Ninja -DCMAKE_BUILD_TYPE=Release "${deployment[@]}" \
    -DSHERPA_ONNX_DIR="$work/sherpa-install" -DONNXRUNTIME_LIB_DIR="$ort_libdir" >/dev/null
cmake --build "$work/diarize-build"

# The folder: the program, the libraries it loads from beside it, the models and the licences.
cp "$work/diarize-build/lumenis-diarize" "$out/"
# (Only the C API's library: the C++ wrapper's is not used.)
find "$work/sherpa-install/lib" -maxdepth 1 -name 'libsherpa-onnx-c-api*' \( -name '*.so*' -o -name '*.dylib' \) \
    -exec cp -P {} "$out/" \;
cp -P "$ort_libdir"/libonnxruntime* "$out/"
cp "$work/ort/LICENSE" "$out/licenses/onnxruntime-LICENSE.txt"
cp "$work/ort/ThirdPartyNotices.txt" "$out/licenses/onnxruntime-ThirdPartyNotices.txt"
cp "$work/sherpa/LICENSE" "$out/licenses/sherpa-onnx-LICENSE.txt"
# sherpa-onnx's dependencies, as its build fetched them (or as LUMENIS_SHERPA_CMAKE_ARGS named them).
for dep in kaldi_native_fbank kaldi_native_io kissfft openfst utf8proc kaldifst kaldi_decoder kaldi_hmm_gmm \
           simple-sentencepiece json hclust_cpp; do
    upper="$(echo "$dep" | tr 'a-z' 'A-Z')"
    src="$(sed -n "s|^FETCHCONTENT_SOURCE_DIR_${upper}:[A-Z]*=||p" "$work/sherpa-build/CMakeCache.txt")"
    [ -n "$src" ] || src="$work/sherpa-build/_deps/${dep}-src"
    licence="$(find "$src" -maxdepth 1 \( -iname 'LICENSE*' -o -iname 'COPYING*' \) -type f | head -n 1)"
    if [ -z "$licence" ]; then
        echo "build-diarization: no licence found for $dep in $src" >&2
        exit 1
    fi
    cp "$licence" "$out/licenses/$dep-$(basename "$licence")"
    # A licence file that points to a LICENSES folder of texts (kissfft's COPYING: "BSD-3-Clause OR Unlicense").
    if [ -d "$src/LICENSES" ]; then
        for text in "$src"/LICENSES/*; do cp "$text" "$out/licenses/$dep-$(basename "$text")"; done
    fi
done

fetch "$segmentation_url" "$work/$segmentation_file" "$segmentation_sha256"
tar -xjf "$work/$segmentation_file" -C "$work"
cp "$work/sherpa-onnx-pyannote-segmentation-3-0/model.onnx" "$out/pyannote-segmentation-3.0.onnx"
cp "$work/sherpa-onnx-pyannote-segmentation-3-0/LICENSE" "$out/licenses/pyannote-segmentation-3.0-LICENSE.txt"
fetch "$embedding_url" "$work/$embedding_file" "$embedding_sha256"
cp "$work/$embedding_file" "$out/3dspeaker-campplus-zh-en.onnx"
# The model is Apache-2.0 (its page on ModelScope; THIRD-PARTY-NOTICES.md): the licence's text, which sherpa-onnx's is.
cp "$work/sherpa/LICENSE" "$out/licenses/3dspeaker-campplus-zh-en-LICENSE.txt"

# It runs where it is: on two seconds of silence it loads both models and finds nobody speaking.
python3 - "$work/silence.wav" <<'EOF'
import sys, wave
with wave.open(sys.argv[1], "wb") as w:
    w.setnchannels(1); w.setsampwidth(2); w.setframerate(16000); w.writeframes(b"\0\0" * 32000)
EOF
"$out/lumenis-diarize" --segmentation "$out/pyannote-segmentation-3.0.onnx" \
    --embedding "$out/3dspeaker-campplus-zh-en.onnx" "$work/silence.wav" 2>/dev/null | grep -q '"segments": \[\]' ||
    { echo "build-diarization: lumenis-diarize does not run" >&2; exit 1; }
echo "build-diarization: sherpa-onnx $sherpa_version, ONNX Runtime $ort_version in $out"
ls -l "$out"
