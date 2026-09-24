cmake_minimum_required(VERSION 3.20)
set(DAISY_ROOT "${CMAKE_CURRENT_LIST_DIR}/../../libs/libDaisy")
set(CMAKE_TOOLCHAIN_FILE "${DAISY_ROOT}/cmake/toolchains/ArmGNUToolchain.cmake")
project(wavex-sd-standalone LANGUAGES C CXX ASM)
set(FIRMWARE_NAME wavex-sd-standalone)
set(FIRMWARE_SOURCES main.cpp)
set(FIRMWARE_DEBUG_OPT_LEVEL -O2)
set(DAISY_STORAGE sram CACHE STRING "SRAM only")

# Keep the vendor startup layout, but put all filesystem/DMA state in AXI
# SRAM. No QSPI sections are permitted in this diagnostic.
file(READ "${DAISY_ROOT}/core/STM32H750IB_sram.lds" layout)
string(REPLACE "} > DTCMRAM" "} > SRAM" layout "${layout}")
string(REPLACE "} > SRAM AT > SRAM" "} > DTCMRAM AT > SRAM" layout "${layout}")
string(REPLACE "_sram1_bss);" "_ssram1_bss);" layout "${layout}")
string(REGEX REPLACE "\n[ \t]*DISCARD[ \t]*:[ \t]*\n[ \t]*{[^}]*}" "" layout "${layout}")
string(APPEND layout "\nASSERT(SIZEOF(.qspiflash_text) + SIZEOF(.qspiflash_data) + SIZEOF(.qspiflash_bss) == 0, \"SD diagnostic must not use QSPI\")\n")
set(CUSTOM_LINKER_SCRIPT "${CMAKE_CURRENT_BINARY_DIR}/sd_standalone.lds")
file(WRITE "${CUSTOM_LINKER_SCRIPT}" "${layout}")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${DAISY_ROOT}/core/STM32H750IB_sram.lds")
add_subdirectory("${DAISY_ROOT}" libDaisy)
target_compile_definitions(CMSIS_DEVICE_H7 PRIVATE DATA_IN_D2_SRAM USER_VECT_TAB_ADDRESS VECT_TAB_SRAM)
include("${DAISY_ROOT}/cmake/DaisyProject.cmake")
set_target_properties(${FIRMWARE_NAME} PROPERTIES CXX_STANDARD 17)
target_compile_options(${FIRMWARE_NAME} PRIVATE -Wall -Wextra -Werror -fno-exceptions -fno-rtti)

option(SD_PRODUCTION_WRAPPERS "Link WaveX disk and IRQ wrappers" OFF)
option(SD_PRODUCTION_MOUNT "Use WaveX card detection and mount negotiation" OFF)
option(SD_RECORDINGS_DIR "Use the existing recordings directory" OFF)
target_include_directories(${FIRMWARE_NAME} PRIVATE "../../src" "../../../shared")
target_include_directories(${FIRMWARE_NAME} SYSTEM PRIVATE "${DAISY_ROOT}/src")
target_compile_definitions(${FIRMWARE_NAME} PRIVATE
    WAVEX_BUILD_DEBUG=1
    SD_PRODUCTION_WRAPPERS=$<BOOL:${SD_PRODUCTION_WRAPPERS}>
    SD_PRODUCTION_MOUNT=$<BOOL:${SD_PRODUCTION_MOUNT}>
    SD_RECORDINGS_DIR=$<BOOL:${SD_RECORDINGS_DIR}>)
if(SD_PRODUCTION_WRAPPERS)
    target_sources(${FIRMWARE_NAME} PRIVATE ../../src/storage/sd_io_diagnostics.cpp)
    target_link_options(${FIRMWARE_NAME} PRIVATE
        "-Wl,--wrap=disk_read,--wrap=disk_write,--wrap=HAL_SD_IRQHandler")
endif()
if(SD_PRODUCTION_MOUNT)
    target_sources(${FIRMWARE_NAME} PRIVATE ../../src/storage/sd_sdio.cpp ../../src/comm/log_ring.cpp)
endif()

option(SD_PRODUCTION_PROBE "Run the exact production SD write/readback job" OFF)
if(SD_PRODUCTION_PROBE AND NOT SD_PRODUCTION_MOUNT)
    message(FATAL_ERROR "SD_PRODUCTION_PROBE requires SD_PRODUCTION_MOUNT")
endif()
target_compile_definitions(${FIRMWARE_NAME} PRIVATE SD_PRODUCTION_PROBE=$<BOOL:${SD_PRODUCTION_PROBE}>)
if(SD_PRODUCTION_PROBE)
    target_sources(${FIRMWARE_NAME} PRIVATE ../../src/storage/sd_write_probe.cpp)
    # Match the production foreground-source optimization.
    set_source_files_properties(../../src/storage/sd_write_probe.cpp PROPERTIES COMPILE_OPTIONS -Os)
endif()

set(SD_HARDWARE_MODE "0" CACHE STRING "0 system only; 1 Seed peripherals; 2 silent audio")
if(NOT SD_HARDWARE_MODE MATCHES "^[012]$")
    message(FATAL_ERROR "SD_HARDWARE_MODE must be 0, 1 or 2")
endif()
target_compile_definitions(${FIRMWARE_NAME} PRIVATE SD_HARDWARE_MODE=${SD_HARDWARE_MODE})
