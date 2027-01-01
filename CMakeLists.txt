# Sound Blaster - Pico Controller. Use tools/build.sh, or:
#   cmake -G Ninja -B build/pico -DPICO_SDK_PATH=... -DPICO_TINYUSB_PATH=... && ninja -C build/pico
cmake_minimum_required(VERSION 3.13)
set(PICO_BOARD pico_w)
include(${PICO_SDK_PATH}/external/pico_sdk_import.cmake)
project(sound_blaster_pico_controller C CXX ASM)
set(CMAKE_C_STANDARD 11)
pico_sdk_init()

file(STRINGS VERSION FIRMWARE_VERSION LIMIT_COUNT 1)
find_package(Python3 REQUIRED COMPONENTS Interpreter)
set(WARN -Wall -Wextra -Wno-format-truncation -Wstack-usage=1200)
file(GLOB CORE ${CMAKE_CURRENT_LIST_DIR}/core/*.c)

# --- bootloader: the first 16 KB, runs from RAM
add_executable(boot boot/boot.c core/image.c platform/pico/flash.c)
target_include_directories(boot PRIVATE core platform/pico)
target_link_libraries(boot PRIVATE pico_stdlib hardware_flash hardware_watchdog)
pico_set_binary_type(boot copy_to_ram)
pico_enable_stdio_uart(boot 0)
pico_enable_stdio_usb(boot 0)
pico_add_extra_outputs(boot)

# --- application: behind the bootloader; the top 24 KB of RAM belong to the recorder
set(RECORDER_SIZE 24576)
math(EXPR APP_RAM "256 * 1024 - ${RECORDER_SIZE}")
file(WRITE ${CMAKE_BINARY_DIR}/app_ld/memory_flash.incl "MEMORY\n{\n    FLASH(rx) : ORIGIN = 0x10004000, LENGTH = 0xA0000\n}\n")
set(PAGE ${CMAKE_BINARY_DIR}/generated/page.h)
add_custom_command(OUTPUT ${PAGE} COMMAND Python3::Interpreter ${CMAKE_CURRENT_LIST_DIR}/tools/page.py ${CMAKE_CURRENT_LIST_DIR}/web/index.html ${PAGE}
  DEPENDS tools/page.py web/index.html)
add_executable(app platform/pico/main.c platform/pico/usb.c platform/pico/net.c platform/pico/web.c platform/pico/flash.c ${CORE} ${PAGE})
target_include_directories(app PRIVATE core platform/pico ${CMAKE_BINARY_DIR}/generated)
target_compile_definitions(app PRIVATE FIRMWARE_VERSION="${FIRMWARE_VERSION}" PICO_STACK_SIZE=0x1000 RECORDER_SIZE=${RECORDER_SIZE}
  CYW43_DEFAULT_IP_AP_ADDRESS=LWIP_MAKEU32\(192,168,73,1\) CYW43_DEFAULT_IP_AP_GATEWAY=LWIP_MAKEU32\(192,168,73,1\))
target_link_libraries(app PRIVATE pico_stdlib pico_unique_id hardware_flash hardware_watchdog
  pico_cyw43_arch_lwip_poll pico_lwip_mdns tinyusb_host)
pico_add_linker_script_override_path(app ${CMAKE_BINARY_DIR}/app_ld FILES memory_flash.incl)
pico_set_linker_script_var(app RAM_LENGTH ${APP_RAM})
target_link_options(app PRIVATE -Wl,--print-memory-usage ${CMAKE_CURRENT_LIST_DIR}/platform/pico/recorder.ld)
pico_enable_stdio_uart(app 1)
pico_enable_stdio_usb(app 0)
pico_add_extra_outputs(app)

set_source_files_properties(${CORE} boot/boot.c platform/pico/main.c platform/pico/usb.c platform/pico/net.c platform/pico/web.c platform/pico/flash.c
  PROPERTIES COMPILE_OPTIONS "${WARN}")

# --- what a person gets: one file for the first time over USB, one for updates over Wi-Fi
add_custom_target(firmware ALL
  COMMAND Python3::Interpreter ${CMAKE_CURRENT_LIST_DIR}/tools/image.py $<TARGET_FILE_DIR:boot>/boot.bin $<TARGET_FILE_DIR:app>/app.bin ${FIRMWARE_VERSION} ${CMAKE_BINARY_DIR}
  DEPENDS boot app)
