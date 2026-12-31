# Übersetzt die App für Android und packt sie als APK. Rufen die Ziele "android_apk" und "scantest_apk" auf.
# APP: tagwerk oder scantest, NAME: so heißt sie auf dem Handy, KENNUNG: ihre eindeutige Kennung
# QUELLE: Projektordner, ZIEL: Build-Ordner für Android, VCPKG: vcpkg.cmake, NINJA: Programm ninja
include("${CMAKE_CURRENT_LIST_DIR}/werkzeuge.cmake")
if(ANDROID_FEHLT OR NOT ANDROID_SDK OR NOT ANDROID_JAVA)
    include("${CMAKE_CURRENT_LIST_DIR}/einrichten.cmake")
    include("${CMAKE_CURRENT_LIST_DIR}/werkzeuge.cmake")
    if(ANDROID_FEHLT)
        message(FATAL_ERROR "Es fehlt noch: ${ANDROID_FEHLT}")
    endif()
endif()
set(ndk "${ANDROID_SDK}/ndk/${ANDROID_NDK_VERSION}")
set(tools "${ANDROID_SDK}/build-tools/${ANDROID_BUILD_TOOLS}")
set(ENV{ANDROID_NDK_HOME} "${ndk}")
set(ENV{JAVA_HOME} "${ANDROID_JAVA}")

function(lauf)
    execute_process(COMMAND ${ARGN} RESULT_VARIABLE ergebnis)
    if(NOT ergebnis EQUAL 0)
        message(FATAL_ERROR "Android-Build abgebrochen")
    endif()
endfunction()

# Neu einrichten, wenn es den Build-Ordner noch nicht gibt oder der Projektordner umgezogen ist
set(vorher "")
if(EXISTS "${ZIEL}/build.ninja" AND EXISTS "${ZIEL}/CMakeCache.txt")
    file(STRINGS "${ZIEL}/CMakeCache.txt" vorher REGEX "^CMAKE_HOME_DIRECTORY:INTERNAL=")
endif()
if(NOT vorher STREQUAL "CMAKE_HOME_DIRECTORY:INTERNAL=${QUELLE}")
    lauf("${CMAKE_COMMAND}" --fresh -G Ninja -S "${QUELLE}" -B "${ZIEL}"
        "-DCMAKE_MAKE_PROGRAM=${NINJA}" -DCMAKE_BUILD_TYPE=Debug
        "-DCMAKE_TOOLCHAIN_FILE=${VCPKG}" "-DVCPKG_CHAINLOAD_TOOLCHAIN_FILE=${ndk}/build/cmake/android.toolchain.cmake"
        -DVCPKG_TARGET_TRIPLET=arm64-android -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-30 -DANDROID_STL=c++_static)
endif()
lauf("${CMAKE_COMMAND}" --build "${ZIEL}" --target ${APP})

# Packen: Die Bibliothek ohne Debug-Infos kommt in die APK, die mit bleibt für den Debugger hier liegen.
set(apk "${ZIEL}/${APP}.apk")
set(manifest "${ZIEL}/${APP}.xml")
configure_file("${CMAKE_CURRENT_LIST_DIR}/AndroidManifest.xml.in" "${manifest}" @ONLY) # ändert sie nur, wenn etwas neu ist
if(EXISTS "${apk}" AND NOT "${ZIEL}/lib${APP}.so" IS_NEWER_THAN "${apk}" AND NOT "${manifest}" IS_NEWER_THAN "${apk}")
    return()
endif()
set(pack "${ZIEL}/apk-${APP}")
file(REMOVE_RECURSE "${pack}")
file(MAKE_DIRECTORY "${pack}/lib/arm64-v8a")
file(GLOB strip "${ndk}/toolchains/llvm/prebuilt/*/bin/llvm-strip")
lauf("${strip}" -o "${pack}/lib/arm64-v8a/lib${APP}.so" "${ZIEL}/lib${APP}.so")
lauf("${tools}/aapt2" link --debug-mode -o "${pack}/roh.apk" --manifest "${manifest}"
    -I "${ANDROID_SDK}/platforms/android-${ANDROID_API}/android.jar")
execute_process(COMMAND /usr/bin/zip -q -0 -r roh.apk lib WORKING_DIRECTORY "${pack}" COMMAND_ERROR_IS_FATAL ANY)
lauf("${tools}/zipalign" -f -P 16 4 "${pack}/roh.apk" "${pack}/fertig.apk")
# Üblicher Test-Schlüssel, derselbe wie in Android Studio. Nur für die eigenen Geräte.
set(schluessel "$ENV{HOME}/.android/debug.keystore")
if(NOT EXISTS "${schluessel}")
    lauf("${ANDROID_JAVA}/bin/keytool" -genkeypair -keystore "${schluessel}" -storepass android -keypass android
        -alias androiddebugkey -dname "CN=Android Debug,O=Android,C=US" -keyalg RSA -keysize 2048 -validity 10000)
endif()
lauf("${tools}/apksigner" sign --ks "${schluessel}" --ks-pass pass:android --out "${apk}" "${pack}/fertig.apk")
message(STATUS "Fertig: ${apk}")
