cmake_minimum_required(VERSION 3.13...3.27)
set(PICO_BOARD pico CACHE STRING "Board type")
include(../pico_sdk_import.cmake)
project(bringup C CXX ASM)
set(CMAKE_CXX_STANDARD 20)
if (PICO_SDK_VERSION_STRING VERSION_LESS "2.3.1")
    message(FATAL_ERROR "Pico SDK 2.3.1 or later is needed")
endif()
pico_sdk_init()

# The shared port code: the pinned copy, or a Calc-U checkout's port11 folder.
set(PORT11_DIR "${CMAKE_CURRENT_LIST_DIR}/../port11" CACHE PATH "Folder that holds Port11/")
# FatFs comes with the SDK, in TinyUSB, with a configuration that fits.
set(FATFS_DIR "${PICO_SDK_PATH}/lib/tinyusb/lib/fatfs/source")
add_executable(bringup main.cpp ../common/sd_card.cpp ${FATFS_DIR}/ff.c ${FATFS_DIR}/ffunicode.c
    ${PORT11_DIR}/Port11/Ce126pWire.cpp ${PORT11_DIR}/Port11/Ce140fWire.cpp
    ${PORT11_DIR}/Port11/Ce140fDrive.cpp)
target_include_directories(bringup PRIVATE ../common ${PORT11_DIR} ${FATFS_DIR})
target_compile_options(bringup PRIVATE -Wall -Wextra)
# From RAM: code that comes from the flash for the first time delays ACK, by 71 us as measured.
pico_set_binary_type(bringup copy_to_ram)
# Specification §8.3, E5: takes over GP15 for a moment.
target_compile_definitions(bringup PRIVATE PICO_RP2040_USB_DEVICE_ENUMERATION_FIX=1)
target_link_libraries(bringup pico_stdlib pico_multicore pico_util hardware_adc hardware_spi)
pico_enable_stdio_usb(bringup 1)
pico_enable_stdio_uart(bringup 1)
pico_add_extra_outputs(bringup)
