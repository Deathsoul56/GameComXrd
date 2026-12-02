add_executable(gamecom-cli main.cpp)
target_link_libraries(gamecom-cli PRIVATE gamecom_core)
set_target_properties(gamecom-cli PROPERTIES OUTPUT_NAME "gamecom-cli")
if(WIN32 AND CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
    # No MSYS2 DLLs next to the exe: it should run from any shell.
    target_link_options(gamecom-cli PRIVATE -static)
endif()
