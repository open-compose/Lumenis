# ThorVG 1.1.4 (https://www.thorvg.org, MIT): vector graphics and Lottie animations, for the Lottie effect (Phase 15.8;
# docs/spec/lottie.md). A subset of its sources, unchanged (third_party/thorvg/README.md lists them): the CPU renderer,
# the Lottie loader without its expression engine, and the font, PNG, JPEG and raw image loaders. Its meson.build's
# configuration is config.h here. Built without our warning flags, as the other third-party code is.
file(GLOB lumenis_thorvg_sources CONFIGURE_DEPENDS
     src/common/*.cpp src/renderer/*.cpp src/renderer/cpu_engine/*.cpp src/modules/lottie/*.cpp src/modules/sfnt/*.cpp
     src/modules/png/static/*.cpp src/modules/jpg/static/*.cpp src/modules/raw/*.cpp)
add_library(lumenis_thorvg STATIC ${lumenis_thorvg_sources})
add_library(lumenis::thorvg ALIAS lumenis_thorvg)
# SYSTEM: the headers' own warnings are not ours.
target_include_directories(lumenis_thorvg SYSTEM PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/inc ${CMAKE_CURRENT_SOURCE_DIR}/src/modules/lottie)
target_include_directories(lumenis_thorvg PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} src/common src/renderer src/renderer/cpu_engine
                           src/modules/lottie src/modules/sfnt src/modules/png/static src/modules/jpg/static src/modules/raw)
target_compile_definitions(lumenis_thorvg PUBLIC TVG_STATIC)
if(WIN32)
    # As ThorVG's src/meson.build: windows.h's min and max macros would break tvgMath.h.
    target_compile_definitions(lumenis_thorvg PRIVATE NOMINMAX)
endif()
set_target_properties(lumenis_thorvg PROPERTIES POSITION_INDEPENDENT_CODE ON CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON)
if(MSVC)
    target_compile_options(lumenis_thorvg PRIVATE /w /bigobj)
else()
    target_compile_options(lumenis_thorvg PRIVATE -w)
    if(CMAKE_CXX_FLAGS MATCHES "sanitize=address" AND NOT CMAKE_CXX_FLAGS MATCHES "fuzzer")
        # The asan preset: ThorVG is linked into nearly every test, and built
        # instrumented at -O0 with debug information it made the sanitizer job's
        # Debug build outgrow the hosted runner's disk ("No space left on
        # device", BUILDING.md). Build it optimised, uninstrumented and without
        # debug information; the fuzz build still runs it under the sanitizers.
        target_compile_options(lumenis_thorvg PRIVATE -O2 -g0 -fno-sanitize=all)
    endif()
endif()
find_package(Threads REQUIRED)
target_link_libraries(lumenis_thorvg PUBLIC Threads::Threads)
