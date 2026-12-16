# ThorVG 1.1.4 (subset)

From https://github.com/thorvg/thorvg, tag `v1.1.4` (commit `47658a80842f3b3182aded036190edf459beabe7`), MIT
(`LICENSE`). Cutthulhu draws Lottie animations with it (the Lottie effect, ROADMAP 15.8; `src/media/lottie.*`;
docs/spec/lottie.md).

Taken unchanged but for one change (below):

* `LICENSE`, `inc/thorvg.h`
* `src/common/*.h`, `*.cpp`
* `src/renderer/*.h`, `*.cpp` and `src/renderer/cpu_engine/` (the CPU renderer; `tvgSwRasterSimd.cpp` builds without
  SIMD flags, its plain code)
* `src/modules/lottie/*.h`, `*.cpp` and `rapidjson/` (MIT)
* `src/modules/sfnt/` (TrueType and OpenType fonts, for text layers)
* `src/modules/png/static/` (LodePNG, zlib licence), `src/modules/jpg/static/` (jpgd, public domain) and
  `src/modules/raw/`, for images inside animations

Left out: the GL and WebGPU engines, the SVG, WebP, GIF and media loaders, the GIF saver, the C API, the tools and
tests, and `src/modules/lottie/jerryscript` (the JavaScript engine for Lottie expressions, `THORVG_LOTTIE_EXPRESSIONS_
SUPPORT`): animations with expressions play without them. The meson.build files are replaced by `CMakeLists.txt`, and
the configuration meson writes by `config.h`.

Changed: `src/renderer/tvgInitializer.cpp`'s replacements of the global `operator new`/`delete` (and their array forms)
are put under `#if 0`. Built into our static libraries they replaced allocation for the whole application, and
AddressSanitizer reported other libraries' memory freed by them (alloc-dealloc mismatch). ThorVG's own allocations go
through `tvg::malloc` either way.

To update: take the same folders from a newer tag, check `config.h` against its meson.build, and rebuild with
`ctest -R "lottie|fuzz"`, keeping the change above, and run tst_lottie and tst_lottie_ui under the `asan` preset.
