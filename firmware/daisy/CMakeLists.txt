cmake_minimum_required(VERSION 3.20)

# Set the toolchain before declaring the project so it takes effect.
set(CMAKE_TOOLCHAIN_FILE ${CMAKE_CURRENT_LIST_DIR}/libs/libDaisy/cmake/toolchains/ArmGNUToolchain.cmake)

# Project version is the repo-root VERSION file, shared with the ESP32 build
# so frontend and backend firmware stay in sync. Bump that one file, not this one.
file(STRINGS "${CMAKE_CURRENT_LIST_DIR}/../../VERSION" WAVEX_VERSION)
# file(STRINGS) is not a dependency: without this an existing build dir keeps
# the version it was configured with and a bump ships in the old image.
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_LIST_DIR}/../../VERSION")
project(wavex-daisy VERSION ${WAVEX_VERSION})

# Optimization level for the Daisy image.
#
# This has to live here. libDaisy's toolchain file sets
# CMAKE_{C,CXX}_FLAGS_{DEBUG,RELEASE} to "" as CACHE INTERNAL - a forced cache
# write - so -DCMAKE_BUILD_TYPE=Release contributes nothing and a
# -DCMAKE_CXX_FLAGS_RELEASE=... on the command line is overwritten on every
# configure. Nothing outside this file can set it.
#
# -O2 since 2026-09-04. Until then this was -O0 - unintentionally at first
# (no -O was ever specified, and -finline-functions is inert without one),
# then deliberately opt-in because raising it changes real-time behaviour
# everywhere and can expose undefined behaviour -O0 was masking (see
# docs/field-findings-20260829.md §1). The move was made with the host suite
# green at -O2, no new first-party warnings, and these numbers
# (docs/firmware-size-log.md): image 275772 -> 189636 bytes; -O3 measured at
# 218816, +29 KB of unrolling with nothing to show for it, so not taken.
# What -O2 does to VoiceManager::Render(): at -O0 it made ~19 calls per
# sample per voice (Frame(), Fraction(), filter/envelope Process(), ...) with
# every temporary spilled; at -O2 all of them inline and the sample loop has
# no calls at all. The DWT number for that is still owed - roadmap
# "Callback budget" - as is a zero-underrun soak on the -O2 image.
#
# docs/daisy_rt_audio_coding_guide.md §8 asks for -O3; measure before moving.
#
# To A/B a level without disturbing the current build:
#   cd firmware/daisy && make BUILD_DIR=build-O3 CMAKE_EXTRA_ARGS="-DWAVEX_DAISY_OPT=-O3"
#
# CACHE means an existing build directory keeps whatever value it was
# configured with: after a default change here, `make daisy-clean` (or rm the
# build dirs) before the new default applies. The debug SRAM profile passes
# its own DEBUG_OPT explicitly (firmware/daisy/Makefile) and is unaffected.
set(WAVEX_DAISY_OPT "-O2" CACHE STRING "Optimization flag for the Daisy firmware (e.g. -O0, -O2, -O3)")
add_compile_options(${WAVEX_DAISY_OPT})
message(STATUS "WaveX Daisy optimization: ${WAVEX_DAISY_OPT}")

# Cold translation units: main-loop-only code that never runs in the audio
# callback or an interrupt - SFZ import, file browsing, inter-MCU message
# dispatch, SD bring-up, and main() itself. The WAVEX_DAISY_OPT question
# above is about real-time behaviour, and these have none to change, so they
# are built for size regardless of it: at -O0 they were ~55 KB of text, at
# -Os about half. Applied per source file below (a later -O on the command
# line overrides -O0). Override (e.g. -O0 to step through the SFZ importer)
# with -DWAVEX_DAISY_COLD_OPT=... in CMAKE_EXTRA_ARGS.
set(WAVEX_DAISY_COLD_OPT "-Os" CACHE STRING "Optimization flag for main-loop-only Daisy sources")
set(WAVEX_COLD_SOURCES
    src/main.cpp
    src/audio/sfz_loader.cpp
    src/comm/daisy_filesystem.cpp
    src/comm/daisy_inter_mcu_message_handlers.cpp
    src/storage/card_service.cpp
    src/storage/card_cleanup_job.cpp
    src/storage/bank_file_job.cpp
    src/storage/bank_session.cpp
    src/storage/pool_session.cpp
    src/storage/preset_session.cpp
    src/storage/usb_storage_job.cpp
    src/storage/usb_host_storage.cpp
    src/storage/usb_copy_io.cpp
    src/storage/sample_file_job.cpp
    src/storage/sample_load_job.cpp
    src/storage/recording_save.cpp
    src/audio/recording_session.cpp
    src/storage/project_file_job.cpp
    src/storage/save_recovery.cpp
    src/storage/project_session.cpp
    src/storage/project_patterns.cpp
    src/storage/project_songs.cpp
    src/storage/pattern_store.cpp
    src/storage/fs_browse.cpp
    src/storage/sd_sdio.cpp
    src/storage/sd_write_probe.cpp
)

# ROM waveforms (Voice/Preset roadmap Stage 8b): const int16_t tables generated
# at build time by scripts/gen_rom_waveforms.py. They are .rodata, so the QSPI
# linker script keeps them in flash; nothing is added to RAM.
include(${CMAKE_CURRENT_LIST_DIR}/../shared/cmake/rom_waveforms.cmake)
wavex_rom_waveform_source(WAVEX_ROM_WAVEFORM_SOURCE)

# Set the project name and sources
set(FIRMWARE_NAME wavex-daisy)
set(FIRMWARE_SOURCES
    src/runtime/system_heap.cpp
    src/main.cpp
    src/usb/cdc_storage.cpp
    src/config.hpp
    src/comm/daisy_spi_link.cpp
    src/comm/daisy_inter_mcu_message_handlers.cpp
    src/comm/daisy_uart_link.cpp
    src/comm/diag_push.cpp
    src/comm/uart4_dma_transport.cpp
    src/comm/daisy_logging.cpp
    src/comm/log_ring.cpp
    src/comm/log_stdio.cpp
    src/comm/daisy_filesystem.cpp
    src/audio/audio_engine.cpp
    src/audio/modulation_exp.cpp
    src/audio/note_event_queue.hpp
    src/audio/sample_load_info.hpp
    src/audio/sfz_import.hpp
    src/audio/sfz_loader.cpp
    src/audio/sfz_loader.hpp
    src/audio/snapshot_mailbox.hpp
    src/storage/card_service.cpp
    src/storage/card_cleanup_job.cpp
    src/storage/bank_file_job.cpp
    src/storage/bank_session.cpp
    src/storage/pool_session.cpp
    src/storage/preset_session.cpp
    src/storage/usb_storage_job.cpp
    src/storage/usb_host_storage.cpp
    src/storage/usb_copy_io.cpp
    src/storage/sample_file_job.cpp
    src/storage/sample_load_job.cpp
    src/storage/recording_save.cpp
    src/audio/recording_session.cpp
    src/storage/project_file_job.cpp
    src/storage/save_recovery.cpp
    src/storage/project_session.cpp
    src/storage/project_patterns.cpp
    src/storage/project_songs.cpp
    src/storage/pattern_store.cpp
    src/storage/fs_browse.cpp
    src/storage/sd_sdio.cpp
    src/storage/sd_write_probe.cpp
    src/storage/sd_io_diagnostics.cpp
    src/memory_sections.cpp
    src/audio/output_sink.hpp
    src/audio/voice_manager.hpp
    src/audio/voice.hpp
    src/audio/envelope.hpp
    src/audio/svf_filter.hpp
    src/cv/cv_cal.hpp
    src/cv/cv_group_router.hpp
    src/cv/mcp4728_backend.hpp
    src/cv/mcp48_backend.hpp
    src/sequencer/pattern.hpp
    src/sequencer/sequencer_scheduler.hpp
    src/sequencer/tempo_follower.hpp
    src/sequencer/sequencer_transport.hpp
    src/timebase.hpp
    src/profiling/profiler.cpp
    src/profiling/callback_irqs.cpp
    ../shared/spi_protocol/protocol.cpp
    ../shared/uart_protocol/uart_protocol.cpp
    src/audio/audio_deadline.cpp
)

# QSPI remains the persistent/default image. The fast SWD iteration target
# configures a separate build tree with DAISY_STORAGE=sram and this option ON;
# never share a CMake cache between the two linker layouts.
set(DAISY_STORAGE "qspi" CACHE STRING "libDaisy executable storage (qspi or sram)")
set_property(CACHE DAISY_STORAGE PROPERTY STRINGS qspi sram)
option(WAVEX_SRAM_DEBUG "Build a self-starting SRAM image for direct SWD loading" OFF)

# An isolated experiment, with its own entry point and explicitly small source
# list. Always use a separate build-raw-* tree; production defaults stay intact.
option(WAVEX_RAW_DSP_BENCH "Build the isolated eight-voice DSP benchmark" OFF)
set(WAVEX_RAW_DSP_CASE "E" CACHE STRING "Raw DSP workload: A, B, C, D or E")
set_property(CACHE WAVEX_RAW_DSP_CASE PROPERTY STRINGS A B C D E)
set(WAVEX_RAW_DSP_FILTER "SVF" CACHE STRING "Production filter: SVF or LADDER")
set_property(CACHE WAVEX_RAW_DSP_FILTER PROPERTY STRINGS SVF LADDER)
set(WAVEX_RAW_DSP_BLOCK_SIZE "48" CACHE STRING "Raw DSP block size: 16, 32, 48 or 64 frames")
set(WAVEX_RAW_DSP_CONTROL_HZ "1000" CACHE STRING "Raw DSP control rate: 1000 or 750 Hz")
set(WAVEX_RAW_DSP_SECONDS "60" CACHE STRING "Audio-clock capture duration before counters freeze")
set(WAVEX_RAW_DSP_ADDBACK "0" CACHE STRING "Bench bits: sequencer=1 controls=2 RX=4 TX=8 telemetry=16 SD=32")
option(WAVEX_RAW_DSP_DETAIL "Raw DSP stage attribution (diagnostic overhead)" OFF)
option(WAVEX_RAW_DSP_OUTPUT_PROBE "Replace raw bench left output with continuity probe" OFF)
if(WAVEX_RAW_DSP_BENCH)
    if(WAVEX_SRAM_DEBUG OR NOT DAISY_STORAGE STREQUAL "qspi")
        message(FATAL_ERROR "Raw DSP comparisons require the production QSPI layout")
    endif()
    if(NOT WAVEX_RAW_DSP_CASE MATCHES "^[ABCDE]$"
       OR NOT WAVEX_RAW_DSP_FILTER MATCHES "^(SVF|LADDER)$"
       OR NOT WAVEX_RAW_DSP_BLOCK_SIZE MATCHES "^(16|32|48|64)$"
       OR NOT WAVEX_RAW_DSP_CONTROL_HZ MATCHES "^(1000|750)$"
       OR NOT WAVEX_RAW_DSP_SECONDS MATCHES "^[1-9][0-9]*$")
        message(FATAL_ERROR "Invalid raw DSP case, filter, block size, control rate or duration")
    endif()
    if(WAVEX_RAW_DSP_SECONDS GREATER 86400)
        message(FATAL_ERROR "Raw DSP capture must be at most 86400 seconds")
    endif()
    if(NOT WAVEX_RAW_DSP_ADDBACK MATCHES "^[0-9]+$" OR WAVEX_RAW_DSP_ADDBACK GREATER 63)
        message(FATAL_ERROR "Invalid raw DSP add-back mask")
    endif()
    math(EXPR WAVEX_RAW_DSP_UART "${WAVEX_RAW_DSP_ADDBACK} & 12")
    math(EXPR WAVEX_RAW_DSP_TELEMETRY "${WAVEX_RAW_DSP_ADDBACK} & 16")
    math(EXPR WAVEX_RAW_DSP_TX "${WAVEX_RAW_DSP_ADDBACK} & 8")
    math(EXPR WAVEX_RAW_DSP_SD "${WAVEX_RAW_DSP_ADDBACK} & 32")
    if(WAVEX_RAW_DSP_TELEMETRY AND NOT WAVEX_RAW_DSP_TX)
        message(FATAL_ERROR "Telemetry add-back requires TX bit 8")
    endif()
    math(EXPR WAVEX_RAW_DSP_CONTROL_FRAMES "48000 / ${WAVEX_RAW_DSP_CONTROL_HZ}")
    if(WAVEX_RAW_DSP_ADDBACK AND NOT WAVEX_RAW_DSP_BLOCK_SIZE EQUAL WAVEX_RAW_DSP_CONTROL_FRAMES)
        message(FATAL_ERROR "Add-back requires one control tick per callback: 48/1000 or 64/750")
    endif()
    string(FIND "ABCDE" "${WAVEX_RAW_DSP_CASE}" WAVEX_RAW_DSP_CASE_INDEX)
    math(EXPR WAVEX_RAW_DSP_CASE_ID "${WAVEX_RAW_DSP_CASE_INDEX} + 1")
    if(WAVEX_RAW_DSP_FILTER STREQUAL "LADDER")
        set(WAVEX_RAW_DSP_FILTER_ID 1)
    else()
        set(WAVEX_RAW_DSP_FILTER_ID 0)
    endif()
    add_compile_definitions(
        WAVEX_RAW_DSP_BENCH=1
        WAVEX_RAW_DSP_ADDBACK=${WAVEX_RAW_DSP_ADDBACK}
        WAVEX_RAW_DSP_CASE=${WAVEX_RAW_DSP_CASE_ID}
        WAVEX_RAW_DSP_FILTER=${WAVEX_RAW_DSP_FILTER_ID}
        WAVEX_RAW_DSP_BLOCK_SIZE=${WAVEX_RAW_DSP_BLOCK_SIZE}
        WAVEX_RAW_DSP_CONTROL_HZ=${WAVEX_RAW_DSP_CONTROL_HZ}
        WAVEX_RAW_DSP_SECONDS=${WAVEX_RAW_DSP_SECONDS}
        WAVEX_RAW_DSP_DETAIL=$<BOOL:${WAVEX_RAW_DSP_DETAIL}>
        WAVEX_RAW_DSP_OUTPUT_PROBE=$<BOOL:${WAVEX_RAW_DSP_OUTPUT_PROBE}>)
    set(FIRMWARE_SOURCES
        src/bench/raw_dsp_main.cpp
        src/audio/modulation_exp.cpp
        src/memory_sections.cpp
        src/runtime/system_heap.cpp)
    if(WAVEX_RAW_DSP_ADDBACK)
        list(APPEND FIRMWARE_SOURCES src/bench/raw_dsp_addback.cpp)
    endif()
    if(WAVEX_RAW_DSP_UART)
        list(APPEND FIRMWARE_SOURCES src/comm/daisy_uart_link.cpp
            src/comm/uart4_dma_transport.cpp ../shared/uart_protocol/uart_protocol.cpp
            ../shared/spi_protocol/protocol.cpp)
    endif()
    if(WAVEX_RAW_DSP_SD)
        list(APPEND FIRMWARE_SOURCES src/storage/sd_sdio.cpp)
    endif()
elseif(WAVEX_RAW_DSP_DETAIL OR WAVEX_RAW_DSP_OUTPUT_PROBE OR WAVEX_RAW_DSP_ADDBACK)
    message(FATAL_ERROR "Raw DSP detail/output probe requires WAVEX_RAW_DSP_BENCH")
endif()

# The SRAM debug image cannot hold the baked tables (they overflow .text by about 129 KB),
# so it builds them at boot instead (audio/rom_waveform_generator.hpp, same algorithm).
if(NOT WAVEX_SRAM_DEBUG)
    list(APPEND FIRMWARE_SOURCES ${WAVEX_ROM_WAVEFORM_SOURCE})
endif()

if(WAVEX_SRAM_DEBUG)
    if(NOT DAISY_STORAGE STREQUAL "sram")
        message(FATAL_ERROR "WAVEX_SRAM_DEBUG requires -DDAISY_STORAGE=sram")
    endif()

    # DaisyProject normally treats every non-flash image as a bootloader app
    # and defines BOOT_APP, which skips SystemInit(). A direct SWD load bypasses
    # the Daisy bootloader, so use the SRAM layout as a custom script and make
    # the image perform its own reset-time clock/vector setup instead.
    set(CUSTOM_LINKER_SCRIPT "${CMAKE_CURRENT_LIST_DIR}/wavex_sram_debug.lds")
    list(APPEND FIRMWARE_SOURCES src/sram_debug_startup.cpp)
elseif(NOT DAISY_STORAGE STREQUAL "qspi")
    message(FATAL_ERROR "Persistent WaveX builds require DAISY_STORAGE=qspi")
else()
    # libDaisy's STM32H750IB_qspi.lds ends with an output section named
    # DISCARD (not /DISCARD/) whose input-section list names libc.a, libm.a
    # and libgcc.a. Naming an archive there makes ld OPEN it as an input, so
    # the full newlib libc.a is searched before the -lc_nano the specs ask
    # for and wins every symbol crt0 needs first: full-newlib malloc (1.4 KB
    # plus a 1 KB __malloc_av_ table in .data), findfp, exit/atexit and the
    # reentrancy setup, ~3 KB in all, replacing their nano versions. Generate
    # a copy without that block rather than fork the vendor file; the SRAM
    # debug script is WaveX-owned and simply omits it.
    set(WAVEX_VENDOR_QSPI_LDS "${CMAKE_CURRENT_LIST_DIR}/libs/libDaisy/core/STM32H750IB_qspi.lds")
    file(READ "${WAVEX_VENDOR_QSPI_LDS}" WAVEX_QSPI_LDS)
    string(REGEX REPLACE
        "\n[ \t]*DISCARD[ \t]*:[ \t]*\n[ \t]*{[^}]*}[ \t]*\n"
        "\n" WAVEX_QSPI_LDS "${WAVEX_QSPI_LDS}")
    if(WAVEX_QSPI_LDS MATCHES "libc\.a")
        message(FATAL_ERROR "libc.a still referenced in the generated QSPI linker script")
    endif()
    # Select measured vendor callback sections before the vendor .text wildcard.
    # An auxiliary -T script runs too late to claim these input sections.
    set(WAVEX_ITCM_LDS "${CMAKE_CURRENT_LIST_DIR}/wavex_itcm_sections.ld")
    if(NOT WAVEX_QSPI_LDS MATCHES "\\.text[ \t]*:")
        message(FATAL_ERROR "Missing .text insertion point in vendor QSPI script")
    endif()
    # Start .text on an I-cache way boundary (16 KiB, 2-way: 8 KiB per way).
    # The ITCM and D2 load images precede it in QSPI, so without this any
    # size change there shifts every QSPI function's cache set and moves
    # callback timings by hundreds of cycles with no code change
    # (callback-performance-log.md, 2026-12-05). Costs < 8 KiB of QSPI.
    string(REGEX REPLACE "([ \t]*)\\.text[ \t]*:"
        "\\1INCLUDE \"${WAVEX_ITCM_LDS}\"\n\n\\1.text : ALIGN(8192)"
        WAVEX_QSPI_LDS "${WAVEX_QSPI_LDS}")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${WAVEX_ITCM_LDS}")
    file(WRITE "${CMAKE_BINARY_DIR}/wavex_qspi.lds" "${WAVEX_QSPI_LDS}")
    # Re-run configure if the vendor script changes underneath us.
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${WAVEX_VENDOR_QSPI_LDS}")
    set(CUSTOM_LINKER_SCRIPT "${CMAKE_BINARY_DIR}/wavex_qspi.lds")
endif()

# Add libDaisy. DaisySP stays a submodule but is not built as a library: the
# per-voice envelope, LFO and fades are small first-party header-only kernels
# in src/audio, chosen so the host tests compile them directly. DaisySP
# modules are pulled in one source file at a time (daisysp_modules below) -
# with -ffunction-sections/--gc-sections a module costs only the functions
# actually called, and listing files keeps the build from compiling the ~80
# modules nothing uses. For many modules, `add_subdirectory(libs/DaisySP)` +
# `set(DAISYSP_LIB DaisySP)` is the upstream way; the MIT/LGPL split of its
# modules is in docs/LICENSES.md.
add_subdirectory(libs/libDaisy)

# Bind the pinned device CDC allocator to per-device static storage. Its init
# and teardown can run from USB IRQs after StartAudio; they must not use newlib.
set(WAVEX_CDC_SOURCE "${CMAKE_CURRENT_LIST_DIR}/libs/libDaisy/Middlewares/Patched/ST/STM32_USB_Device_Library/Class/CDC/Src/usbd_cdc.c")
set_source_files_properties("${WAVEX_CDC_SOURCE}"
    TARGET_DIRECTORY STM32_USB_DEVICE_LIBRARY
    PROPERTIES COMPILE_OPTIONS "-include;${CMAKE_CURRENT_LIST_DIR}/src/usb/cdc_allocation.h")

if(NOT WAVEX_SRAM_DEBUG)
    # DaisyProject.cmake defines BOOT_APP (the bootloader has already run
    # SystemInit) only on its own linker-script path; the generated QSPI
    # script above takes the CUSTOM_LINKER_SCRIPT path, so define it here.
    target_compile_definitions(daisy PRIVATE BOOT_APP)
endif()

if(WAVEX_SRAM_DEBUG)
    # The SWD loader establishes SP before entering Reset_Handler. Do not use
    # libDaisy's sram_layout SP reload here: at -O0 it runs after the C function
    # prologue and moves compiler locals past the top of DTCM.
    # SystemInit() still needs to point VTOR at the vector table loaded at
    # 0x24000000 and enable D2 before the preinit hook clears WaveX state.
    target_compile_definitions(
        CMSIS_DEVICE_H7 PRIVATE DATA_IN_D2_SRAM USER_VECT_TAB_ADDRESS VECT_TAB_SRAM
    )
endif()

# libDaisy v8.1.0's uart.cpp owns global UART/DMA IRQ callbacks and uses one
# global DMA scheduler, which cannot transmit while circular RX listen mode is
# active (upstream issue #653). WaveX owns UART4 through
# uart4_dma_transport.cpp instead, so omit that one driver translation unit
# without modifying the pinned libDaisy submodule. Any future use of
# daisy::UartHandler in this target will fail to link and must be reconciled
# explicitly with the WaveX-owned UART4 transport.
get_target_property(LIBDAISY_SOURCES daisy SOURCES)
list(FILTER LIBDAISY_SOURCES EXCLUDE REGEX "[/\\\\]per[/\\\\]uart\\.cpp$")
set_property(TARGET daisy PROPERTY SOURCES "${LIBDAISY_SOURCES}")

# ===== FIX HAL DRIVER CMSIS INCLUDES =====
# libDaisy v8.0.0 HAL driver target is missing CMSIS Core includes
# Add them explicitly so uint32_t/etc. are available in the HAL headers.
set(CMSIS_INCLUDE_DIRS
    ${CMAKE_CURRENT_LIST_DIR}/libs/libDaisy/Drivers/CMSIS/Include
    ${CMAKE_CURRENT_LIST_DIR}/libs/libDaisy/Drivers/CMSIS_5/CMSIS/Include
    ${CMAKE_CURRENT_LIST_DIR}/libs/libDaisy/Drivers/CMSIS_5/CMSIS/Core/Include
)
set(CMSIS_DEVICE_INCLUDE_DIRS
    ${CMAKE_CURRENT_LIST_DIR}/libs/libDaisy/Drivers/CMSIS/Device/ST/STM32H7xx/Include
    ${CMAKE_CURRENT_LIST_DIR}/libs/libDaisy/Drivers/CMSIS-Device/ST/STM32H7xx/Include
)
set(HAL_CMSIS_INCLUDES "")
foreach(dir IN LISTS CMSIS_INCLUDE_DIRS CMSIS_DEVICE_INCLUDE_DIRS)
    if(EXISTS ${dir})
        list(APPEND HAL_CMSIS_INCLUDES ${dir})
    endif()
endforeach()
if(TARGET STM32H7xx_HAL_Driver AND HAL_CMSIS_INCLUDES)
    target_include_directories(STM32H7xx_HAL_Driver PRIVATE ${HAL_CMSIS_INCLUDES})
endif()
# =========================================

# No DaisySP module is linked into the firmware (2026-09-14): the ladder it
# used to supply is ported first-party in audio/ladder_huovilainen.hpp (MIT,
# header retained) so its oversampling factor can be chosen and its state
# reset. The vendored ladder.cpp is still built by the host test tree as the
# reference the port is pinned against. DaisyProject.cmake links
# ${DAISYSP_LIB}; nothing to link.
set(DAISYSP_LIB "")

# Shared protocol (headers under firmware/shared)
include_directories(${CMAKE_CURRENT_SOURCE_DIR}/../shared)
# Include src directory for relative includes
include_directories(${CMAKE_CURRENT_SOURCE_DIR}/src)
include_directories(${CMAKE_CURRENT_SOURCE_DIR}/src/storage)

# Add definitions for the project
add_compile_definitions(
    DAISY_PLATFORM
    HSE_VALUE=16000000
    ARM_MATH_CM7
    # 1U, not 1: must match stm32h750xx.h's own definition textually, or every
    # TU that includes the device header warns "__FPU_PRESENT" redefined.
    __FPU_PRESENT=1U
)

# Profiling option
option(WAVEX_PROFILING_ENABLED "Enable the STM32H7 DWT/ITM profiling helpers" OFF)
option(WAVEX_PROFILE_CALLBACK_DETAIL "Capture correlated callback peak stages (diagnostic overhead)" OFF)
option(WAVEX_PROFILE_OUTPUT_PROBE "Replace left output with a diagnostic continuity sequence" OFF)
if(WAVEX_PROFILE_OUTPUT_PROBE)
    if(NOT WAVEX_PROFILING_ENABLED)
        message(FATAL_ERROR "WAVEX_PROFILE_OUTPUT_PROBE requires WAVEX_PROFILING_ENABLED")
    endif()
    add_compile_definitions(WAVEX_PROFILE_OUTPUT_PROBE=1)
endif()
if(WAVEX_PROFILE_CALLBACK_DETAIL)
    if(NOT WAVEX_PROFILING_ENABLED)
        message(FATAL_ERROR "WAVEX_PROFILE_CALLBACK_DETAIL requires WAVEX_PROFILING_ENABLED")
    endif()
    add_compile_definitions(WAVEX_PROFILE_CALLBACK_DETAIL=1)
endif()
if(WAVEX_PROFILING_ENABLED)
    add_compile_definitions(WAVEX_PROFILING_ENABLED=1)
    # Keep the timing machinery constant when comparing firmware -O levels.
    # Otherwise the profiler's own inlining changes with the code under test.
    set_source_files_properties(src/profiling/profiler.cpp
        PROPERTIES COMPILE_OPTIONS "-O2")

    # The profiling dump names the image it came from (storage layout and
    # the hot-path -O level) so scripts/callback_performance.py records what
    # was measured rather than what the operator typed. Only the build knows
    # these: main.cpp is a cold -Os TU, so __OPTIMIZE__ there says nothing
    # about the callback's optimization level.
    add_compile_definitions(
        WAVEX_PROFILE_STORAGE="${DAISY_STORAGE}"
        WAVEX_PROFILE_OPT="${WAVEX_DAISY_OPT}"
    )
else()
    add_compile_definitions(WAVEX_PROFILING_ENABLED=0)
endif()

# Debug/release build profile (README.md#build-profiles). Master
# switch for the debug feature surface: logging_config.h defaults
# WAVEX_DEBUG_LOGGING_ENABLED and WAVEX_DEBUG_HARNESS_ENABLED from it, so
# `make BUILD_DIR=build-release CMAKE_EXTRA_ARGS="-DWAVEX_BUILD_DEBUG=OFF"`
# drops the console command surface from the image. Always emits a definition
# rather than leaving the header's #ifndef default standing, so the value in
# force is the one this build chose.
#
# Use a separate BUILD_DIR per profile: the wrapper Makefile only runs the
# CMake configure step when CMakeCache.txt is absent, so reusing a build
# directory silently keeps the previous profile's flags.
option(WAVEX_BUILD_DEBUG "Debug profile: logging and the console harness" ON)
option(WAVEX_DAISY_HOT_PATH_LOGGING "Enable foreground playback/note/link log chatter" OFF)
if(WAVEX_DAISY_HOT_PATH_LOGGING)
    add_compile_definitions(WAVEX_DAISY_HOT_PATH_LOGGING=1)
else()
    add_compile_definitions(WAVEX_DAISY_HOT_PATH_LOGGING=0 WAVEX_UART_DEBUG_LEVEL=0)
endif()
if(WAVEX_BUILD_DEBUG)
    add_compile_definitions(WAVEX_BUILD_DEBUG=1)
else()
    add_compile_definitions(WAVEX_BUILD_DEBUG=0)
endif()

# Voice output / CV backend selection (architecture.md §5.3, roadmap Phase 1
# item 1). Empty (the default) leaves hardware_config.h's own #ifndef
# defaults (Stage A) in effect. CI uses these to also compile the Stage B
# flag set without needing a second checkout - e.g.:
#   cmake -DWAVEX_VOICE_OUTPUT_BACKEND=1 -DWAVEX_CV_BACKEND=1 -DWAVEX_ANALOG_CV_GROUPS=8 ..
set(WAVEX_VOICE_OUTPUT_BACKEND "" CACHE STRING "0=StereoMix (Stage A), 1=TDM8 (Stage B)")
set(WAVEX_CV_BACKEND "" CACHE STRING "0=MCP4728 (Stage A), 1=MCP48 chain (Stage B)")
set(WAVEX_ANALOG_CV_GROUPS "" CACHE STRING "1=paraphonic (Stage A), 8=full voice board (Stage B)")
if(NOT WAVEX_VOICE_OUTPUT_BACKEND STREQUAL "")
    add_compile_definitions(WAVEX_VOICE_OUTPUT_BACKEND=${WAVEX_VOICE_OUTPUT_BACKEND})
endif()
if(NOT WAVEX_CV_BACKEND STREQUAL "")
    add_compile_definitions(WAVEX_CV_BACKEND=${WAVEX_CV_BACKEND})
endif()
if(NOT WAVEX_ANALOG_CV_GROUPS STREQUAL "")
    add_compile_definitions(WAVEX_ANALOG_CV_GROUPS=${WAVEX_ANALOG_CV_GROUPS})
endif()


# Include DaisyProject.cmake which handles all the STM32 configuration
option(WAVEX_RTT_LOGGING "Mirror foreground logs to nonblocking RTT (bench only)" OFF)
set(WAVEX_SEGGER_RTT_DIR "" CACHE PATH "SEGGERMicro/RTT checkout for the optional bench build")
if(WAVEX_RAW_DSP_BENCH)
    if(WAVEX_PROFILING_ENABLED OR WAVEX_RTT_LOGGING OR WAVEX_DAISY_HOT_PATH_LOGGING)
        message(FATAL_ERROR "Raw DSP uses silent SWD counters; disable profiling/logging options")
    endif()
    if(NOT WAVEX_VOICE_OUTPUT_BACKEND STREQUAL "" AND NOT WAVEX_VOICE_OUTPUT_BACKEND STREQUAL "0")
        message(FATAL_ERROR "Raw DSP uses the implemented stereo SAI1 output; TDM8 is a stub")
    endif()
endif()
if(WAVEX_RTT_LOGGING)
    if(NOT WAVEX_BUILD_DEBUG)
        message(FATAL_ERROR "RTT logging is a debug-only bench option")
    endif()
    if(NOT EXISTS "${WAVEX_SEGGER_RTT_DIR}/RTT/SEGGER_RTT.c")
        message(FATAL_ERROR "Set WAVEX_SEGGER_RTT_DIR to the SEGGER RTT checkout (see docs/logging.md)")
    endif()
    list(APPEND FIRMWARE_SOURCES "${WAVEX_SEGGER_RTT_DIR}/RTT/SEGGER_RTT.c")
    include_directories(src/comm/rtt "${WAVEX_SEGGER_RTT_DIR}/RTT")
    add_compile_definitions(WAVEX_RTT_LOGGING=1)
else()
    add_compile_definitions(WAVEX_RTT_LOGGING=0)
endif()

include(DaisyProject)

if(WAVEX_RAW_DSP_BENCH)
    # GDB must know the report's types; debug metadata does not change -O2 or
    # the loaded image. The toolchain otherwise clears build-type debug flags.
    set_source_files_properties(src/bench/raw_dsp_main.cpp PROPERTIES COMPILE_OPTIONS "-g3")
    set_source_files_properties(src/bench/raw_dsp_addback.cpp PROPERTIES COMPILE_OPTIONS "-g3")
endif()

if(WAVEX_SRAM_DEBUG)
    target_compile_definitions(${FIRMWARE_NAME} PRIVATE WAVEX_SRAM_DEBUG=1 WAVEX_ROM_BOOT_GENERATE=1)
endif()

set_source_files_properties(${WAVEX_COLD_SOURCES} PROPERTIES COMPILE_OPTIONS "${WAVEX_DAISY_COLD_OPT}")

# SRAM debug image only: the vendor archives (libDaisy, the HAL, FatFS, the
# USB stacks) are built for size. At the image's -O0 they were ~146 KB of its
# ~336 KB of code, and on 2026-09-13 that pushed the 480 KB SRAM region over
# by ~10 KB with nothing left to spill. Nobody steps through the HAL with
# WaveX's debugger; WaveX's own sources keep DEBUG_OPT (-Og). Target-level
# options land after the directory-level flag DaisyProject adds, so this -Os
# wins for exactly these targets and nothing else. To step into a driver,
# configure with -DWAVEX_SRAM_DEBUG_VENDOR_OPT=-O0 and accept the overflow risk.
set(WAVEX_SRAM_DEBUG_VENDOR_OPT "-Os" CACHE STRING
    "Optimization flag for vendor libraries in the SRAM debug image")
if(WAVEX_SRAM_DEBUG)
    foreach(vendor daisy STM32H7XX_HAL_DRIVER FatFs STM32_USB_DEVICE_LIBRARY
                   STM32_USB_HOST_LIBRARY CMSIS_DEVICE_H7)
        if(TARGET ${vendor})
            target_compile_options(${vendor} PRIVATE ${WAVEX_SRAM_DEBUG_VENDOR_OPT})
        endif()
    endforeach()
endif()

# Shared logging state uses C++17 inline variables. Select the language level
# explicitly instead of relying on the ARM toolchain's current gnu++14 default.
set_target_properties(${FIRMWARE_NAME} PROPERTIES
    CXX_STANDARD 17
    CXX_STANDARD_REQUIRED YES
    CXX_EXTENSIONS YES
)

# First-party warning flags, matching the host test suites (see
# docs/testing-remediation.md). Warnings, not -Werror: CI surfaces them, and a
# hard failure on a toolchain bump is worse than a visible warning. Scoped to
# our executable target only; the vendor targets below are marked SYSTEM so
# their interface headers are consumed via -isystem and do not drown the
# first-party signal (libDaisy and the STM32 HAL do not build clean under
# -Wconversion).
#
# -Wundef is here for a specific defect class this project has already hit: a
# `#if WAVEX_SOMETHING` whose macro is not defined evaluates to 0 silently, so
# a feature guard whose flag was renamed or never included compiles the feature
# OUT with no diagnostic and no build failure. That happened at 07c68c3, where
# main.cpp's guards landed a commit ahead of the header defining them. It is
# safe here because first-party Daisy code always defines its flags (the
# #ifndef/#define default pattern in hardware_config.h and logging_config.h)
# and builds clean under it - unlike the ESP32, where `#if CONFIG_FOO` on an
# unset Kconfig bool is the idiomatic spelling and -Wundef is unusable.
target_compile_options(${FIRMWARE_NAME} PRIVATE -Wall -Wextra -Wconversion -Wundef)
foreach(vendor_target daisy STM32H7xx_HAL_Driver STM32_USB_DEVICE_LIBRARY daisysp_modules)
    if(TARGET ${vendor_target})
        set_target_properties(${vendor_target} PROPERTIES SYSTEM TRUE)
    endif()
endforeach()

# The STM32 HAL headers reach us on a plain -I: they come from libDaisy's
# directory-scoped include_directories(), which the SYSTEM property on the
# targets above does not cover. Without this they contribute ~24 -Wundef
# warnings of their own and drown the first-party signal the flag exists for.
target_include_directories(${FIRMWARE_NAME} SYSTEM PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/libs/libDaisy/Drivers/STM32H7xx_HAL_Driver/Inc
    ${CMAKE_CURRENT_SOURCE_DIR}/libs/libDaisy/Drivers/STM32H7xx_HAL_Driver/Inc/Legacy
)

if(NOT WAVEX_SRAM_DEBUG)
    find_package(Python3 REQUIRED COMPONENTS Interpreter)
    set(WAVEX_CALLBACK_PLACEMENT_CHECK "${CMAKE_CURRENT_LIST_DIR}/../../scripts/check_callback_placement.py")
    set(WAVEX_CALLBACK_PLACEMENT_ARGS "")
    if(WAVEX_RAW_DSP_BENCH)
        list(APPEND WAVEX_CALLBACK_PLACEMENT_ARGS --raw-dsp-bench --raw-dsp-addback ${WAVEX_RAW_DSP_ADDBACK})
    endif()
    add_custom_command(TARGET ${FIRMWARE_NAME} POST_BUILD
        COMMAND "${Python3_EXECUTABLE}" "${WAVEX_CALLBACK_PLACEMENT_CHECK}"
            --nm "${CMAKE_NM}" --elf "$<TARGET_FILE:${FIRMWARE_NAME}>"
            --linker "${WAVEX_ITCM_LDS}" ${WAVEX_CALLBACK_PLACEMENT_ARGS}
        VERBATIM)
    set_property(TARGET ${FIRMWARE_NAME} APPEND PROPERTY LINK_DEPENDS
        "${WAVEX_CALLBACK_PLACEMENT_CHECK}")
    # The SRAM debug linker script already contains these WaveX-specific
    # sections and assertions, with SRAM rather than QSPI load addresses.
    target_link_options(${FIRMWARE_NAME} PRIVATE
        "-Wl,-T,${CMAKE_CURRENT_LIST_DIR}/wavex_memory_sections.ld"
    )
endif()

# Compile the vendored CMSIS kernels used by LFOs and foreground sample rendering,
# plus the sine kernel's 513-entry table, with the target toolchain.
add_library(wavex_lfo_math OBJECT
    libs/libDaisy/Drivers/CMSIS-DSP/Source/InterpolationFunctions/arm_linear_interp_q31.c
    libs/libDaisy/Drivers/CMSIS-DSP/Source/BasicMathFunctions/arm_dot_prod_f32.c
    libs/libDaisy/Drivers/CMSIS-DSP/Source/BasicMathFunctions/arm_scale_f32.c
    libs/libDaisy/Drivers/CMSIS-DSP/Source/StatisticsFunctions/arm_absmax_no_idx_f32.c
    libs/libDaisy/Drivers/CMSIS-DSP/Source/BasicMathFunctions/arm_scale_q15.c
    libs/libDaisy/Drivers/CMSIS-DSP/Source/BasicMathFunctions/arm_mult_q15.c
    libs/libDaisy/Drivers/CMSIS-DSP/Source/StatisticsFunctions/arm_absmax_no_idx_q15.c
    libs/libDaisy/Drivers/CMSIS-DSP/Source/SupportFunctions/arm_float_to_q15.c
    libs/libDaisy/Drivers/CMSIS-DSP/Source/FastMathFunctions/arm_sin_f32.c
    libs/libDaisy/Drivers/CMSIS-DSP/Source/CommonTables/arm_common_tables.c
)
target_include_directories(wavex_lfo_math SYSTEM PUBLIC
    ${CMAKE_CURRENT_LIST_DIR}/libs/libDaisy/Drivers/CMSIS-DSP/Include
    ${CMAKE_CURRENT_LIST_DIR}/libs/libDaisy/Drivers/CMSIS_5/CMSIS/Core/Include
)
target_compile_definitions(wavex_lfo_math PRIVATE ARM_DSP_CONFIG_TABLES ARM_FAST_ALLOW_TABLES ARM_TABLE_SIN_F32)
target_compile_options(wavex_lfo_math PRIVATE -w)
target_link_libraries(${FIRMWARE_NAME} PRIVATE wavex_lfo_math)

if(WAVEX_RAW_DSP_BENCH)
    target_link_options(${FIRMWARE_NAME} PRIVATE "-Wl,--wrap=HAL_DMA_IRQHandler")
else()
    target_link_options(${FIRMWARE_NAME} PRIVATE
        "-Wl,--wrap=disk_read,--wrap=disk_write,--wrap=HAL_SD_IRQHandler,--wrap=SDMMC_CmdWriteSingleBlock,--wrap=SDMMC_CmdSendStatus,--wrap=HAL_DMA_IRQHandler")
endif()

# Set linker specs to use nano library with nosys stubs
set(CMAKE_EXE_LINKER_FLAGS "--specs=nano.specs --specs=nosys.specs")
