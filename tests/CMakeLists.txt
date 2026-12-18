add_executable(core_tests core_tests.cpp)
target_link_libraries(core_tests PRIVATE gamecom_core)

# The native machine's instruction trace, to compare with the RTL's (see docs/FAST_CORE.md).
add_executable(fast_trace fast_trace.cpp)
target_link_libraries(fast_trace PRIVATE gamecom_fast)

# Pixel comparator used by tools/reference_compare.ps1 against the 1998 reference emulator.
add_executable(reference_compare reference_compare.cpp)

# Opt-in because the reference is a proprietary GUI program, not a headless or redistributable test fixture.
set(GAMECOM_REFERENCE_ROOT "" CACHE PATH "Folder with the 1998 GAMECOM.EXE and its kernel, for the comparison test")
if(WIN32 AND GAMECOM_REFERENCE_ROOT)
    find_program(GAMECOM_POWERSHELL NAMES pwsh powershell REQUIRED)
    add_test(NAME reference_old_emulator
             COMMAND "${GAMECOM_POWERSHELL}" -NoProfile -File "${CMAKE_SOURCE_DIR}/tools/reference_compare.ps1"
                     -OldRoot "${GAMECOM_REFERENCE_ROOT}" -Scene all)
    set_tests_properties(reference_old_emulator PROPERTIES TIMEOUT 900 LABELS reference)
endif()

# Fast checks need no copyrighted files; the slow ones skip themselves when the
# BIOS or ROM folder is missing.
add_test(NAME core_fast COMMAND core_tests --fast
         WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
add_test(NAME core_full COMMAND core_tests
         WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
set_tests_properties(core_full PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 900)
set_tests_properties(core_fast PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 120)

if(WIN32 AND CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
    target_link_options(core_tests PRIVATE -static)
    target_link_options(reference_compare PRIVATE -static)
    target_link_options(fast_trace PRIVATE -static)
endif()
