# Compile the real pinned class driver; replace only its hardware endpoint I/O.
set(CDC_ROOT ${CMAKE_CURRENT_SOURCE_DIR}/../../libs/libDaisy/Middlewares)
set(CDC_SOURCE ${CDC_ROOT}/Patched/ST/STM32_USB_Device_Library/Class/CDC/Src/usbd_cdc.c)
add_executable(usb_cdc_storage_test
    cdc_storage_test.cpp
    ../../src/usb/cdc_storage.cpp
    ${CDC_SOURCE})
target_include_directories(usb_cdc_storage_test BEFORE PRIVATE
    mocks
    ${CDC_ROOT}/Patched/ST/STM32_USB_Device_Library/Class/CDC/Inc
    ${CDC_ROOT}/ST/STM32_USB_Device_Library/Core/Inc)
set_source_files_properties(${CDC_SOURCE} PROPERTIES COMPILE_OPTIONS
    "-include;${CMAKE_CURRENT_SOURCE_DIR}/../../src/usb/cdc_allocation.h;-w")
target_compile_definitions(usb_cdc_storage_test PRIVATE UNIT_TEST)
target_link_libraries(usb_cdc_storage_test PRIVATE GTest::gtest_main)
gtest_discover_tests(usb_cdc_storage_test)
