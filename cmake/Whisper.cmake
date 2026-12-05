# The transcription engine in the packages (docs/spec/transcripts.md; INSTALL.md "Transcription"): whisper.cpp's
# whisper-cli, its libraries and ggml-base.bin, built and fetched by scripts/build-whisper.sh or
# scripts/build-whisper.ps1 into one folder, which LUMENIS_WHISPER_BUNDLE names. Each package puts them where
# media::bundledWhisperFolders() looks:
#   Windows (.msi, .zip)  bin/whisper/                      the program, its DLLs and the model
#   macOS (.app)          Contents/MacOS/whisper-cli         (one static program, with Metal)
#                         Contents/Resources/whisper/        the model
#   Linux (.deb, .tar.gz, AppImage)  libexec/<name>/whisper/ the program, its libraries and the model (a folder of
#                         our own: a distribution's whisper-cpp package keeps its /usr/bin/whisper-cli)
# Development builds leave it empty: whisper-cli and models are found in the user's Whisper folder or on PATH.
set(LUMENIS_WHISPER_BUNDLE "" CACHE PATH "Folder with whisper-cli, its libraries and ggml-base.bin to ship (scripts/build-whisper.*)")

if(LUMENIS_WHISPER_BUNDLE)
    if(NOT EXISTS "${LUMENIS_WHISPER_BUNDLE}/ggml-base.bin")
        message(FATAL_ERROR "LUMENIS_WHISPER_BUNDLE (${LUMENIS_WHISPER_BUNDLE}) has no ggml-base.bin; run scripts/build-whisper.*")
    endif()
    include(GNUInstallDirs)
    if(APPLE)
        set(lumenis_app_contents "${PRODUCT_OUTPUT_NAME}.app/Contents")
        install(PROGRAMS "${LUMENIS_WHISPER_BUNDLE}/whisper-cli" DESTINATION "${lumenis_app_contents}/MacOS")
        install(FILES "${LUMENIS_WHISPER_BUNDLE}/ggml-base.bin" DESTINATION "${lumenis_app_contents}/Resources/whisper")
    elseif(WIN32)
        install(DIRECTORY "${LUMENIS_WHISPER_BUNDLE}/" DESTINATION "${CMAKE_INSTALL_BINDIR}/whisper" USE_SOURCE_PERMISSIONS)
    else()
        install(DIRECTORY "${LUMENIS_WHISPER_BUNDLE}/" DESTINATION "${CMAKE_INSTALL_LIBEXECDIR}/${PRODUCT_EXE_NAME}/whisper"
                USE_SOURCE_PERMISSIONS)
    endif()
endif()
