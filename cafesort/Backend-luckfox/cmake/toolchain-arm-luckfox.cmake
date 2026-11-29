set(CMAKE_SYSTEM_NAME Linux)
set(CMAKE_SYSTEM_PROCESSOR arm)

# Absolute default for this project; override with
# -DLUCKFOX_TOOLCHAIN=/path/to/arm-rockchip830-linux-uclibcgnueabihf
if(NOT DEFINED LUCKFOX_TOOLCHAIN)
    set(LUCKFOX_TOOLCHAIN "/home/salazar/luckfox-pico/tools/linux/toolchain/arm-rockchip830-linux-uclibcgnueabihf")
endif()

set(CMAKE_C_COMPILER
    "${LUCKFOX_TOOLCHAIN}/bin/arm-rockchip830-linux-uclibcgnueabihf-gcc")

if(EXISTS "${LUCKFOX_TOOLCHAIN}/sysroot")
    set(CMAKE_SYSROOT "${LUCKFOX_TOOLCHAIN}/sysroot")
    set(CMAKE_FIND_ROOT_PATH "${CMAKE_SYSROOT}")
    set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
    set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
    set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
    set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)
endif()
