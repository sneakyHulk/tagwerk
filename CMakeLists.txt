cmake_minimum_required(VERSION 3.25)

# vcpkg finden, ohne dass in CLion oder im Terminal etwas eingestellt werden muss.
if(NOT DEFINED CMAKE_TOOLCHAIN_FILE)
    foreach(root "$ENV{VCPKG_ROOT}" "$ENV{HOME}/.vcpkg/vcpkg" "$ENV{HOME}/vcpkg")
        if(root AND EXISTS "${root}/scripts/buildsystems/vcpkg.cmake")
            set(CMAKE_TOOLCHAIN_FILE "${root}/scripts/buildsystems/vcpkg.cmake" CACHE FILEPATH "")
            break()
        endif()
    endforeach()
endif()

project(tagwerk LANGUAGES CXX)

# Die Toolchain wirkt nur beim ersten Konfigurieren eines Build-Ordners.
if(NOT DEFINED VCPKG_TARGET_TRIPLET)
    message(FATAL_ERROR "vcpkg ist in diesem Build-Ordner nicht aktiv. In CLion: Tools > CMake > "
        "Reset Cache and Reload Project. Im Terminal: cmake --fresh. "
        "Liegt vcpkg woanders als in ~/.vcpkg/vcpkg oder ~/vcpkg, bitte VCPKG_ROOT setzen.")
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

find_package(imgui CONFIG REQUIRED)
find_package(nlohmann_json CONFIG REQUIRED)
if(NOT ANDROID)
    find_package(glfw3 CONFIG REQUIRED)
    find_package(OpenGL REQUIRED)
endif()
find_package(ZLIB REQUIRED)

add_library(tagwerk_kern STATIC
    src/core.cpp include/core.h
    src/recipes.cpp include/recipes.h
    src/scan.cpp include/scan.h
    src/receipt.cpp include/receipt.h
    src/mensa.cpp include/mensa.h
    src/log.cpp include/log.h
    src/lidl.cpp include/lidl.h
    src/nutrition.cpp include/nutrition.h
    src/pictures.cpp include/pictures.h
    src/sync.cpp include/sync.h include/http.h
    src/cloud/cloud.cpp src/cloud/cloud.h src/cloud/pocketbase.cpp src/entries.h
    src/zip.cpp include/zip.h
    src/uuid.cpp include/uuid.h
    src/versions/versions.cpp src/versions/v2.cpp src/versions/steps.h include/versions.h
    src/download.cpp include/download.h
    src/platform.cpp include/platform.h include/camera.h include/sound.h)
target_include_directories(tagwerk_kern PUBLIC include)
target_link_libraries(tagwerk_kern PRIVATE nlohmann_json::nlohmann_json ZLIB::ZLIB)
if(ANDROID)
    target_link_libraries(tagwerk_kern PRIVATE log)
endif()
target_compile_options(tagwerk_kern PRIVATE -Wall -Wextra)

# Was vom System abhängt, liegt in src/platform: ein Ordner je Aufgabe, darin eine Datei je System.
if(DEFINED TAGWERK_PLATFORM)
    message(STATUS "Plattform: ${TAGWERK_PLATFORM}") # von Hand gewählt, zum Beispiel none zum Testen
elseif(APPLE)
    set(TAGWERK_PLATFORM mac)
elseif(ANDROID)
    set(TAGWERK_PLATFORM android)
else()
    set(TAGWERK_PLATFORM none)
endif()
include(src/platform/providers.cmake)

set(APP_SOURCES
    src/ui.cpp include/ui.h include/flow.h
    src/figures.cpp include/figures.h
    src/flowchart.cpp include/flowchart.h
    src/style.cpp include/style.h
    ${PLATFORM_SOURCES})

if(ANDROID)
    # Android lädt die App als Bibliothek. Fenster und Finger: main_android.cpp
    add_library(tagwerk SHARED main_android.cpp src/touch.cpp include/touch.h ${APP_SOURCES})
    target_link_libraries(tagwerk PRIVATE tagwerk_kern imgui::imgui ${PLATFORM_LIBRARIES})
else()
    add_executable(tagwerk main.cpp ${APP_SOURCES})
    target_link_libraries(tagwerk PRIVATE tagwerk_kern imgui::imgui glfw OpenGL::GL ${PLATFORM_LIBRARIES})
    target_compile_definitions(tagwerk PRIVATE GL_SILENCE_DEPRECATION TAGWERK_DATA_DIR="${CMAKE_SOURCE_DIR}/data")
endif()
target_compile_options(tagwerk PRIVATE -Wall -Wextra)
if(APPLE)
    include(packaging/mac/mac.cmake)
    include(packaging/android/android.cmake)
endif()

enable_testing()
add_executable(tagwerk_test src/test.cpp)
target_link_libraries(tagwerk_test PRIVATE tagwerk_kern nlohmann_json::nlohmann_json)
add_test(NAME kern COMMAND tagwerk_test)
