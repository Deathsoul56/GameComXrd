# The Qt 6 frontend. On Windows the default build is one executable: Qt (MSYS2 package
# mingw-w64-clang-x86_64-qt6-static), SDL3 and the C++ runtime are linked statically.
# -DGAMECOM_STATIC=OFF uses the shared libraries instead.
if(WIN32)
    enable_language(RC) # the exe icon
endif()

set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)

option(GAMECOM_STATIC "Link Qt, SDL3 and the C++ runtime statically" ${WIN32})
if(GAMECOM_STATIC)
    get_filename_component(toolchainPrefix "${CMAKE_CXX_COMPILER}/../.." ABSOLUTE)
    list(PREPEND CMAKE_PREFIX_PATH "${toolchainPrefix}/qt6-static")
    # Qt's own dependencies (freetype, harfbuzz, png, ...) are found as .a files, not as DLL import libraries.
    set(CMAKE_FIND_LIBRARY_SUFFIXES .a)
    set(CMAKE_IMPORT_LIBRARY_SUFFIX .a) # harfbuzz's CMake package builds its path from this
    set(GAMECOM_SDL3 SDL3::SDL3-static)
    # FreeType and HarfBuzz, used by static Qt, need these but their CMake packages do not list them.
    find_library(BROTLI_DEC_LIB brotlidec REQUIRED)
    find_library(BROTLI_COMMON_LIB brotlicommon REQUIRED)
    find_library(BZIP2_LIB bz2 REQUIRED)
    find_library(GRAPHITE2_LIB graphite2 REQUIRED)
    set(GAMECOM_STATIC_LIBS ${BROTLI_DEC_LIB} ${BROTLI_COMMON_LIB} ${BZIP2_LIB} ${GRAPHITE2_LIB} rpcrt4 usp10)
else()
    set(GAMECOM_SDL3 SDL3::SDL3)
endif()

find_package(Qt6 REQUIRED COMPONENTS Widgets Svg Network Test)
find_package(SDL3 REQUIRED CONFIG)
find_package(ZLIB REQUIRED)
find_package(Threads REQUIRED)

# Settings, input bindings, saves and the library: no dependency on the window or on the emulated machine.
add_library(gamecom_app_base STATIC
    src/PadButton.h
    src/SystemInfo.cpp
    src/SystemInfo.h
    src/InputBinding.cpp
    src/InputBinding.h
    src/InputConfig.cpp
    src/InputConfig.h
    src/InputManager.cpp
    src/InputManager.h
    src/AppSettings.cpp
    src/AppSettings.h
    src/AppPaths.cpp
    src/AppPaths.h
    src/Shortcuts.cpp
    src/Shortcuts.h
    src/GameSaves.cpp
    src/GameSaves.h
    src/StateFile.cpp
    src/StateFile.h
    src/ZipRead.cpp
    src/ZipRead.h
    src/Library.cpp
    src/Library.h
    src/RomInfo.cpp
    src/RomInfo.h
    src/DisplayLayout.cpp
    src/DisplayLayout.h
)
target_include_directories(gamecom_app_base PUBLIC src)
target_link_libraries(gamecom_app_base PUBLIC Qt6::Gui ZLIB::ZLIB ${GAMECOM_SDL3} ${GAMECOM_STATIC_LIBS})

# The Options dialog and its pages. Icons, BindingIcons, Theme and AudioOutput stay with the executable (and with each
# test that links this library, which adds them with target_sources).
add_library(gamecom_settings_ui STATIC
    src/SettingsDialog.cpp
    src/SettingsDialog.h
    src/GeneralPage.cpp
    src/GeneralPage.h
    src/DisplayPage.cpp
    src/DisplayPage.h
    src/SoundPage.cpp
    src/SoundPage.h
    src/EmulationPage.cpp
    src/EmulationPage.h
    src/FilesPage.cpp
    src/FilesPage.h
    src/ShortcutsPage.cpp
    src/ShortcutsPage.h
    src/ControllersPage.cpp
    src/ControllersPage.h
    src/ControllerDiagram.cpp
    src/ControllerDiagram.h
    src/FormAlign.h
)
target_link_libraries(gamecom_settings_ui PUBLIC gamecom_app_base Qt6::Widgets)

add_executable(gamecomxrd
    src/main.cpp
    src/MainWindow.cpp
    src/MainWindow.h
    src/GameComHost.cpp
    src/GameComHost.h
    src/EmuThread.cpp
    src/ModemBridge.cpp
    src/ModemBridge.h
    src/EmuThread.h
    src/AudioOutput.cpp
    src/AudioOutput.h
    src/VideoWidget.cpp
    src/VideoWidget.h
    src/OsdOverlay.cpp
    src/OsdOverlay.h
    src/Theme.cpp
    src/Theme.h
    src/Icons.cpp
    src/Icons.h
    src/BindingIcons.cpp
    src/BindingIcons.h
    src/LibraryPage.cpp
    src/LibraryPage.h
    src/StatePreviewDialog.cpp
    src/StatePreviewDialog.h
    src/resources/resources.qrc
)
target_compile_definitions(gamecomxrd PRIVATE GAMECOMXRD_VERSION="${PROJECT_VERSION}")
if(WIN32)
    configure_file(src/resources/gamecomxrd.rc.in "${CMAKE_CURRENT_BINARY_DIR}/gamecomxrd.rc" @ONLY)
    target_sources(gamecomxrd PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/gamecomxrd.rc")
    set_target_properties(gamecomxrd PROPERTIES WIN32_EXECUTABLE ON) # no console window
endif()
target_link_libraries(gamecomxrd PRIVATE Qt6::Network gamecom_settings_ui gamecom_app_base gamecom_core Qt6::Widgets Qt6::Svg ${GAMECOM_SDL3} Threads::Threads)

if(GAMECOM_STATIC)
    target_link_options(gamecomxrd PRIVATE -static $<$<CONFIG:Release>:-s>)
    # Static Qt links its plugins into the exe; take only the ones used.
    qt_import_plugins(gamecomxrd NO_DEFAULT INCLUDE Qt6::QWindowsIntegrationPlugin Qt6::QModernWindowsStylePlugin Qt6::QSvgPlugin)
endif()

if(GAMECOM_BUILD_TESTS)
    add_subdirectory(tests)
endif()
