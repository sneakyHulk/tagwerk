# Android vom Mac aus, für beide Apps:
#   android_apk, scantest_apk   übersetzen die App und packen die APK (Fehler stehen wie gewohnt im Build-Fenster)
#   android, scantest_android   starten sie: Emulator oder angeschlossenes Handy, installieren, öffnen, Ausgabe zeigen
include("${CMAKE_CURRENT_LIST_DIR}/werkzeuge.cmake")
set(ANDROID_ZIEL "${CMAKE_BINARY_DIR}/android-app")

function(android_app start paket app name kennung)
    add_custom_target(${paket}
        COMMAND "${CMAKE_COMMAND}" "-DAPP=${app}" "-DNAME=${name}" "-DKENNUNG=${kennung}"
            "-DQUELLE=${CMAKE_SOURCE_DIR}" "-DZIEL=${ANDROID_ZIEL}" "-DVCPKG=${CMAKE_TOOLCHAIN_FILE}"
            "-DNINJA=${CMAKE_MAKE_PROGRAM}" -P "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/bauen.cmake"
        USES_TERMINAL VERBATIM)
    add_executable(${start} EXCLUDE_FROM_ALL packaging/android/starten.cpp)
    add_dependencies(${start} ${paket})
    target_compile_options(${start} PRIVATE -Wall -Wextra)
    target_compile_definitions(${start} PRIVATE ANDROID_APP="${app}" ANDROID_KENNUNG="${kennung}" ${ARGN}
        ANDROID_SDK="${ANDROID_SDK}" ANDROID_JAVA="${ANDROID_JAVA}" ANDROID_NDK_VERSION="${ANDROID_NDK_VERSION}"
        ANDROID_ABBILD="${ANDROID_ABBILD}" ANDROID_GERAET="${ANDROID_GERAET}" ANDROID_ZIEL="${ANDROID_ZIEL}")
endfunction()

android_app(android android_apk tagwerk "Tagwerk" "local.tagwerk")
# Holt nebenbei die aufgenommenen Serien auf den Mac
android_app(scantest_android scantest_apk scantest "Scan-Test" "local.tagwerk.scantest"
    ANDROID_HOLEN="${CMAKE_SOURCE_DIR}/data/scantest")
