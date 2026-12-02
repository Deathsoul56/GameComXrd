add_library(gamecom_core STATIC
    GameComCore.cpp
    Serial.cpp
)

target_include_directories(gamecom_core PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}"
)

target_compile_definitions(gamecom_core PRIVATE
    GAMECOM_MODEL_ID="${GAMECOM_MODEL_ID}"
)

target_link_libraries(gamecom_core PUBLIC gamecom_verilated)

if(CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
    target_compile_options(gamecom_core PRIVATE -O3)
endif()
