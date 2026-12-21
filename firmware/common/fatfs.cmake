# FatFs from the SDK's TinyUSB, with a configuration of our own: ff.h takes the ffconf.h beside it,
# so both are copied into the build folder. Sets FATFS_DIR and FATFS_SOURCES.
set(FATFS_DIR "${CMAKE_BINARY_DIR}/fatfs")
foreach(file ff.c ff.h ffunicode.c diskio.h)
    configure_file("${PICO_SDK_PATH}/lib/tinyusb/lib/fatfs/source/${file}" "${FATFS_DIR}/${file}" COPYONLY)
endforeach()
file(READ "${PICO_SDK_PATH}/lib/tinyusb/lib/fatfs/source/ffconf.h" config)
function(set_fatfs name value)
    string(REGEX REPLACE "(#define[ \t]+${name}[ \t]+)[0-9]+" "\\1${value}" changed "${config}")
    if (NOT changed MATCHES "#define[ \t]+${name}[ \t]+${value}")
        message(FATAL_ERROR "FatFs has no setting ${name}")
    endif()
    set(config "${changed}" PARENT_SCOPE)
endfunction()
set_fatfs(FF_USE_CHMOD 1)    # the Sharp's P is the read-only attribute
set_fatfs(FF_VOLUMES 1)
set_fatfs(FF_NORTC_YEAR 2026)   # there is no clock: every file has this date
# The test on the computer formats its disk.
string(REGEX REPLACE "(#define[ \t]+FF_USE_MKFS[ \t]+0)" "#ifndef FF_USE_MKFS\n\\1\n#endif" config "${config}")
file(CONFIGURE OUTPUT "${FATFS_DIR}/ffconf.h" CONTENT "${config}" @ONLY)
set(FATFS_SOURCES "${FATFS_DIR}/ff.c" "${FATFS_DIR}/ffunicode.c")
