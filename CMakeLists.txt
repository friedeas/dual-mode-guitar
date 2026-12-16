# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 friedeas
cmake_minimum_required(VERSION 3.13)

# Explicitly set PICO_BOARD for the RP2350 (Pico 2); the default is pico
set(PICO_BOARD pico2 CACHE STRING "Board type")

include($ENV{PICO_SDK_PATH}/external/pico_sdk_import.cmake)

project(dual_mode_guitar C CXX ASM)
set(CMAKE_C_STANDARD 11)
set(CMAKE_CXX_STANDARD 17)

pico_sdk_init()

add_executable(dual_mode_guitar
    main.cpp
    usb_descriptors.c
    xinput_driver.c
)

pico_generate_pio_header(dual_mode_guitar ${CMAKE_CURRENT_LIST_DIR}/ps2_slave.pio)

target_include_directories(dual_mode_guitar PRIVATE ${CMAKE_CURRENT_LIST_DIR})

target_link_libraries(dual_mode_guitar
    pico_stdlib
    hardware_pio
    hardware_adc
    tinyusb_device
    tinyusb_board
)

# Enable UART for debugging in PS2 mode, disable USB stdio (we use our own XInput)
pico_enable_stdio_usb(dual_mode_guitar 0)
pico_enable_stdio_uart(dual_mode_guitar 1)

pico_add_extra_outputs(dual_mode_guitar)