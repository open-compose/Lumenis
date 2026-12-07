# The speaker diarization engine in the packages (ROADMAP Phase 14; docs/spec/diarization.md): our lumenis-diarize on
# sherpa-onnx (tools/diarize), sherpa-onnx's and ONNX Runtime's libraries, the two models and their licences, built and
# fetched by scripts/build-diarization.sh or scripts/build-diarization.ps1 into one folder, which
# LUMENIS_DIARIZATION_BUNDLE names. Each package puts them where the editor looks for them:
#   Windows (.msi, .zip)  bin/diarization/                  the program, its DLLs, the models and licenses/
#   macOS (.app)          Contents/MacOS/lumenis-diarize      the program
#                         Contents/Frameworks/                its libraries (the program's rpath, as the app's)
#                         Contents/Resources/diarization/     the models and licenses/
#   Linux (.deb, .tar.gz, AppImage)  libexec/<name>/diarization/  everything, the libraries found through $ORIGIN
# Development builds leave it empty: diarization is then found in the user's Diarization folder or not at all.
set(LUMENIS_DIARIZATION_BUNDLE "" CACHE PATH
    "Folder with lumenis-diarize, its libraries and models to ship (scripts/build-diarization.*)")

if(LUMENIS_DIARIZATION_BUNDLE)
    foreach(model pyannote-segmentation-3.0.onnx 3dspeaker-campplus-zh-en.onnx)
        if(NOT EXISTS "${LUMENIS_DIARIZATION_BUNDLE}/${model}")
            message(FATAL_ERROR "LUMENIS_DIARIZATION_BUNDLE (${LUMENIS_DIARIZATION_BUNDLE}) has no ${model}; "
                                "run scripts/build-diarization.*")
        endif()
    endforeach()
    include(GNUInstallDirs)
    if(APPLE)
        set(lumenis_app_contents "${PRODUCT_OUTPUT_NAME}.app/Contents")
        install(PROGRAMS "${LUMENIS_DIARIZATION_BUNDLE}/lumenis-diarize" DESTINATION "${lumenis_app_contents}/MacOS")
        install(DIRECTORY "${LUMENIS_DIARIZATION_BUNDLE}/" DESTINATION "${lumenis_app_contents}/Frameworks"
                USE_SOURCE_PERMISSIONS FILES_MATCHING PATTERN "*.dylib" PATTERN "licenses" EXCLUDE)
        install(DIRECTORY "${LUMENIS_DIARIZATION_BUNDLE}/" DESTINATION "${lumenis_app_contents}/Resources/diarization"
                FILES_MATCHING PATTERN "*.onnx" PATTERN "licenses/*")
    elseif(WIN32)
        install(DIRECTORY "${LUMENIS_DIARIZATION_BUNDLE}/" DESTINATION "${CMAKE_INSTALL_BINDIR}/diarization"
                USE_SOURCE_PERMISSIONS)
    else()
        install(DIRECTORY "${LUMENIS_DIARIZATION_BUNDLE}/"
                DESTINATION "${CMAKE_INSTALL_LIBEXECDIR}/${PRODUCT_EXE_NAME}/diarization" USE_SOURCE_PERMISSIONS)
    endif()
endif()
