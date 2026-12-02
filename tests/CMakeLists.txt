add_executable(core_tests core_tests.cpp)
target_link_libraries(core_tests PRIVATE gamecom_core)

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
endif()
