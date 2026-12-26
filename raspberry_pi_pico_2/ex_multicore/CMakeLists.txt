cmake_minimum_required(VERSION 3.13)

set(CMAKE_C_STANDARD 11)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# == DO NOT EDIT THE FOLLOWING LINES for the Raspberry Pi Pico VS Code Extension to work ==
if(WIN32)
    set(USERHOME $ENV{USERPROFILE})
else()
    set(USERHOME $ENV{HOME})
endif()
set(sdkVersion 2.3.1)
set(toolchainVersion 15_2_Rel1)
set(picotoolVersion 2.3.1)
set(picoVscode ${USERHOME}/.pico-sdk/cmake/pico-vscode.cmake)
if (EXISTS ${picoVscode})
    include(${picoVscode})
endif()
# ====================================================================================

# Raspberry Pi Pico 2 W. Use pico2 for the one without wireless; both are RP2350, which is what this example
# is about. On the W the LED hangs off the CYW43 instead of a pin, so portLed() has nothing to light.
set(PICO_BOARD pico2_w CACHE STRING "Board type")

# The VS Code extension sets PICO_SDK_PATH above. Without the extension, export PICO_SDK_PATH, or let this
# fetch the SDK by setting PICO_SDK_FETCH_FROM_GIT.
include(pico_sdk_import.cmake)

project(ex_multicore C CXX ASM)

pico_sdk_init()

# pif sits beside pif-example by default. Override with -DPIF_DIR=/path/to/pif.
set(PIF_DIR "${CMAKE_CURRENT_LIST_DIR}/../../../pif" CACHE PATH "Root of the pif repository")
if (NOT EXISTS "${PIF_DIR}/include/core/pif.h")
    message(FATAL_ERROR "PIF_DIR does not hold pif: ${PIF_DIR}")
endif ()

add_executable(ex_multicore
    main.c
    app_main_core0.c
    app_main_core1.c
    app_cmd.c
    port_main.c
    ${PIF_DIR}/source/communication/pif_transport.c
    ${PIF_DIR}/source/communication/pif_uart.c
    ${PIF_DIR}/source/core/pif.c
    ${PIF_DIR}/source/core/pif_log.c
    ${PIF_DIR}/source/core/pif_obj_array.c
    ${PIF_DIR}/source/core/pif_ring_buffer.c
    ${PIF_DIR}/source/core/pif_ring_record.c
    ${PIF_DIR}/source/core/pif_task.c
    ${PIF_DIR}/source/core/pif_task_manager.c
    ${PIF_DIR}/source/core/pif_timer.c
    ${PIF_DIR}/source/core/pif_timer_manager.c
)

# This folder comes first so that pif.h finds the pif_conf.h of this example.
target_include_directories(ex_multicore PRIVATE
    ${CMAKE_CURRENT_LIST_DIR}
    ${PIF_DIR}/include
)

target_link_libraries(ex_multicore
    pico_stdlib
    pico_multicore
)

pico_enable_stdio_usb(ex_multicore 1)
pico_enable_stdio_uart(ex_multicore 1)

pico_add_extra_outputs(ex_multicore)
