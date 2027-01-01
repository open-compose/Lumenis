# The user guide in the packages (docs/user/user-guide.md; BUILDING.md "The user guide"), beside the program so users
# find it where they start Cutthulhu. LUMENIS_USER_GUIDE_PDF names the PDF that scripts/make-user-guide.py made (the
# release and CI workflows make it once and hand it to each package's job). Each package puts it where
# ui::userGuidePath() looks and offers it next to the program:
#   Windows (.msi, .zip)  share/doc/<name>/<Product> User Guide.pdf, and in the .msi a Start menu shortcut
#                         "<Product> User Guide" in the <Product> folder beside the program and its uninstaller
#   macOS (.dmg)          Contents/Resources/<Product> User Guide.pdf in the bundle, and a copy on the disk image
#                         beside the application (the licences are there too)
#   Linux (.deb, .tar.gz, AppImage)  share/doc/<name>/<Product> User Guide.pdf, with a desktop entry
#                         "<Product> User Guide" (Exec=<name> --user-guide) beside the program's in the menus, and
#                         the program's own entry carrying it as an action
# Help > User Guide opens the same file, or the guide on GitHub when there is none (a development build).
set(LUMENIS_USER_GUIDE_PDF "" CACHE FILEPATH "The user guide PDF to ship (scripts/make-user-guide.py)")

if(LUMENIS_USER_GUIDE_PDF)
    if(NOT EXISTS "${LUMENIS_USER_GUIDE_PDF}")
        message(FATAL_ERROR "LUMENIS_USER_GUIDE_PDF (${LUMENIS_USER_GUIDE_PDF}) does not exist; run scripts/make-user-guide.py")
    endif()
    include(GNUInstallDirs)
    set(lumenis_guide_name "${PRODUCT_NAME} User Guide.pdf")
    if(APPLE)
        install(FILES "${LUMENIS_USER_GUIDE_PDF}" DESTINATION "${PRODUCT_OUTPUT_NAME}.app/Contents/Resources"
            RENAME "${lumenis_guide_name}")
        install(FILES "${LUMENIS_USER_GUIDE_PDF}" DESTINATION . RENAME "${lumenis_guide_name}")
    else()
        set(lumenis_guide_dir "${CMAKE_INSTALL_DATADIR}/doc/${PRODUCT_EXE_NAME}")
        install(FILES "${LUMENIS_USER_GUIDE_PDF}" DESTINATION "${lumenis_guide_dir}" RENAME "${lumenis_guide_name}")
        if(WIN32)
            # The WiX generator makes a shortcut in CPACK_WIX_PROGRAM_MENU_FOLDER for an installed file with this
            # property (CMake's "CPack WIX generator": installed file properties).
            set_property(INSTALL "${lumenis_guide_dir}/${lumenis_guide_name}"
                PROPERTY CPACK_START_MENU_SHORTCUTS "${PRODUCT_NAME} User Guide")
        else()
            configure_file(${PROJECT_SOURCE_DIR}/packaging/linux/user-guide.desktop.in
                ${PROJECT_BINARY_DIR}/${PRODUCT_BUNDLE_ID}.user-guide.desktop @ONLY)
            install(FILES ${PROJECT_BINARY_DIR}/${PRODUCT_BUNDLE_ID}.user-guide.desktop
                DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
        endif()
    endif()
endif()
