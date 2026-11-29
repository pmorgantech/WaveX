cmake_minimum_required(VERSION 3.16)
project(wavex-daisy-test)

# Only build tests if not cross-compiling
if(CMAKE_CROSSCOMPILING)
    message(STATUS "Skipping tests - cross-compiling")
    return()
endif()

find_package(Threads REQUIRED)

# Set C++ standard before adding GoogleTest. Daisy first-party code shares the
# C++17 inline-variable logging configuration with the other target and suites.
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Address/UB sanitizers, off by default so the default `make test` stays fast.
# Enable with -DWAVEX_TEST_SANITIZE=address (or =thread) to run the same test
# bodies with bounds/lifetime checking - several of the August 2026 audit
# defects were out-of-bounds reads that the existing tests executed without
# observing, because reading past a buffer produces a plausible number rather
# than a failure. `make test-asan` wires this up.
set(WAVEX_TEST_SANITIZE "" CACHE STRING "Sanitizer for host tests: address, thread, or empty")

# -fno-sanitize-recover=all matters: without it UBSan prints a diagnostic and
# carries on, so ctest still reports the test as passed.
if(WAVEX_TEST_SANITIZE)
    add_compile_options(-fsanitize=${WAVEX_TEST_SANITIZE} -fno-omit-frame-pointer
                        -fno-sanitize-recover=all -g -O1)
    add_link_options(-fsanitize=${WAVEX_TEST_SANITIZE})
    if(WAVEX_TEST_SANITIZE STREQUAL "address")
        add_compile_options(-fsanitize=undefined)
        add_link_options(-fsanitize=undefined)
    endif()
endif()

# GoogleTest is vendored as a submodule (firmware/shared/tests/_deps/googletest-src)
# and shared across all three test suites, so `make test` works offline and
# doesn't refetch on every fresh build dir.
include(FetchContent)
FetchContent_Declare(
    googletest
    SOURCE_DIR ${CMAKE_CURRENT_SOURCE_DIR}/../../shared/tests/_deps/googletest-src
)
# Prevent GoogleTest from overriding our C++ standard
set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(googletest)

include(GoogleTest)

# Warning flags for FIRST-PARTY test code only - placed after
# FetchContent_MakeAvailable(googletest) so GoogleTest's own sources, which do
# not build clean under -Wconversion, are not affected.
#
# -Wconversion is the point of this block. 1d16237 was a size_t -> uint16_t
# narrowing that silently truncated a length and returned success; the
# compiler could have said so. Kept as warnings rather than -Werror: CI
# surfaces them, and a hard failure on a toolchain bump is worse than a
# visible warning.
add_compile_options(-Wall -Wextra -Wconversion)

# GoogleTest itself is compatible with the selected project standard.
if(TARGET gtest)
    set_target_properties(gtest PROPERTIES
        CXX_STANDARD 17
        CXX_STANDARD_REQUIRED YES
    )
endif()
if(TARGET gtest_main)
    set_target_properties(gtest_main PROPERTIES
        CXX_STANDARD 17
        CXX_STANDARD_REQUIRED YES
    )
endif()

# Include directories
# Note: mocks directory must come before libDaisy to override ff.h and daisy_seed.h
include_directories(
    ${CMAKE_CURRENT_SOURCE_DIR}/mocks  # Must be first to override ff.h and daisy_seed.h
    ${CMAKE_CURRENT_SOURCE_DIR}/../src
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/audio
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/comm
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/storage
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/sequencer
    ${CMAKE_CURRENT_SOURCE_DIR}/../../shared
    ${CMAKE_CURRENT_SOURCE_DIR}/../../shared/spi_protocol
    ${CMAKE_CURRENT_SOURCE_DIR}/../../shared/uart_protocol
    ${CMAKE_CURRENT_SOURCE_DIR}/utils
    ${CMAKE_CURRENT_SOURCE_DIR}/../libs/libDaisy/src
    ${CMAKE_CURRENT_SOURCE_DIR}/../libs/DaisySP/Source
    ${CMAKE_CURRENT_SOURCE_DIR}/../libs/DaisySP/Source/Utility
)

# Test the same portable sine kernel/table used by the device.
add_library(wavex_lfo_math_host OBJECT
    ../libs/libDaisy/Drivers/CMSIS-DSP/Source/InterpolationFunctions/arm_linear_interp_q31.c
    ../libs/libDaisy/Drivers/CMSIS-DSP/Source/BasicMathFunctions/arm_dot_prod_f32.c
    ../libs/libDaisy/Drivers/CMSIS-DSP/Source/BasicMathFunctions/arm_scale_f32.c
    ../libs/libDaisy/Drivers/CMSIS-DSP/Source/StatisticsFunctions/arm_absmax_no_idx_f32.c
    ../libs/libDaisy/Drivers/CMSIS-DSP/Source/BasicMathFunctions/arm_scale_q15.c
    ../libs/libDaisy/Drivers/CMSIS-DSP/Source/BasicMathFunctions/arm_mult_q15.c
    ../libs/libDaisy/Drivers/CMSIS-DSP/Source/StatisticsFunctions/arm_absmax_no_idx_q15.c
    ../libs/libDaisy/Drivers/CMSIS-DSP/Source/SupportFunctions/arm_float_to_q15.c
    ../libs/libDaisy/Drivers/CMSIS-DSP/Source/FastMathFunctions/arm_sin_f32.c
    ../libs/libDaisy/Drivers/CMSIS-DSP/Source/CommonTables/arm_common_tables.c
)
target_include_directories(wavex_lfo_math_host SYSTEM PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/../libs/libDaisy/Drivers/CMSIS-DSP/Include
    ${CMAKE_CURRENT_SOURCE_DIR}/../libs/libDaisy/Drivers/CMSIS_5/CMSIS/Core/Include
)
target_compile_definitions(wavex_lfo_math_host PRIVATE
    __GNUC_PYTHON__ # CMSIS portable intrinsics for host-side saturating q15 scaling
    ARM_DSP_CONFIG_TABLES ARM_FAST_ALLOW_TABLES ARM_TABLE_SIN_F32
)
target_compile_options(wavex_lfo_math_host PRIVATE -w)

# ROM waveform tables, generated at build time (scripts/gen_rom_waveforms.py).
include(${CMAKE_CURRENT_SOURCE_DIR}/../../shared/cmake/rom_waveforms.cmake)
wavex_rom_waveform_source(WAVEX_ROM_WAVEFORM_SOURCE)

# Test library with WaveX source files (excluding hardware-dependent code)
# Only include components that can be tested without full hardware dependencies
add_library(wavex_test_lib STATIC
    ../src/audio/modulation_exp.cpp
    # Storage filesystem browsing (uses FatFS mock)
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/storage/fs_browse.cpp
    # FatFS mock implementation
    ${CMAKE_CURRENT_SOURCE_DIR}/mocks/fatfs_mock.cpp
    # Sampler is self-contained and testable
    # Note: audio_engine.cpp and other hardware-dependent files excluded for now
    # They require STM32 HAL headers which aren't available in host tests
    ${CMAKE_CURRENT_SOURCE_DIR}/../../shared/uart_protocol/uart_protocol.cpp
    ${WAVEX_ROM_WAVEFORM_SOURCE}
)

target_link_libraries(wavex_test_lib PUBLIC wavex_lfo_math_host)

target_include_directories(wavex_test_lib PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/../src
    ${CMAKE_CURRENT_SOURCE_DIR}/../../shared
    ${CMAKE_CURRENT_SOURCE_DIR}/../libs/libDaisy/src
    ${CMAKE_CURRENT_SOURCE_DIR}/../libs/DaisySP/Source
)

target_compile_definitions(wavex_test_lib PUBLIC
    UNIT_TEST
    DAISY_PLATFORM
)

# Link against libDaisy test library if available
if(TARGET daisy)
    target_link_libraries(wavex_test_lib PUBLIC daisy)
endif()

target_link_libraries(wavex_test_lib PUBLIC
    Threads::Threads
    GTest::gtest
)

set_target_properties(wavex_test_lib PROPERTIES
    CXX_STANDARD 17
    CXX_STANDARD_REQUIRED YES
    C_STANDARD 11
    C_STANDARD_REQUIRED YES
)

enable_testing()

# Exercise the real formatter/context guard with only the USB/IPSR boundary
# mocked. The vendor stdio bridge stays out so GoogleTest keeps its stdout.
add_executable(log_ring_context_test
    logging/log_ring_context_test.cpp
    ../src/comm/log_ring.cpp
    ../src/comm/daisy_logging.cpp)
target_include_directories(log_ring_context_test BEFORE PRIVATE logging/mocks)
target_compile_definitions(log_ring_context_test PRIVATE DAISY_PLATFORM)
target_link_libraries(log_ring_context_test PRIVATE GTest::gtest_main)
gtest_discover_tests(log_ring_context_test)

# Function to add a test executable
function(add_wavex_test test_source)
    cmake_path(GET test_source STEM test_name)

    add_executable(${test_name} ${test_source})

    if(test_name STREQUAL "raw_dsp_bench_test")
        target_compile_definitions(${test_name} PRIVATE WAVEX_RAW_DSP_BENCH=1)
    endif()

    if(test_name STREQUAL "envelope_scan_test")
        target_sources(${test_name} PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}/../../shared/spi_protocol/protocol.cpp
        )
    endif()

    # cv_group_router.hpp is header-only and HAL-free (templated over the
    # backend, no daisy_seed.h include) - safe to compile directly on host.
    if(test_name STREQUAL "cv_group_router_test")
        target_sources(${test_name} PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}/../src/cv/cv_group_router.hpp
        )
    endif()

    # output_sink.hpp is header-only and HAL-free (plain float arithmetic,
    # no daisy_seed.h include) - safe to compile directly on host.
    if(test_name STREQUAL "output_sink_test")
        target_sources(${test_name} PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}/../src/audio/output_sink.hpp
        )
    endif()

    # fade.hpp is header-only and HAL-free (plain float arithmetic over frame
    # indices, no daisy_seed.h include).
    if(test_name STREQUAL "fade_test")
        target_sources(${test_name} PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}/../src/audio/fade.hpp
        )
    endif()

    if(test_name STREQUAL "voice_filter_test")
        target_sources(${test_name} PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}/../src/audio/voice_filter.hpp
        )
    endif()

    # svf_filter.hpp is header-only and HAL-free (plain float arithmetic, no
    # daisy_seed.h include).
    if(test_name STREQUAL "svf_filter_test")
        target_sources(${test_name} PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}/../src/audio/svf_filter.hpp
        )
    endif()

    # voice_manager.hpp is header-only and HAL-free (plain int16_t*/float
    # arithmetic, no daisy_seed.h include) - safe to compile directly on host.
    if(test_name STREQUAL "voice_manager_test")
        target_sources(${test_name} PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}/../src/audio/voice_manager.hpp
        )
    endif()

    # voice.hpp is header-only and HAL-free (zone model + resolution over
    # voice_manager.hpp's VoiceTriggerParams, no daisy_seed.h include).
    if(test_name STREQUAL "voice_test")
        target_sources(${test_name} PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}/../src/audio/voice.hpp
        )
    endif()

    # sfz_import.hpp is header-only and HAL-free: parser, opcode mapper,
    # path/dedup plan and resolver table. FatFs/SDRAM wiring stays in the
    # target-only audio engine.
    if(test_name STREQUAL "sfz_import_test")
        target_sources(${test_name} PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}/../src/audio/sfz_import.hpp
        )
    endif()

    # sample_pool.hpp is header-only and HAL-free (the registry, the record
    # and its fill helper; the SDRAM arena wiring stays in the engine).
    if(test_name STREQUAL "sample_pool_test")
        target_sources(${test_name} PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}/../src/audio/sample_pool.hpp
        )
    endif()

    # voice_map.hpp is header-only and HAL-free: it maps the shared .wxv
    # document onto the engine's Voice and back, no FatFs in sight.
    if(test_name STREQUAL "voice_map_test")
        target_sources(${test_name} PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}/../src/audio/voice_map.hpp
        )
    endif()

    # linear_resampler.hpp is header-only and HAL-free (int16_t arithmetic,
    # caller-provided buffers, no daisy_seed.h and no CMSIS include).
    if(test_name STREQUAL "linear_resampler_test")
        target_sources(${test_name} PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}/../src/audio/linear_resampler.hpp
        )
    endif()

    # sequencer_scheduler.hpp (+ pattern.hpp) is header-only and HAL-free
    # (plain arithmetic, no daisy_seed.h include) - safe to compile
    # directly on host.
    if(test_name STREQUAL "sequencer_scheduler_test")
        target_sources(${test_name} PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}/../src/sequencer/pattern.hpp
            ${CMAKE_CURRENT_SOURCE_DIR}/../src/sequencer/sequencer_scheduler.hpp
        )
    endif()

    # tempo_follower.hpp is header-only and HAL-free (plain arithmetic, no
    # daisy_seed.h include) - safe to compile directly on host.
    if(test_name STREQUAL "tempo_follower_test")
        target_sources(${test_name} PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}/../src/sequencer/tempo_follower.hpp
        )
    endif()

    # sequencer_transport.hpp is header-only and HAL-free (glue over the two
    # sequencer cores + protocol.h structs, no daisy_seed.h include). It uses
    # only header-defined protocol structs, so no protocol.cpp linkage needed.
    if(test_name STREQUAL "sequencer_transport_test")
        target_sources(${test_name} PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}/../src/sequencer/sequencer_transport.hpp
        )
    endif()

    # Exercise the real cooperative loader and Pool ownership against a
    # byte-backed FatFs mock, including read/seek/EOF failure boundaries.
    if(test_name STREQUAL "bank_file_job_test")
        target_sources(${test_name} PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}/../src/storage/bank_file_job.cpp
        )
    endif()

    if(test_name STREQUAL "recording_session_test" OR test_name STREQUAL "sample_process_session_test")
        target_sources(${test_name} PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}/../src/audio/recording_session.cpp
            ${CMAKE_CURRENT_SOURCE_DIR}/../src/storage/recording_save.cpp
        )
    endif()

    if(test_name STREQUAL "sample_file_job_test" OR test_name STREQUAL "recording_save_test")
        target_sources(${test_name} PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}/../src/storage/sample_file_job.cpp
            ${CMAKE_CURRENT_SOURCE_DIR}/../src/storage/recording_save.cpp
        )
    endif()

    if(test_name STREQUAL "usb_storage_job_test")
        target_sources(${test_name} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../src/storage/usb_storage_job.cpp)
    endif()
    if(test_name STREQUAL "sample_load_job_test")
        target_sources(${test_name} PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}/../src/storage/sample_load_job.cpp
            ${CMAKE_CURRENT_SOURCE_DIR}/../src/storage/sample_file_job.cpp
        )
    endif()

    if(test_name STREQUAL "project_file_job_test")
        target_sources(${test_name} PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}/../src/storage/project_file_job.cpp
        )
    endif()

    if(test_name STREQUAL "card_cleanup_job_test")
        target_sources(${test_name} PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}/../src/storage/card_cleanup_job.cpp
        )
    endif()

    if(test_name STREQUAL "save_recovery_test")
        target_sources(${test_name} PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}/../src/storage/save_recovery.cpp
        )
    endif()

    if(test_name STREQUAL "pattern_store_test")
        target_sources(${test_name} PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}/../src/storage/pattern_store.cpp
            ${CMAKE_CURRENT_SOURCE_DIR}/mocks/log_ring_mock.cpp
        )
    endif()

    if(test_name STREQUAL "sfz_loader_test")
        target_sources(${test_name} PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}/../src/storage/sample_file_job.cpp
            ${CMAKE_CURRENT_SOURCE_DIR}/../src/storage/recording_save.cpp
            ${CMAKE_CURRENT_SOURCE_DIR}/../src/storage/bank_file_job.cpp
            ${CMAKE_CURRENT_SOURCE_DIR}/../src/storage/bank_session.cpp
            ${CMAKE_CURRENT_SOURCE_DIR}/../src/storage/pool_session.cpp
            ${CMAKE_CURRENT_SOURCE_DIR}/../src/storage/preset_session.cpp
            ${CMAKE_CURRENT_SOURCE_DIR}/../src/storage/project_file_job.cpp
            ${CMAKE_CURRENT_SOURCE_DIR}/../src/storage/project_session.cpp
            ${CMAKE_CURRENT_SOURCE_DIR}/../src/storage/project_patterns.cpp
            ${CMAKE_CURRENT_SOURCE_DIR}/../src/storage/project_songs.cpp
            ${CMAKE_CURRENT_SOURCE_DIR}/../src/storage/pattern_store.cpp
            ${CMAKE_CURRENT_SOURCE_DIR}/../src/audio/sfz_loader.cpp
            ${CMAKE_CURRENT_SOURCE_DIR}/mocks/log_ring_mock.cpp
        )
    endif()

    # Dispatch-level test (code review C1): compiles the REAL message
    # dispatcher against recording mocks of its subsystems, so a handler
    # regressing to a log-only stub fails a test instead of shipping.
    # daisy_seed.h resolves to mocks/daisy_seed.h (mocks dir is first on the
    # include path).
    if(test_name STREQUAL "message_dispatch_test")
        target_sources(${test_name} PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}/../src/comm/daisy_inter_mcu_message_handlers.cpp
            ${CMAKE_CURRENT_SOURCE_DIR}/mocks/dispatch_mocks.cpp
            # log_ring.cpp itself needs the USB CDC endpoint; the stub just
            # satisfies the linker for firmware sources that log.
            ${CMAKE_CURRENT_SOURCE_DIR}/mocks/log_ring_mock.cpp
        )
    endif()

    if(test_name STREQUAL "rx_pending_test")
        target_sources(${test_name} PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}/../../shared/spi_protocol/protocol.cpp
        )
    endif()

    target_link_libraries(${test_name} PUBLIC
        wavex_test_lib
        Threads::Threads
        GTest::gtest
        GTest::gtest_main
    )

    target_compile_definitions(${test_name} PRIVATE
        UNIT_TEST
        DAISY_PLATFORM
    )

    set_target_properties(${test_name} PROPERTIES
        CXX_STANDARD 17
        CXX_STANDARD_REQUIRED YES
        C_STANDARD 11
        C_STANDARD_REQUIRED YES
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
    )

    gtest_discover_tests(${test_name})
endfunction()

# Auto-discover and add all test files
file(GLOB_RECURSE unit_tests "${CMAKE_CURRENT_SOURCE_DIR}/unit/*_test.cpp")
file(GLOB_RECURSE integration_tests "${CMAKE_CURRENT_SOURCE_DIR}/integration/*_test.cpp")

# Filter out hardware-dependent tests that require STM32 HAL headers
# These tests need full hardware mocks or should be run on target hardware
list(FILTER unit_tests EXCLUDE REGEX ".*audio_engine_test\\.cpp$")
list(FILTER unit_tests EXCLUDE REGEX ".*daisy_uart_link_test\\.cpp$")

foreach(test_file IN LISTS unit_tests integration_tests)
    add_wavex_test(${test_file})
endforeach()

# Note: Hardware-dependent tests (audio_engine_test, daisy_uart_link_test) are excluded
# from host-based testing as they require STM32 HAL headers. These should be:
# 1. Run on target hardware, or
# 2. Refactored with better mocks to avoid hardware dependencies

# Real pinned FatFS plus controlled hardware completion for raw USB import.
add_subdirectory(storage_io)
add_subdirectory(usb_cdc)

# Offline nonlinear-loop reference and listening renders. Not a device target.
add_executable(ladder_compare ../../../tools/ladder_compare/render.cpp)
