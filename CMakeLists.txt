cmake_minimum_required(VERSION 3.24)

# Everything user-visible (product name "Cutthulhu") derives from
# cmake/Branding.cmake. "lumenis" remains the internal code name used
# for targets, namespaces and source paths.
include(cmake/Branding.cmake)

project(lumenis
    VERSION ${PRODUCT_VERSION}
    DESCRIPTION "${PRODUCT_DESCRIPTION}"
    HOMEPAGE_URL "${PRODUCT_HOMEPAGE}"
    LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE RelWithDebInfo CACHE STRING "Build type" FORCE)
endif()

option(LUMENIS_BUILD_TESTS "Build unit tests" ON)
option(LUMENIS_WARNINGS_AS_ERRORS "Treat compiler warnings as errors" OFF)
# libFuzzer executables for the interchange parsers (fuzz/README.md); Clang only, see the fuzz preset.
option(LUMENIS_FUZZ "Build the libFuzzer targets in fuzz/" OFF)

# Qt 6.4 is the oldest supported (Ubuntu 24.04 system Qt). Release builds use
# the Qt 6.8 LTS series.
set(LUMENIS_QT_MIN_VERSION 6.4)
find_package(Qt6 ${LUMENIS_QT_MIN_VERSION} REQUIRED COMPONENTS Core Gui Widgets PrintSupport Network)
# Qt's Linguist tools compile the interface's translations (ROADMAP 10.4; translations/, docs/spec/localisation.md).
# Optional for a development build, which is then in English only; release builds need them (LUMENIS_REQUIRE_TRANSLATIONS).
option(LUMENIS_REQUIRE_TRANSLATIONS "Fail if Qt's Linguist tools are missing" OFF)
if(LUMENIS_REQUIRE_TRANSLATIONS)
    find_package(Qt6 ${LUMENIS_QT_MIN_VERSION} REQUIRED COMPONENTS LinguistTools)
else()
    find_package(Qt6 ${LUMENIS_QT_MIN_VERSION} QUIET COMPONENTS LinguistTools)
endif()
if(NOT Qt6LinguistTools_FOUND)
    message(STATUS "Qt's Linguist tools were not found: Cutthulhu builds in English only (BUILDING.md, \"Translations\")")
endif()
if(LUMENIS_BUILD_TESTS)
    find_package(Qt6 ${LUMENIS_QT_MIN_VERSION} REQUIRED COMPONENTS Test)
endif()
# The GPU path (src/media/gpu.cpp, docs/spec/gpu.md) needs QRhi, in QtGui's private part (Qt 6.9 and later package it
# as GuiPrivate; before that it comes with Gui, its headers in Ubuntu's qt6-base-private-dev), and Qt Shader Tools to
# bake its shaders (aqt's qtshadertools module; Ubuntu's qt6-shadertools-dev and qt6-shader-baker). Without them the
# build has no GPU path. LUMENIS_REQUIRE_GPU makes that an error (CI and release builds).
option(LUMENIS_GPU "Build the GPU path when its Qt parts are found" ON)
# CI sets LUMENIS_REQUIRE_GPU=1 in the environment; the release presets set the option.
set(_lumenis_require_gpu_default OFF)
if("$ENV{LUMENIS_REQUIRE_GPU}")
    set(_lumenis_require_gpu_default ON)
endif()
option(LUMENIS_REQUIRE_GPU "Fail if the GPU path cannot be built" ${_lumenis_require_gpu_default})
set(LUMENIS_GPU_FOUND FALSE)
if(LUMENIS_GPU)
    find_package(Qt6 ${LUMENIS_QT_MIN_VERSION} QUIET COMPONENTS ShaderTools)
    if(Qt6_VERSION VERSION_GREATER_EQUAL 6.9)
        find_package(Qt6 ${LUMENIS_QT_MIN_VERSION} QUIET COMPONENTS GuiPrivate)
    endif()
    set(_lumenis_rhi_header FALSE)
    if(TARGET Qt6::GuiPrivate)
        get_target_property(_lumenis_gui_private_dirs Qt6::GuiPrivate INTERFACE_INCLUDE_DIRECTORIES)
        foreach(_dir IN LISTS _lumenis_gui_private_dirs)
            if(EXISTS "${_dir}/private/qrhi_p.h" OR EXISTS "${_dir}/QtGui/private/qrhi_p.h" OR EXISTS "${_dir}/rhi/qrhi.h")
                set(_lumenis_rhi_header TRUE)
            endif()
        endforeach()
        # Qt 6.6 and later: <rhi/qrhi.h> sits with QtGui's public headers.
        if(Qt6_VERSION VERSION_GREATER_EQUAL 6.6)
            set(_lumenis_rhi_header TRUE)
        endif()
    endif()
    if(_lumenis_rhi_header AND TARGET Qt6::qsb)
        set(LUMENIS_GPU_FOUND TRUE)
    endif()
endif()
if(LUMENIS_GPU_FOUND)
    message(STATUS "The GPU path is built (QRhi and Qt Shader Tools found)")
elseif(LUMENIS_REQUIRE_GPU)
    message(FATAL_ERROR "LUMENIS_REQUIRE_GPU: Qt's private GUI headers (QRhi) or Qt Shader Tools are missing (BUILDING.md, \"GPU\")")
else()
    message(STATUS "The GPU path is not built: Qt's private GUI headers (QRhi) or Qt Shader Tools are missing (BUILDING.md, \"GPU\")")
endif()

# Linux desktops run Wayland (and so does WSLg). Without Qt's Wayland
# platform plugin the app still runs, through XWayland, but more slowly and
# with the startup warning 'Could not find the Qt platform plugin "wayland"'.
# Its parts are separate packages (qt6-wayland pulls them in), so say so at
# configure time; see BUILDING.md.
if(UNIX AND NOT APPLE AND QT6_INSTALL_PREFIX AND QT6_INSTALL_PLUGINS)
    set(_qt_plugins "${QT6_INSTALL_PREFIX}/${QT6_INSTALL_PLUGINS}")
    # The platform plugin (libqwayland-egl/-generic.so up to Qt 6.9,
    # libqwayland.so from 6.10) and the xdg-shell integration windows need.
    # Ubuntu 26.04 installs the first with the Qt development packages but
    # not the second (src/ui/platform_check.h).
    file(GLOB _wayland_platform "${_qt_plugins}/platforms/libqwayland*.so")
    if(EXISTS "${_qt_plugins}/platforms"
       AND (NOT _wayland_platform OR NOT EXISTS "${_qt_plugins}/wayland-shell-integration/libxdg-shell.so"))
        message(WARNING
            "Qt's Wayland support is incomplete (platform plugin or xdg-shell missing in ${_qt_plugins}). "
            "Cutthulhu will run through XWayland. Install it with: sudo apt install qt6-wayland "
            "(Fedora: sudo dnf install qt6-qtwayland), or run scripts/bootstrap-linux.sh.")
    endif()
endif()

# Qt (6.8.3 and earlier) links the long-deprecated AGL framework through
# WrapOpenGL, but the macOS 26 SDK (Xcode 26) no longer ships it, so linking
# fails with "framework 'AGL' not found". Nothing uses AGL; drop it.
if(APPLE AND TARGET WrapOpenGL::WrapOpenGL)
    get_target_property(_wrap_gl_libs WrapOpenGL::WrapOpenGL INTERFACE_LINK_LIBRARIES)
    if(_wrap_gl_libs)
        list(FILTER _wrap_gl_libs EXCLUDE REGEX "AGL")
        set_target_properties(WrapOpenGL::WrapOpenGL PROPERTIES INTERFACE_LINK_LIBRARIES "${_wrap_gl_libs}")
    endif()
endif()

if(Qt6_VERSION VERSION_GREATER_EQUAL 6.5)
    qt_standard_project_setup()
else()
    set(CMAKE_AUTOMOC ON)
    include(GNUInstallDirs)
    # moc from Qt 6.4 cannot parse GCC 13's C++20 standard headers when it is
    # given the compiler's predefined macros. Our moc'd code never depends on
    # them, so leave them out.
    set(CMAKE_AUTOMOC_COMPILER_PREDEFINES OFF)
endif()

include(cmake/CompilerWarnings.cmake)

# The asan preset's Debug tests are each up to 900 MB, over 100 GB in all, and
# outgrew the hosted runner's disk (BUILDING.md "No space left on device").
# On Linux, packed relative relocations and compressed debug sections make
# them about 40% smaller; the sanitizers' reports read both.
if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND CMAKE_CXX_FLAGS MATCHES "sanitize=address")
    include(CheckLinkerFlag)
    foreach(flag "-Wl,-z,pack-relative-relocs" "-Wl,--compress-debug-sections=zlib")
        string(MAKE_C_IDENTIFIER "LUMENIS_LINKER${flag}" var)
        check_linker_flag(CXX "${flag}" ${var})
        if(${var})
            add_link_options("${flag}")
        endif()
    endforeach()
endif()

# Linking one of these tests takes about 3 GB of memory. Ninja runs as many
# links as the machine has cores, and on a hosted runner with more cores than
# memory for them the sanitizer job died mid-link (2026-12-16). Allow one
# link per 4 GB of memory.
if(CMAKE_CXX_FLAGS MATCHES "sanitize=")
    cmake_host_system_information(RESULT memory QUERY TOTAL_PHYSICAL_MEMORY)
    math(EXPR link_jobs "${memory} / 4096")
    if(link_jobs LESS 1)
        set(link_jobs 1)
    endif()
    set_property(GLOBAL APPEND PROPERTY JOB_POOLS lumenis_link=${link_jobs})
    set(CMAKE_JOB_POOL_LINK lumenis_link)
    message(STATUS "Sanitizer build: at most ${link_jobs} links at once")
endif()

# FFmpeg decodes and encodes media (Phase 2). Development builds use the
# platform's FFmpeg; BUILDING.md says how to install it.
list(APPEND CMAKE_MODULE_PATH ${PROJECT_SOURCE_DIR}/cmake)
find_package(FFmpeg 60.0)
if(NOT FFmpeg_FOUND)
    message(FATAL_ERROR
        "FFmpeg 6.0 or later was not found (libavcodec, libavformat, libavutil, libswscale, libswresample). "
        "Linux: sudo apt install libavcodec-dev libavformat-dev libavutil-dev libswscale-dev libswresample-dev. "
        "macOS: brew install ffmpeg pkg-config. Windows: scripts\\get-ffmpeg.ps1, then set FFMPEG_ROOT. "
        "Or set FFMPEG_ROOT to a folder with include/ and lib/.")
endif()
# Codecs whose patents or licences need counsel's review (docs/EXTENSIONS.md,
# marked with a dagger): development and test builds include them; official
# release builds turn this off until counsel signs off.
option(LUMENIS_PATENT_CODECS "Allow the codecs that await legal review (DNxHD, ProRes, H.264, HEVC, AAC, ...)" ON)

# OpenColorIO is optional (6.11c3): with it the OFX host converts images into the colour spaces plug-ins ask for;
# without it plug-ins see the project's colour space only (docs/spec/ofx-host.md "Colour management").
option(LUMENIS_OCIO "Use OpenColorIO for the OFX host's colour management when it is installed" ON)
if(LUMENIS_OCIO)
    find_package(OpenColorIO)
endif()

# Put every runtime artefact (executables, shared libraries, loadable
# modules) in one directory so the app finds its modules in the build tree
# exactly as it does after installation.
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)

add_subdirectory(src/core)
add_subdirectory(src/ext)
add_subdirectory(src/model)
add_subdirectory(src/interop)
add_subdirectory(third_party/miniaudio)
add_subdirectory(third_party/thorvg)
add_subdirectory(third_party/clap)
add_subdirectory(third_party/openfx)
add_subdirectory(src/media)
add_subdirectory(src/ui)
add_subdirectory(app)

if(LUMENIS_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()

# fuzz/ holds the fuzz targets. Their stand-alone replay driver is built with the tests (ctest
# fuzz_replay, on every platform); the libFuzzer executables only with LUMENIS_FUZZ.
if(LUMENIS_FUZZ OR LUMENIS_BUILD_TESTS)
    add_subdirectory(fuzz)
endif()

# Before Packaging.cmake, which signs the macOS bundle after everything is in it.
include(cmake/Whisper.cmake)
include(cmake/Diarization.cmake)
include(cmake/UserGuide.cmake)
include(cmake/Packaging.cmake)
