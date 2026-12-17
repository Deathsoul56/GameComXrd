# QtTest suites of the frontend. Each one links the base library (no window, no emulated machine) and runs headless:
#   QT_QPA_PLATFORM=offscreen ctest -R app_
function(gamecom_add_app_test name)
    add_executable(${name} ${ARGN})
    target_link_libraries(${name} PRIVATE gamecom_app_base Qt6::Test Qt6::Widgets)
    if(GAMECOM_STATIC)
        target_link_options(${name} PRIVATE -static)
        qt_import_plugins(${name} NO_DEFAULT INCLUDE Qt6::QOffscreenIntegrationPlugin)
    endif()
    add_test(NAME app_${name} COMMAND ${name})
    set_tests_properties(app_${name} PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
endfunction()

# --- base tests (owned by the main thread of work) ---
gamecom_add_app_test(save_tests SaveTests.cpp)
gamecom_add_app_test(input_tests InputTests.cpp)
gamecom_add_app_test(settings_core_tests SettingsCoreTests.cpp)

# --- library tests (added by the library task) ---
gamecom_add_app_test(library_tests LibraryTests.cpp)
# The page itself lives in the executable's sources; the test builds it too, to drive it headless.
target_sources(library_tests PRIVATE ../src/LibraryPage.cpp ../src/LibraryPage.h)

# --- settings dialog tests (added by the settings task) ---
gamecom_add_app_test(settings_dialog_tests SettingsDialogTests.cpp)
# The dialog lives in gamecom_settings_ui; the themed icons, the audio device list and the theme names in the executable's sources.
target_sources(settings_dialog_tests PRIVATE ../src/Icons.cpp ../src/BindingIcons.cpp ../src/Theme.cpp ../src/AudioOutput.cpp ../src/resources/resources.qrc)
target_link_libraries(settings_dialog_tests PRIVATE gamecom_settings_ui Qt6::Svg)

# --- modem tests: the virtual modem against a local TCP server ---
gamecom_add_app_test(modem_tests ModemBridgeTests.cpp)
target_sources(modem_tests PRIVATE ../src/ModemBridge.cpp ../src/ModemBridge.h)
target_link_libraries(modem_tests PRIVATE gamecom_core Qt6::Network)

# --- on-screen display tests ---
gamecom_add_app_test(osd_overlay_tests OsdOverlayTests.cpp)
target_sources(osd_overlay_tests PRIVATE ../src/OsdOverlay.cpp ../src/OsdOverlay.h)
