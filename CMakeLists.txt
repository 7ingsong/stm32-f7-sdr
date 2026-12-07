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

# F103 -> F722 port in progress: sources not ported yet stay out of the build, and PORT_STAGE (main.c)
# runs only what is. Both go away once every driver is ported.
set (PORT_STAGE 1)
set (PORT_PENDING
    adc.c dac.c mic.c i2s.c ec11.c ili9488.c spectrum.c ui.c iq.c command.c transport.c ssb_rx.c ssb_tx.c
)
foreach (f ${PORT_PENDING})
    list(FILTER PROJECT_SOURCES EXCLUDE REGEX "/src/${f}$")
endforeach()
add_compile_definitions(PORT_STAGE=${PORT_STAGE})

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

# Debug builds: DEBUG -> USE_FULL_ASSERT (see inc/stm32f7xx_hal_conf.h), also for the HAL library
add_compile_definitions($<$<CONFIG:Debug>:DEBUG>)

set (CMAKE_EXECUTABLE_SUFFIX ".elf")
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