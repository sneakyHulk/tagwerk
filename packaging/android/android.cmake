# Android vom Mac aus:
#   android_apk  übersetzt die App und packt die APK (Fehler stehen wie gewohnt im Build-Fenster)
#   android      startet sie: Emulator oder angeschlossenes Handy, installieren, öffnen, Ausgabe zeigen
include("${CMAKE_CURRENT_LIST_DIR}/werkzeuge.cmake")
set(ANDROID_ZIEL "${CMAKE_BINARY_DIR}/android-app")
add_custom_target(android_apk
    COMMAND "${CMAKE_COMMAND}" "-DQUELLE=${CMAKE_SOURCE_DIR}" "-DZIEL=${ANDROID_ZIEL}" "-DVCPKG=${CMAKE_TOOLCHAIN_FILE}"
        "-DNINJA=${CMAKE_MAKE_PROGRAM}" -P "${CMAKE_CURRENT_LIST_DIR}/bauen.cmake"
    USES_TERMINAL VERBATIM)
add_executable(android EXCLUDE_FROM_ALL packaging/android/starten.cpp)
add_dependencies(android android_apk)
target_compile_options(android PRIVATE -Wall -Wextra)
target_compile_definitions(android PRIVATE
    ANDROID_SDK="${ANDROID_SDK}" ANDROID_JAVA="${ANDROID_JAVA}" ANDROID_NDK_VERSION="${ANDROID_NDK_VERSION}"
    ANDROID_ABBILD="${ANDROID_ABBILD}" ANDROID_GERAET="${ANDROID_GERAET}" ANDROID_ZIEL="${ANDROID_ZIEL}")
