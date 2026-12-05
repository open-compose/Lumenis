#!/usr/bin/env bash
# Builds whisper.cpp's whisper-cli for the release packages and fetches the bundled model (docs/spec/transcripts.md,
# cmake/Whisper.cmake). The folder it fills is what -DLUMENIS_WHISPER_BUNDLE=<folder> installs.
#
#   scripts/build-whisper.sh <folder> [--no-vulkan]
#
# macOS: one static whisper-cli with the Metal backend built in (Apple silicon's GPU).
# Linux: whisper-cli with ggml's backends as libraries it loads at run time (GGML_BACKEND_DL) beside it: the CPU one
# for each x86-64 instruction set (the best this computer has is chosen) and Vulkan when the Vulkan headers and glslc
# are installed (apt-get install libvulkan-dev glslc spirv-headers). A computer without a Vulkan driver uses the CPU.
# Windows has its own script, scripts/build-whisper.ps1.
#
# The model is ggml-base.bin from this repository's whisper-models-1 pre-release, checked against its SHA-256 and the
# SHA-1 whisper.cpp publishes for it (models/README.md). LUMENIS_WHISPER_MODEL_FILE names a copy to use instead of
# downloading (it is checked the same way).
set -euo pipefail

out="${1:?usage: build-whisper.sh <folder> [--no-vulkan]}"
vulkan=auto
[ "${2:-}" = "--no-vulkan" ] && vulkan=off

version=v1.9.6
model_url=https://github.com/open-compose/Lumenis/releases/download/whisper-models-1/ggml-base.bin
model_sha256=60ed5bc3dd14eea856493d334349b405782ddcaf0028d4b5df4088345fba2efe
model_sha1=465707469ff3a37a2b9b8d8f89f2f99de7299dac

work="$(mktemp -d)"
trap 'rm -rf "$work"' EXIT
mkdir -p "$out"
out="$(cd "$out" && pwd)"

git clone --quiet --depth 1 --branch "$version" https://github.com/ggml-org/whisper.cpp "$work/src"

common=(-DCMAKE_BUILD_TYPE=Release -DWHISPER_BUILD_TESTS=OFF -DWHISPER_BUILD_SERVER=OFF -DWHISPER_SDL2=OFF
        -DWHISPER_CURL=OFF -DGGML_NATIVE=OFF -DGGML_OPENMP=OFF)
case "$(uname -s)" in
Darwin)
    # Metal's shaders embedded, so the program stands alone; the same minimum macOS as the application.
    opts=(-DBUILD_SHARED_LIBS=OFF -DGGML_METAL=ON -DGGML_METAL_EMBED_LIBRARY=ON -DCMAKE_OSX_DEPLOYMENT_TARGET=12.0)
    ;;
Linux)
    opts=(-DBUILD_SHARED_LIBS=ON -DGGML_BACKEND_DL=ON -DGGML_CPU_ALL_VARIANTS=ON
          -DCMAKE_BUILD_WITH_INSTALL_RPATH=ON "-DCMAKE_INSTALL_RPATH=\$ORIGIN")
    if [ "$vulkan" = auto ] && command -v glslc >/dev/null && [ -e /usr/include/vulkan/vulkan.h ] &&
       [ -e /usr/include/spirv/unified1/spirv.hpp ]; then
        opts+=(-DGGML_VULKAN=ON)
        echo "build-whisper: with Vulkan"
    else
        echo "build-whisper: without Vulkan (install libvulkan-dev, glslc and spirv-headers for it)"
    fi
    ;;
*)
    echo "build-whisper.sh is for macOS and Linux; Windows uses scripts/build-whisper.ps1" >&2
    exit 1
    ;;
esac

cmake -S "$work/src" -B "$work/build" -G Ninja "${common[@]}" "${opts[@]}" >/dev/null
cmake --build "$work/build" --target whisper-cli
# On Linux the backends are separate targets that whisper-cli does not depend on: build them all.
[ "$(uname -s)" = Linux ] && cmake --build "$work/build"

cp "$work/build/bin/whisper-cli" "$out/"
if [ "$(uname -s)" = Linux ]; then
    # The libraries whisper-cli links and the backends it loads, from beside it ($ORIGIN).
    find "$work/build/bin" "$work/build/src" "$work/build/ggml/src" -maxdepth 2 \( -name 'lib*.so' -o -name 'lib*.so.*' \) \
        -exec cp -P {} "$out/" \;
fi

# The model, checked.
model="$out/ggml-base.bin"
if [ -n "${LUMENIS_WHISPER_MODEL_FILE:-}" ]; then
    cp "$LUMENIS_WHISPER_MODEL_FILE" "$model"
else
    curl -fsSL --retry 4 -o "$model" "$model_url"
fi
sha256() { if command -v sha256sum >/dev/null; then sha256sum "$1"; else shasum -a 256 "$1"; fi | cut -d' ' -f1; }
sha1() { if command -v sha1sum >/dev/null; then sha1sum "$1"; else shasum -a 1 "$1"; fi | cut -d' ' -f1; }
if [ "$(sha256 "$model")" != "$model_sha256" ] || [ "$(sha1 "$model")" != "$model_sha1" ]; then
    echo "build-whisper: ggml-base.bin does not match its checksums" >&2
    rm -f "$model"
    exit 1
fi

# It runs where it is.
"$out/whisper-cli" --help >/dev/null 2>&1 || { echo "build-whisper: whisper-cli does not run" >&2; exit 1; }
echo "build-whisper: $version in $out"
ls -l "$out"
