# Macht aus einem Programm eine Mac-App
function(mac_app ziel name kennung kamera)
    set(MAC_KAMERA "${kamera}")
    configure_file("${CMAKE_CURRENT_FUNCTION_LIST_DIR}/Info.plist.in" "${CMAKE_CURRENT_BINARY_DIR}/${ziel}.plist.in" @ONLY)
    set_target_properties(${ziel} PROPERTIES
        MACOSX_BUNDLE_INFO_PLIST "${CMAKE_CURRENT_BINARY_DIR}/${ziel}.plist.in"
        MACOSX_BUNDLE ON
        MACOSX_BUNDLE_BUNDLE_NAME "${name}"
        MACOSX_BUNDLE_GUI_IDENTIFIER "${kennung}"
        MACOSX_BUNDLE_SHORT_VERSION_STRING "0.1.0")
    # Signatur umfasst auch die Info.plist, sonst ordnet macOS die Kamera-Erlaubnis nicht sicher zu.
    add_custom_command(TARGET ${ziel} POST_BUILD
        COMMAND codesign --force --sign - "$<TARGET_BUNDLE_DIR:${ziel}>" VERBATIM)
endfunction()

mac_app(tagwerk "Tagwerk" "local.tagwerk"
    "Tagwerk liest mit der Kamera Barcodes. Gespeichert werden nur Fotos, die du selbst auslöst.")

# Kleine App nur zum Testen des Barcode-Lesers
find_package(hello-imgui CONFIG REQUIRED)
add_executable(scantest main_scan.cpp src/style.cpp include/style.h)
target_link_libraries(scantest PRIVATE tagwerk_kern hello-imgui::hello_imgui)
target_compile_definitions(scantest PRIVATE SCANTEST_DIR="${CMAKE_SOURCE_DIR}/data/scantest")
target_compile_options(scantest PRIVATE -Wall -Wextra)
mac_app(scantest "Scan-Test" "local.tagwerk.scantest"
    "Die Test-App liest mit der Kamera Barcodes. Gespeichert werden nur Serien, die du selbst aufnimmst.")
