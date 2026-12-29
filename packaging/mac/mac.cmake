# Aus dem Programm "fett" wird eine Mac-App
set_target_properties(fett PROPERTIES
    MACOSX_BUNDLE_INFO_PLIST "${CMAKE_CURRENT_LIST_DIR}/Info.plist.in"
    MACOSX_BUNDLE ON
    MACOSX_BUNDLE_BUNDLE_NAME "Fett"
    MACOSX_BUNDLE_GUI_IDENTIFIER "local.fett"
    MACOSX_BUNDLE_SHORT_VERSION_STRING "0.1.0")
# Signatur umfasst auch die Info.plist, sonst ordnet macOS die Kamera-Erlaubnis nicht sicher zu.
add_custom_command(TARGET fett POST_BUILD
    COMMAND codesign --force --sign - "$<TARGET_BUNDLE_DIR:fett>" VERBATIM)
