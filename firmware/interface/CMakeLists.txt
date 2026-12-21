cmake_minimum_required(VERSION 3.13...3.27)
set(PICO_BOARD pico CACHE STRING "Board type")
include(../pico_sdk_import.cmake)
project(interface C CXX ASM)
set(CMAKE_CXX_STANDARD 20)
if (PICO_SDK_VERSION_STRING VERSION_LESS "2.3.1")
    message(FATAL_ERROR "Pico SDK 2.3.1 or later is needed")
endif()
pico_sdk_init()

# The shared port code: the pinned copy, or a Calc-U checkout's port11 folder.
set(PORT11_DIR "${CMAKE_CURRENT_LIST_DIR}/../port11" CACHE PATH "Folder that holds Port11/")
# For a test without a Sharp: the cassette is always on, and what is played comes back.
option(SOUND_LOOP "XIN is read as XOUT" OFF)
include(../common/fatfs.cmake)
add_executable(interface main.cpp ../common/sd_card.cpp ${FATFS_SOURCES} sound_card.cpp usb_descriptors.cpp ${PORT11_DIR}/Port11/Ce126pWire.cpp
    ${PORT11_DIR}/Port11/Ce140fWire.cpp ${PORT11_DIR}/Port11/Ce140fDrive.cpp)
target_include_directories(interface PRIVATE . ../common ${PORT11_DIR} ${FATFS_DIR})
set_source_files_properties(main.cpp sound_card.cpp usb_descriptors.cpp PROPERTIES COMPILE_OPTIONS "-Wall;-Wextra")
# The drive's commands are not in a hurry, and their code is in RAM.
set_source_files_properties(${PORT11_DIR}/Port11/Ce140fDrive.cpp PROPERTIES COMPILE_OPTIONS "-Os")
# From RAM: code that comes from the flash for the first time delays ACK.
pico_set_binary_type(interface copy_to_ram)
# Specification §8.3, E5: takes over GP15 for a moment.
target_compile_definitions(interface PRIVATE PICO_RP2040_USB_DEVICE_ENUMERATION_FIX=1
    SOUND_LOOP=$<BOOL:${SOUND_LOOP}>
    PICO_STACK_SIZE=0x1000)   # core 0: the drive's commands, and USB inside them
target_link_libraries(interface pico_stdlib pico_multicore pico_util pico_unique_id pico_bootrom tinyusb_device hardware_spi)
pico_enable_stdio_usb(interface 0)
pico_enable_stdio_uart(interface 1)
pico_add_extra_outputs(interface)
