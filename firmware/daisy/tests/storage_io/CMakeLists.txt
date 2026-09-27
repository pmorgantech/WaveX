set(FATFS ${CMAKE_CURRENT_SOURCE_DIR}/../../libs/libDaisy/Middlewares/Third_Party/FatFs/src)
add_executable(usb_copy_io_test usb_copy_io_test.cpp ../../src/storage/usb_copy_io.cpp
    ${FATFS}/ff.c ${FATFS}/option/unicode.c)
target_include_directories(usb_copy_io_test BEFORE PRIVATE mocks ${FATFS}
    ../../libs/libDaisy/src/sys)
target_link_libraries(usb_copy_io_test PRIVATE gtest_main)
gtest_discover_tests(usb_copy_io_test)
