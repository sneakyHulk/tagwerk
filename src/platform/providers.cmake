# Sucht je Ordner die Datei für TAGWERK_PLATFORM aus, sonst none.cpp. Ergebnis: PLATFORM_SOURCES und PLATFORM_LIBRARIES.
set(PLATFORM_SOURCES ${CMAKE_CURRENT_LIST_DIR}/factory.cpp ${CMAKE_CURRENT_LIST_DIR}/providers.h)
set(PLATFORM_LIBRARIES)
if(TAGWERK_PLATFORM STREQUAL "mac")
    enable_language(OBJCXX)
    set(CMAKE_OBJCXX_STANDARD 20)
    set(PLATFORM_LIBRARIES "-framework AppKit" "-framework Security" "-framework AVFoundation" "-framework CoreMedia"
        "-framework CoreVideo" "-framework Vision" "-framework ImageIO" "-framework CoreGraphics" "-framework Foundation")
elseif(TAGWERK_PLATFORM STREQUAL "android")
    find_package(CURL REQUIRED)
    set(glue ${ANDROID_NDK}/sources/android/native_app_glue)
    enable_language(C)
    include_directories(SYSTEM ${glue})
    list(APPEND PLATFORM_SOURCES ${glue}/android_native_app_glue.c
        ${CMAKE_CURRENT_LIST_DIR}/system/android.cpp ${CMAKE_CURRENT_LIST_DIR}/system/android.h
        ${CMAKE_CURRENT_LIST_DIR}/system/android_keyboard.cpp ${CMAKE_CURRENT_LIST_DIR}/system/android_keyboard.h)
    # Der Einstieg liegt in main_android.cpp und ruft danach den von Android auf
    set_source_files_properties(${glue}/android_native_app_glue.c PROPERTIES
        COMPILE_DEFINITIONS ANativeActivity_onCreate=tagwerk_glue_onCreate COMPILE_OPTIONS -Wno-unused-parameter)
    set(PLATFORM_LIBRARIES CURL::libcurl android log EGL GLESv3 aaudio jnigraphics)
endif()

foreach(aufgabe camera http images secrets sound)
    set(datei ${CMAKE_CURRENT_LIST_DIR}/${aufgabe}/none.cpp)
    foreach(endung mm cpp)
        if(EXISTS ${CMAKE_CURRENT_LIST_DIR}/${aufgabe}/${TAGWERK_PLATFORM}.${endung})
            set(datei ${CMAKE_CURRENT_LIST_DIR}/${aufgabe}/${TAGWERK_PLATFORM}.${endung})
        endif()
    endforeach()
    if(datei MATCHES "mm$")
        set_source_files_properties(${datei} PROPERTIES COMPILE_OPTIONS -fobjc-arc)
    endif()
    list(APPEND PLATFORM_SOURCES ${datei})
    file(RELATIVE_PATH name ${CMAKE_CURRENT_LIST_DIR} ${datei})
    message(STATUS "Plattform ${TAGWERK_PLATFORM}: ${name}")
endforeach()
