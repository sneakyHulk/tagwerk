# Aus dem Programm "tagwerk" wird eine Mac-App
set_target_properties(tagwerk PROPERTIES
    MACOSX_BUNDLE_INFO_PLIST "${CMAKE_CURRENT_LIST_DIR}/Info.plist.in"
    MACOSX_BUNDLE ON
    MACOSX_BUNDLE_BUNDLE_NAME "Tagwerk"
    MACOSX_BUNDLE_GUI_IDENTIFIER "local.tagwerk"
    MACOSX_BUNDLE_SHORT_VERSION_STRING "0.1.0")
# Signatur umfasst auch die Info.plist, sonst ordnet macOS die Kamera-Erlaubnis nicht sicher zu.
add_custom_command(TARGET tagwerk POST_BUILD
    COMMAND codesign --force --sign - "$<TARGET_BUNDLE_DIR:tagwerk>" VERBATIM)
