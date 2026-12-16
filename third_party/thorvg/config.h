// ThorVG's build configuration (what its meson.build writes as config.h), for Cutthulhu's subset: the CPU renderer,
// the Lottie loader without expressions, fonts (TTF/OTF), PNG, JPEG and raw images, file reading and threads.
#pragma once
#define THORVG_VERSION_STRING "1.1.4"
#define THORVG_THREAD_SUPPORT 1
#define THORVG_CPU_ENGINE_SUPPORT 1
#define THORVG_PNG_LOADER_SUPPORT 1
#define THORVG_JPG_LOADER_SUPPORT 1
#define THORVG_LOTTIE_LOADER_SUPPORT 1
#define THORVG_SFNT_LOADER_SUPPORT 1
#define THORVG_TTF_LOADER_SUPPORT 1
#define THORVG_OTF_LOADER_SUPPORT 1
#define THORVG_FILE_IO_SUPPORT 1
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN 1
#endif
