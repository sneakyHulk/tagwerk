# Sucht je Ordner die Datei für TAGWERK_SYSTEM aus, sonst none.cpp. Ergebnis: SYSTEM_SOURCES und SYSTEM_LIBRARIES.
set(SYSTEM_SOURCES)
set(SYSTEM_LIBRARIES)
if(TAGWERK_SYSTEM STREQUAL "mac")
    enable_language(OBJCXX)
    set(CMAKE_OBJCXX_STANDARD 20)
    set(SYSTEM_LIBRARIES "-framework AppKit" "-framework Security" "-framework AVFoundation" "-framework CoreMedia"
        "-framework CoreVideo" "-framework Vision" "-framework ImageIO" "-framework CoreGraphics" "-framework Foundation")
elseif(TAGWERK_SYSTEM STREQUAL "android")
    find_package(CURL REQUIRED)
    set(glue ${ANDROID_NDK}/sources/android/native_app_glue)
    enable_language(C)
    include_directories(SYSTEM ${glue})
    list(APPEND SYSTEM_SOURCES ${glue}/android_native_app_glue.c
        ${CMAKE_CURRENT_LIST_DIR}/android/android.cpp ${CMAKE_CURRENT_LIST_DIR}/android/android.h
        ${CMAKE_CURRENT_LIST_DIR}/android/android_keyboard.cpp ${CMAKE_CURRENT_LIST_DIR}/android/android_keyboard.h)
    # Der Einstieg liegt in main_android.cpp und ruft danach den von Android auf
    set_source_files_properties(${glue}/android_native_app_glue.c PROPERTIES
        COMPILE_DEFINITIONS ANativeActivity_onCreate=tagwerk_glue_onCreate COMPILE_OPTIONS -Wno-unused-parameter)
    set_source_files_properties(${CMAKE_CURRENT_LIST_DIR}/camera/android.cpp PROPERTIES COMPILE_OPTIONS -O2) # rechnet jedes Kamerabild um
    set(SYSTEM_LIBRARIES CURL::libcurl android log EGL GLESv3 aaudio jnigraphics camera2ndk mediandk)
endif()

foreach(aufgabe camera http images secrets sound text)
    set(datei ${CMAKE_CURRENT_LIST_DIR}/${aufgabe}/none.cpp)
    foreach(endung mm cpp)
        if(EXISTS ${CMAKE_CURRENT_LIST_DIR}/${aufgabe}/${TAGWERK_SYSTEM}.${endung})
            set(datei ${CMAKE_CURRENT_LIST_DIR}/${aufgabe}/${TAGWERK_SYSTEM}.${endung})
        endif()
    endforeach()
    if(datei MATCHES "mm$")
        set_source_files_properties(${datei} PROPERTIES COMPILE_OPTIONS "-fobjc-arc;-O2") # -O2: camera rechnet jedes Kamerabild um
    endif()
    list(APPEND SYSTEM_SOURCES ${datei})
    file(RELATIVE_PATH name ${CMAKE_CURRENT_LIST_DIR} ${datei})
    message(STATUS "System ${TAGWERK_SYSTEM}: ${name}")
endforeach()
