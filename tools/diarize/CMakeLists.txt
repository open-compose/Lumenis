# lumenis-diarize (diarize.c): our small program on sherpa-onnx's C API, built by scripts/build-diarization.sh and
# .ps1 against an installed sherpa-onnx (SHERPA_ONNX_DIR: its install prefix, with include/ and lib/). Not part of
# the application's own build: the release packages take the program from the folder the script fills
# (cmake/Diarization.cmake, LUMENIS_DIARIZATION_BUNDLE).
cmake_minimum_required(VERSION 3.21)
project(lumenis_diarize C)

set(SHERPA_ONNX_DIR "" CACHE PATH "sherpa-onnx's install prefix")
if(NOT EXISTS "${SHERPA_ONNX_DIR}/include/sherpa-onnx/c-api/c-api.h")
    message(FATAL_ERROR "SHERPA_ONNX_DIR (${SHERPA_ONNX_DIR}) has no include/sherpa-onnx/c-api/c-api.h")
endif()
# ONNX Runtime's libraries, which sherpa-onnx's library links: the linker follows them there on Linux (-rpath-link).
set(ONNXRUNTIME_LIB_DIR "" CACHE PATH "ONNX Runtime's library folder")
find_library(SHERPA_ONNX_C_API NAMES sherpa-onnx-c-api PATHS "${SHERPA_ONNX_DIR}/lib" NO_DEFAULT_PATH REQUIRED)

add_executable(lumenis-diarize diarize.c)
target_include_directories(lumenis-diarize PRIVATE "${SHERPA_ONNX_DIR}/include")
target_link_libraries(lumenis-diarize PRIVATE "${SHERPA_ONNX_C_API}")
set_target_properties(lumenis-diarize PROPERTIES C_STANDARD 11 C_STANDARD_REQUIRED ON)
if(ONNXRUNTIME_LIB_DIR AND UNIX AND NOT APPLE)
    target_link_options(lumenis-diarize PRIVATE "LINKER:-rpath-link,${ONNXRUNTIME_LIB_DIR}")
endif()
if(MSVC)
    target_compile_options(lumenis-diarize PRIVATE /W4 /WX)
else()
    target_compile_options(lumenis-diarize PRIVATE -Wall -Wextra -Werror)
endif()
# The libraries beside the program: $ORIGIN on Linux; on macOS @loader_path, and the application's Frameworks folder
# when the program is in Contents/MacOS (cmake/Diarization.cmake). Windows finds DLLs beside it.
if(APPLE)
    set_target_properties(lumenis-diarize PROPERTIES BUILD_WITH_INSTALL_RPATH ON
                          INSTALL_RPATH "@loader_path;@loader_path/../Frameworks")
elseif(UNIX)
    set_target_properties(lumenis-diarize PROPERTIES BUILD_WITH_INSTALL_RPATH ON INSTALL_RPATH "\$ORIGIN")
endif()
