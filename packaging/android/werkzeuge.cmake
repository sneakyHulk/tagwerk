# Welche Android-Werkzeuge das Projekt braucht und wo sie liegen. Nur hier stehen Versionen.
set(ANDROID_API 36)
set(ANDROID_BUILD_TOOLS 36.0.0)
set(ANDROID_NDK_VERSION 28.2.13676358)
set(ANDROID_PAKETE
    "platform-tools"
    "platforms/android-${ANDROID_API}"
    "build-tools/${ANDROID_BUILD_TOOLS}"
    "ndk/${ANDROID_NDK_VERSION}")

# Emulator zum Testen ohne Handy. Mit einem echten Handy hier OFF eintragen
if(NOT DEFINED ANDROID_EMULATOR)
    set(ANDROID_EMULATOR ON)
endif()
set(ANDROID_GERAET "fett") # Name des virtuellen Handys
set(ANDROID_ABBILD "system-images/android-${ANDROID_API}/google_apis/arm64-v8a")
if(ANDROID_EMULATOR)
    list(APPEND ANDROID_PAKETE "emulator" "${ANDROID_ABBILD}")
endif()

# SDK suchen: eigene Angabe, Android Studio, Homebrew
set(ANDROID_SDK "")
foreach(ordner "$ENV{ANDROID_HOME}" "$ENV{HOME}/Library/Android/sdk"
        "/opt/homebrew/share/android-commandlinetools" "/usr/local/share/android-commandlinetools")
    if(ordner AND EXISTS "${ordner}/cmdline-tools/latest/bin/sdkmanager")
        set(ANDROID_SDK "${ordner}")
        break()
    endif()
endforeach()

# Java brauchen nur Androids eigene Werkzeuge. Steht nirgends sonst im System.
set(ANDROID_JAVA "")
foreach(ordner "$ENV{JAVA_HOME}" "/opt/homebrew/opt/openjdk@21/libexec/openjdk.jdk/Contents/Home"
        "/opt/homebrew/opt/openjdk/libexec/openjdk.jdk/Contents/Home"
        "/usr/local/opt/openjdk@21/libexec/openjdk.jdk/Contents/Home")
    if(ordner AND EXISTS "${ordner}/bin/java")
        set(ANDROID_JAVA "${ordner}")
        break()
    endif()
endforeach()

# Was noch fehlt
set(ANDROID_FEHLT "")
foreach(ordner ${ANDROID_PAKETE})
    if(NOT ANDROID_SDK OR NOT EXISTS "${ANDROID_SDK}/${ordner}/source.properties")
        list(APPEND ANDROID_FEHLT "${ordner}")
    endif()
endforeach()
