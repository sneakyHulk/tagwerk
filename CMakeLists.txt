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
find_package(ZXing CONFIG REQUIRED)
find_package(GTSAM CONFIG REQUIRED) # schätzt, wohin sich der Barcode bewegt
# Immer die schnelle Fassung, die zum Debuggen rechnet viel zu langsam für jedes Kamerabild
set_target_properties(gtsam metis cephes-gtsam PROPERTIES MAP_IMPORTED_CONFIG_DEBUG Release)
set_source_files_properties(src/motion_graph.cpp PROPERTIES COMPILE_DEFINITIONS NDEBUG)
find_package(FFMPEG REQUIRED) # speichert die Videos
find_package(RPP CONFIG REQUIRED) # verteilt die Kamerabilder
# Auch beim Entwickeln die schnelle Fassung: Die andere braucht je Kamerabild zwölfmal so lange
set_target_properties(ZXing::ZXing PROPERTIES MAP_IMPORTED_CONFIG_DEBUG Release)

# Was vom System abhängt, hat einen Header und einen Ordner: include/camera.h, dazu src/camera/mac.mm, android.cpp und
# none.cpp für alle anderen. Ebenso http, images, secrets, sound und text.
if(DEFINED TAGWERK_SYSTEM)
    message(STATUS "System: ${TAGWERK_SYSTEM}") # von Hand gewählt, zum Beispiel none zum Testen
elseif(APPLE)
    set(TAGWERK_SYSTEM mac)
elseif(ANDROID)
    set(TAGWERK_SYSTEM android)
else()
    set(TAGWERK_SYSTEM none)
endif()
include(src/systems.cmake)

add_library(tagwerk_kern STATIC
    src/core.cpp include/core.h
    src/recipes.cpp include/recipes.h
    src/product.cpp include/product.h
    src/barcode.cpp include/barcode.h src/motion_graph.cpp include/motion_graph.h
    src/nutrition_reader.cpp include/nutrition_reader.h include/text.h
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
    include/camera.h include/camera_devices.h include/sound.h include/secrets.h src/images.cpp include/images.h
    src/scanner/scanner.cpp include/scanner/scanner.h
    src/scanner/color.cpp include/scanner/color.h include/rules.h
    src/scanner/barcode_image_viewer.cpp include/scanner/barcode_image_viewer.h
    src/camera_image_viewer.cpp include/camera_image_viewer.h src/textures.cpp include/textures.h
    src/scanner/nutrition_image_viewer.cpp include/scanner/nutrition_image_viewer.h
    src/scanner/main_page.cpp include/scanner/main_page.h
    src/scanner/camera_page.cpp include/scanner/camera_page.h
    src/scanner/barcode_page.cpp include/scanner/barcode_page.h
    src/scanner/nutrition_page.cpp include/scanner/nutrition_page.h
    src/scanner/save.cpp include/scanner/save.h
    src/video.cpp include/video.h
    ${SYSTEM_SOURCES})
target_include_directories(tagwerk_kern PUBLIC include)
target_include_directories(tagwerk_kern SYSTEM PRIVATE ${FFMPEG_INCLUDE_DIRS})
target_link_directories(tagwerk_kern PUBLIC ${FFMPEG_LIBRARY_DIRS})
target_link_libraries(tagwerk_kern PUBLIC RPP::rpp imgui::imgui ${SYSTEM_LIBRARIES} PRIVATE nlohmann_json::nlohmann_json ZLIB::ZLIB ZXing::ZXing gtsam ${FFMPEG_LIBRARIES})
if(ANDROID)
    target_link_libraries(tagwerk_kern PRIVATE log GLESv3)
else()
    target_link_libraries(tagwerk_kern PRIVATE glfw OpenGL::GL)
    target_compile_definitions(tagwerk_kern PRIVATE GL_SILENCE_DEPRECATION)
    if(APPLE) # die Teile von FFmpeg brauchen sich gegenseitig und stehen darum zweimal da
        target_link_options(tagwerk_kern INTERFACE LINKER:-no_warn_duplicate_libraries)
    endif()
endif()
# std::atomic_load und so weiter für std::shared_ptr gelten als veraltet, den Ersatz gibt es auf Mac und Android noch nicht
target_compile_options(tagwerk_kern PUBLIC -Wno-deprecated-declarations PRIVATE -Wall -Wextra)
# Läuft mehrmals je Sekunde über das ganze Kamerabild und wäre in einer Debug-Version sonst viel zu langsam
set_source_files_properties(src/barcode.cpp src/motion_graph.cpp src/scanner/color.cpp src/camera/android.cpp PROPERTIES COMPILE_OPTIONS -O2)

set(APP_SOURCES
    src/ui.cpp include/ui.h include/flow.h
    src/figures.cpp include/figures.h
    src/flowchart.cpp include/flowchart.h
    src/style.cpp include/style.h)

if(ANDROID)
    # Android lädt die App als Bibliothek. Fenster und Finger: main_android.cpp
    # Nur einpacken, was die App benutzt. GTSAM macht sie sonst doppelt so groß.
    add_link_options(-Wl,--gc-sections -Wl,--exclude-libs,ALL)
    add_library(tagwerk SHARED main_android.cpp src/android/android_tagwerk.cpp src/android/android_app.h
        src/touch.cpp include/touch.h ${APP_SOURCES})
    target_link_libraries(tagwerk PRIVATE tagwerk_kern imgui::imgui)
    # Zweite App: Scan-Test, zum Testen des Barcode-Lesers mit der Kamera vom Handy
    add_library(scantest SHARED main_android.cpp src/android/android_scan.cpp src/android/android_app.h
        src/touch.cpp include/touch.h src/style.cpp include/style.h)
    target_link_libraries(scantest PRIVATE tagwerk_kern imgui::imgui)
    target_compile_options(scantest PRIVATE -Wall -Wextra)
else()
    add_executable(tagwerk main.cpp ${APP_SOURCES})
    target_link_libraries(tagwerk PRIVATE tagwerk_kern imgui::imgui glfw OpenGL::GL)
    target_compile_definitions(tagwerk PRIVATE GL_SILENCE_DEPRECATION TAGWERK_DATA_DIR="${CMAKE_SOURCE_DIR}/data")
endif()
target_compile_options(tagwerk PRIVATE -Wall -Wextra)
if(APPLE)
    include(packaging/mac/mac.cmake)
    include(packaging/android/android.cmake)
endif()

enable_testing()
add_executable(tagwerk_test src/test.cpp)
target_include_directories(tagwerk_test PRIVATE ${CMAKE_SOURCE_DIR})
target_link_libraries(tagwerk_test PRIVATE tagwerk_kern nlohmann_json::nlohmann_json gtsam)
add_test(NAME kern COMMAND tagwerk_test)
# Liest alle Aufnahmen aus data/scantest noch einmal. Fehler: eine falsche Nummer
add_executable(tagwerk_test_serien src/test_serien.cpp)
target_link_libraries(tagwerk_test_serien PRIVATE tagwerk_kern nlohmann_json::nlohmann_json)
target_compile_definitions(tagwerk_test_serien PRIVATE SCANTEST_DIR="${CMAKE_SOURCE_DIR}/data/scantest")
add_test(NAME serien COMMAND tagwerk_test_serien)
