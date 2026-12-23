cmake_minimum_required(VERSION 3.13)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# Generated Cmake Pico project file

# == DO NOT EDIT THE FOLLOWING LINES for the Raspberry Pi Pico VS Code Extension to work ==
if(WIN32)
    set(USERHOME $ENV{USERPROFILE})
else()
    set(USERHOME $ENV{HOME})
endif()
set(sdkVersion 2.2.0)
set(toolchainVersion 14_2_Rel1)
set(picotoolVersion 2.2.0-a4)
set(picoVscode ${USERHOME}/.pico-sdk/cmake/pico-vscode.cmake)
if (EXISTS ${picoVscode})
    include(${picoVscode})
endif()
# ====================================================================================

# Custom board: RP2350B (48 GPIO) + 2MB flash, see board/piano_rp2350b.h
set(PICO_BOARD piano_rp2350b CACHE STRING "Board type")
list(APPEND PICO_BOARD_HEADER_DIRS ${CMAKE_CURRENT_LIST_DIR}/board)

if (NOT DEFINED PICO_SDK_PATH OR "${PICO_SDK_PATH}" STREQUAL "")
    set(PICO_SDK_PATH "${USERHOME}/.pico-sdk/sdk/${sdkVersion}")
endif()

include(${CMAKE_CURRENT_LIST_DIR}/pico_sdk_import.cmake)

project(piano_pad C CXX ASM)
pico_sdk_init()

add_executable(piano_pad
    src/main.c
    src/piano_keys.c
    src/audio.c
    src/led_bar.c
    src/seg7.c
    src/buttons_adc.c
    src/recorder.c
    src/usb_link.c
)

target_include_directories(piano_pad PRIVATE
    ${CMAKE_CURRENT_LIST_DIR}/src
    ${CMAKE_CURRENT_LIST_DIR}/board
)

# Keep USB CDC output from blocking the main loop for long if the host stops reading
target_compile_definitions(piano_pad PRIVATE
    PICO_STDIO_USB_STDOUT_TIMEOUT_US=2000
    PICO_STACK_SIZE=0x1000
    PICO_CORE1_STACK_SIZE=0x1000
)

pico_set_program_name(piano_pad "PianoPad")
pico_set_program_version(piano_pad "1.0")

pico_enable_stdio_usb(piano_pad 1)
pico_enable_stdio_uart(piano_pad 0)

target_link_libraries(piano_pad
    pico_stdlib
    pico_multicore
    pico_flash
    pico_stdio_usb
    hardware_pwm
    hardware_dma
    hardware_adc
    hardware_flash
    hardware_clocks
    hardware_gpio
    hardware_sync
    m
)

pico_add_extra_outputs(piano_pad)
