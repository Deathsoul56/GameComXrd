cmake_minimum_required(VERSION 3.25)
project(GameComXrd VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

option(GAMECOM_BUILD_APP "Build the Qt 6 frontend" ON)
set(GAMECOM_SPLIT "20000" CACHE STRING "Verilator --output-split-cfuncs size (small values help profiling)")
option(GAMECOM_BUILD_TESTS "Build the core test suite" ON)
set(GAMECOM_MODEL_FLAGS "" CACHE STRING "Extra compile flags for the Verilated model (e.g. -march=x86-64-v3)")
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tools/gamecom.profdata")
    set(_gamecom_pgo_default USE)
else()
    set(_gamecom_pgo_default OFF)
endif()
set(GAMECOM_PGO "${_gamecom_pgo_default}" CACHE STRING "Profile-guided optimisation of the model: OFF, GENERATE or USE (USE by default when tools/gamecom.profdata exists)")
set(GAMECOM_PGO_FILE "${CMAKE_CURRENT_SOURCE_DIR}/tools/gamecom.profdata" CACHE FILEPATH "Merged clang profile used when GAMECOM_PGO=USE")

# ---------------------------------------------------------------------------
# Verilator toolchain
# ---------------------------------------------------------------------------
if(WIN32)
    if(NOT DEFINED VERILATOR_ROOT)
        # Derive the MSYS2 prefix from the compiler (C:/msys64/clang64/bin/...).
        get_filename_component(_cc_dir "${CMAKE_CXX_COMPILER}" DIRECTORY)
        get_filename_component(_msys_prefix "${_cc_dir}" DIRECTORY)
        set(VERILATOR_ROOT "${_msys_prefix}/share/verilator" CACHE PATH
            "Verilator share directory")
    endif()
    if(NOT DEFINED VERILATOR_BIN)
        set(VERILATOR_BIN "${_msys_prefix}/bin/verilator_bin.exe" CACHE FILEPATH
            "verilator_bin executable")
    endif()
else()
    find_program(VERILATOR_BIN NAMES verilator_bin REQUIRED)
    if(NOT DEFINED VERILATOR_ROOT)
        execute_process(COMMAND ${VERILATOR_BIN} --getenv VERILATOR_ROOT
            OUTPUT_VARIABLE VERILATOR_ROOT OUTPUT_STRIP_TRAILING_WHITESPACE)
    endif()
endif()

if(NOT EXISTS "${VERILATOR_BIN}")
    message(FATAL_ERROR "verilator_bin not found at '${VERILATOR_BIN}'")
endif()

# ---------------------------------------------------------------------------
# RTL file list (see plan_trabajo.md section 5.1)
# ---------------------------------------------------------------------------
set(GAMECOM_RTL
    rtl/gamecom.v
    rtl/gamecom_audio_output.v
    rtl/gamecom_cart_cfg.v
    rtl/gamecom_cheat_engine.sv
    rtl/gamecom_cheat_loader.sv
    rtl/gamecom_input.v
    rtl/gamecom_keys.v
    rtl/gamecom_slot_policy.v
    rtl/gamecom_status.v
    rtl/gamecom_touch.v
    rtl/gamecom_video.v
    rtl/sm8521.v
    rtl/sm8521_boot_rom.v
    rtl/Mem/cache_ram.v
)

# ---------------------------------------------------------------------------
# Generated RTL support files
# ---------------------------------------------------------------------------
# The STOP-screen logo is embedded in the model as a localparam so the
# executable does not depend on the working directory.
set(GAMECOM_RTL_GEN_DIR "${CMAKE_BINARY_DIR}/rtl_gen")
file(STRINGS "${CMAKE_CURRENT_SOURCE_DIR}/rtl/gamecom_stop_logo.hex" _logo_lines)
set(_logo_bytes "")
foreach(_line IN LISTS _logo_lines)
    string(REGEX REPLACE "//.*$" "" _line "${_line}")
    string(STRIP "${_line}" _line)
    if(NOT _line STREQUAL "")
        string(REPLACE " " ";" _line_bytes "${_line}")
        list(APPEND _logo_bytes ${_line_bytes})
    endif()
endforeach()
list(LENGTH _logo_bytes _logo_len)
if(NOT _logo_len EQUAL 3072)
    message(FATAL_ERROR "gamecom_stop_logo.hex must hold 3072 bytes, found ${_logo_len}")
endif()
list(REVERSE _logo_bytes)
string(REPLACE ";" "" _logo_hex "${_logo_bytes}")
file(WRITE "${GAMECOM_RTL_GEN_DIR}/gamecom_stop_logo_data.vh"
     "localparam [24575:0] LOGO_DATA = 24576'h${_logo_hex};\n")

# Identifies the translated model so savestates can refuse to load into a
# different build.
set(_model_files ${GAMECOM_RTL} sim/gamecom_sim.sv rtl/gamecom_stop_logo.hex
    rtl/sm8521_decode.v rtl/sm8521_gp_store.v rtl/sm8521_sound.v rtl/sm8521_timers.v)
set(_model_blob "")
foreach(_f IN LISTS _model_files)
    file(SHA256 "${CMAKE_CURRENT_SOURCE_DIR}/${_f}" _h)
    string(APPEND _model_blob "${_h}")
endforeach()
string(SHA256 GAMECOM_MODEL_ID "${_model_blob}")
string(SUBSTRING "${GAMECOM_MODEL_ID}" 0 16 GAMECOM_MODEL_ID)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${GAMECOM_RTL})
set(GAMECOM_TOP gamecom_sim)
set(GAMECOM_SIM sim/gamecom_sim.sv)
set(GAMECOM_GEN_DIR "${CMAKE_BINARY_DIR}/verilated")
# Verilator writes into a scratch folder and only files whose content changed replace the ones in
# the real one, so re-running CMake does not make Ninja rebuild an unchanged model.
set(GAMECOM_GEN_TMP "${CMAKE_BINARY_DIR}/verilated_tmp")
file(REMOVE_RECURSE "${GAMECOM_GEN_TMP}")

set(GAMECOM_RTL_ABS)
foreach(f ${GAMECOM_RTL})
    list(APPEND GAMECOM_RTL_ABS "${CMAKE_CURRENT_SOURCE_DIR}/${f}")
endforeach()

# Verilator's mingw build ships with a 1 MB stack and needs much more to
# elaborate sm8521.v.  Build a small helper, use it to raise the stack reserve
# of a local copy of verilator_bin.exe, and run that copy.
set(GAMECOM_LAUNCHER "${CMAKE_BINARY_DIR}/stack_launcher${CMAKE_EXECUTABLE_SUFFIX}")
execute_process(
    COMMAND "${CMAKE_C_COMPILER}" "${CMAKE_CURRENT_SOURCE_DIR}/tools/stack_launcher.c"
        -O2 -o "${GAMECOM_LAUNCHER}"
    RESULT_VARIABLE GAMECOM_LAUNCHER_RESULT
    OUTPUT_VARIABLE GAMECOM_LAUNCHER_LOG
    ERROR_VARIABLE GAMECOM_LAUNCHER_LOG
)
if(NOT GAMECOM_LAUNCHER_RESULT EQUAL 0)
    message(FATAL_ERROR "Cannot build the Verilator launcher:\n${GAMECOM_LAUNCHER_LOG}")
endif()

if(WIN32)
    set(GAMECOM_VERILATOR_EXE "${CMAKE_BINARY_DIR}/verilator_bin.exe")
    execute_process(
        COMMAND "${GAMECOM_LAUNCHER}" --patch "${VERILATOR_BIN}"
            "${GAMECOM_VERILATOR_EXE}" 536870912
        RESULT_VARIABLE GAMECOM_PATCH_RESULT
        OUTPUT_VARIABLE GAMECOM_PATCH_LOG
        ERROR_VARIABLE GAMECOM_PATCH_LOG
    )
    if(NOT GAMECOM_PATCH_RESULT EQUAL 0)
        message(FATAL_ERROR "Cannot prepare verilator_bin:\n${GAMECOM_PATCH_LOG}")
    endif()
    set(GAMECOM_VERILATOR_CMD "${GAMECOM_VERILATOR_EXE}")
else()
    set(GAMECOM_VERILATOR_CMD "${GAMECOM_LAUNCHER};${VERILATOR_BIN}")
endif()

set(ENV{VERILATOR_ROOT} "${VERILATOR_ROOT}")

execute_process(
    COMMAND ${GAMECOM_VERILATOR_CMD}
        --cc
        --Mdir "${GAMECOM_GEN_TMP}"
        --prefix VGameCom
        --top-module ${GAMECOM_TOP}
        -O3
        -DSYNTHESIS
        -I${GAMECOM_RTL_GEN_DIR}
        -Wno-fatal
        --x-assign fast
        --x-initial fast
        --no-timing
        --savable
        --output-split 20000
        --output-split-cfuncs ${GAMECOM_SPLIT}
        "${CMAKE_CURRENT_SOURCE_DIR}/${GAMECOM_SIM}"
        ${GAMECOM_RTL_ABS}
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
    RESULT_VARIABLE GAMECOM_VERILATOR_RESULT
    OUTPUT_VARIABLE GAMECOM_VERILATOR_LOG
    ERROR_VARIABLE GAMECOM_VERILATOR_LOG
)
if(NOT GAMECOM_VERILATOR_RESULT EQUAL 0)
    message(FATAL_ERROR "Verilator failed (${GAMECOM_VERILATOR_RESULT}):\n${GAMECOM_VERILATOR_LOG}")
endif()

file(MAKE_DIRECTORY "${GAMECOM_GEN_DIR}")
file(GLOB _gen_new RELATIVE "${GAMECOM_GEN_TMP}" "${GAMECOM_GEN_TMP}/*")
file(GLOB _gen_old RELATIVE "${GAMECOM_GEN_DIR}" "${GAMECOM_GEN_DIR}/*")
foreach(_f IN LISTS _gen_old)
    if(NOT _f IN_LIST _gen_new)
        file(REMOVE "${GAMECOM_GEN_DIR}/${_f}")
    endif()
endforeach()
foreach(_f IN LISTS _gen_new)
    file(COPY_FILE "${GAMECOM_GEN_TMP}/${_f}" "${GAMECOM_GEN_DIR}/${_f}" ONLY_IF_DIFFERENT)
endforeach()
file(REMOVE_RECURSE "${GAMECOM_GEN_TMP}")

file(GLOB GAMECOM_GEN_SOURCES CONFIGURE_DEPENDS "${GAMECOM_GEN_DIR}/*.cpp")

# The Verilator runtime itself (verilated.cpp, verilated_threads.cpp) is not
# part of the generated sources, so build it as its own static library.
add_library(verilated_runtime STATIC
    "${VERILATOR_ROOT}/include/verilated.cpp"
    "${VERILATOR_ROOT}/include/verilated_save.cpp"
    "${VERILATOR_ROOT}/include/verilated_threads.cpp"
)
target_include_directories(verilated_runtime PUBLIC
    "${VERILATOR_ROOT}/include"
    "${VERILATOR_ROOT}/include/vltstd"
)
# On Windows weak symbols are not available, so the legacy sc_time_stamp()
# hook must be replaced by the VerilatedContext-based time source.
target_compile_definitions(verilated_runtime PUBLIC VL_TIME_CONTEXT)
if(CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
    target_compile_options(verilated_runtime PRIVATE -O3)
endif()

add_library(gamecom_verilated STATIC ${GAMECOM_GEN_SOURCES})
target_include_directories(gamecom_verilated PUBLIC
    "${GAMECOM_GEN_DIR}"
    "${VERILATOR_ROOT}/include"
    "${VERILATOR_ROOT}/include/vltstd"
)
if(CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
    target_compile_options(gamecom_verilated PRIVATE -O3 -fno-strict-aliasing ${GAMECOM_MODEL_FLAGS})
    if(GAMECOM_PGO STREQUAL "GENERATE")
        target_compile_options(gamecom_verilated PRIVATE -fprofile-instr-generate)
        target_link_options(gamecom_verilated PUBLIC -fprofile-instr-generate)
    elseif(GAMECOM_PGO STREQUAL "USE")
        target_compile_options(gamecom_verilated PRIVATE
            -fprofile-instr-use=${GAMECOM_PGO_FILE} -Wno-profile-instr-out-of-date -Wno-profile-instr-unprofiled)
    endif()
endif()
target_link_libraries(gamecom_verilated PUBLIC verilated_runtime ${CMAKE_DL_LIBS})
if(NOT WIN32)
    target_link_libraries(gamecom_verilated PUBLIC pthread)
endif()

enable_testing()
add_subdirectory(core)
add_subdirectory(cli)

if(GAMECOM_BUILD_APP)
    add_subdirectory(app)
endif()

if(GAMECOM_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()
