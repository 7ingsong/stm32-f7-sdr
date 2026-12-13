# STM32F722 USB CDC (virtual COM port) project built on the libs/ submodule (stm32f7 libs).
# Copy this directory to start a new project (then: git submodule update --init --recursive).

###################### VARIABLES ######################################
set (PROJECT_NAME             "stm32-f7-sdr")
set (LINKER_SCRIPT            "${CMAKE_CURRENT_SOURCE_DIR}/libs/ldscripts/STM32F722xE_FLASH.ld")
set (MCPU                     "-mcpu=cortex-m7")
set (MFPU                     "-mfpu=fpv5-sp-d16")   # the F722 FPU is single precision (FPv5-SP)
set (MFLOAT_ABI               "-mfloat-abi=hard")
set (RUNTIME_LIBRARY          "--specs=nano.specs")
set (RUNTIME_LIBRARY_SYSCALLS "--specs=nosys.specs")

file(GLOB PROJECT_SOURCES
    "${CMAKE_CURRENT_SOURCE_DIR}/src/*.c"
)

set (PROJECT_INCLUDES
    "${CMAKE_CURRENT_SOURCE_DIR}/inc"
)

############ libs configuration (see libs/README.md) ##################
set (STM32F7_DEVICE          "STM32F722xx")
# HAL (stm32f7xx_hal_conf.h) and USB (usbd_conf.h) configurations: library defaults in libs/conf/
# set (STM32F7_HAL_CONF_DIR    "${CMAKE_CURRENT_SOURCE_DIR}/inc")
# set (STM32F7_USB_CONF_DIR    "${CMAKE_CURRENT_SOURCE_DIR}/inc")

################## PROJECT SETUP ######################################
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)   # this directory is the project root: own toolchain
    set (CMAKE_TOOLCHAIN_FILE "${CMAKE_CURRENT_SOURCE_DIR}/libs/cubeide-gcc.cmake")
    cmake_minimum_required(VERSION 3.20)
    project(${PROJECT_NAME} C ASM)
endif()

add_executable(${PROJECT_NAME} ${PROJECT_SOURCES})
include_directories(${PROJECT_INCLUDES})
add_custom_command(TARGET ${PROJECT_NAME} POST_BUILD
    COMMAND ${CMAKE_SIZE} $<TARGET_FILE:${PROJECT_NAME}>
    COMMAND ${CMAKE_OBJCOPY} -O binary $<TARGET_FILE:${PROJECT_NAME}> $<TARGET_FILE_DIR:${PROJECT_NAME}>/${PROJECT_NAME}.bin
    COMMAND ${CMAKE_OBJCOPY} -O ihex   $<TARGET_FILE:${PROJECT_NAME}> $<TARGET_FILE_DIR:${PROJECT_NAME}>/${PROJECT_NAME}.hex
)

# USB instance of the application glue (usbd_conf.c)
add_compile_definitions(USE_USB_FS)

# HSE frequency (see inc/board.h): the 8 MHz crystal X2, or whatever Si5351 CLK2 is set to. HAL needs it as well
# (HSE_VALUE) to work out SYSCLK and the 1 ms SysTick, so it goes to every target, the libraries included.
set(BOARD_HSE_HZ 8000000 CACHE STRING "HSE frequency in Hz: a multiple of 2 MHz, 6..26 MHz")
add_compile_definitions(BOARD_HSE_HZ=${BOARD_HSE_HZ}U HSE_VALUE=${BOARD_HSE_HZ}U)

# TFT orientation: OFF = portrait 320x480, waterfall moved by the panel's hardware scroll; ON = landscape 480x320,
# a wider spectrum, the waterfall as a rolling line (the hardware scroll only runs along the long side)
option(TFT_LANDSCAPE "ILI9488 in landscape (480 px wide spectrum, rolling waterfall)" OFF)
if(TFT_LANDSCAPE)
    add_compile_definitions(ILI9488_LANDSCAPE=1)
endif()

# Debug builds: DEBUG -> USE_FULL_ASSERT (see inc/stm32f7xx_hal_conf.h), also for the HAL library
add_compile_definitions($<$<CONFIG:Debug>:DEBUG>)

set (CMAKE_EXECUTABLE_SUFFIX ".elf")
# Release keeps -g: debug info only, the code is the same, so gdb works on the build that runs in real time
set (CMAKE_C_FLAGS_RELEASE "-O3 -g -DNDEBUG")
set (CMAKE_C_FLAGS "${MCPU} -std=gnu99 ${MFPU} ${MFLOAT_ABI} ${RUNTIME_LIBRARY} -mthumb -Wall -Werror")
set (CMAKE_EXE_LINKER_FLAGS "-T${LINKER_SCRIPT} ${RUNTIME_LIBRARY_SYSCALLS} -Wl,-Map=${PROJECT_NAME}.map -Wl,--gc-sections -static -Wl,--start-group -lc -lm -Wl,--end-group")
set (CMAKE_ASM_FLAGS "${CMAKE_C_FLAGS} -x assembler-with-cpp")

# The libraries (libs/ -> stm32f7 libs submodule). When this directory is built from the
# libs repository root (example/libs -> ..) they already exist.
if(NOT TARGET STM32F7xx_HAL_Driver)
    add_subdirectory(libs)
endif()

target_link_libraries(${PROJECT_NAME} PRIVATE CMSIS)
target_link_libraries(${PROJECT_NAME} PRIVATE Startup)
target_link_libraries(${PROJECT_NAME} PRIVATE STM32F7xx_HAL_Driver)
target_link_libraries(${PROJECT_NAME} PRIVATE STM32_USB_Device_Library)