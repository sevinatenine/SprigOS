cmake_minimum_required(VERSION 3.13)
set(PICO_BOARD pico)   # Sprig's Pico W runs this fine; we don't use WiFi
include($ENV{PICO_SDK_PATH}/external/pico_sdk_import.cmake)
project(sprigos C CXX ASM)
set(CMAKE_C_STANDARD 11)
pico_sdk_init()

add_executable(sprigos
  src/gfx.c
  src/audio.c
  src/os.c
  src/apps.c
  src/app_js.c
  src/gb.c            # Game Boy (DMG) emulator core
  src/app_gb.c
  src/smf.c
  src/app_media.c
  src/app_files.c
  src/ui.c
  src/boot.c
  src/theme.c
  src/settings.c
  src/app_settings.c
  # USB flash drive: block device -> FAT reader -> USB mass storage
  src/flashdisk.c
  src/sd.c            # microSD card (SPI mode, shares SPI0 with the display)
  src/fs.c
  src/usb_msc.c
  src/usb_descriptors.c
)

target_include_directories(sprigos PRIVATE ${CMAKE_CURRENT_LIST_DIR}/src) # tusb_config.h lives in src/
set_source_files_properties(src/gb.c PROPERTIES
  COMPILE_DEFINITIONS GB_PICO
  COMPILE_OPTIONS "-O3"
) # optimise the CPU/PPU hot paths; GB_FAST places them in RAM

target_compile_definitions(sprigos PRIVATE
  PICO_FLASH_SIZE_BYTES=2097152
  PICO_STACK_SIZE=0x1000
)
target_link_libraries(sprigos
  pico_stdlib pico_multicore pico_flash pico_unique_id
  hardware_spi hardware_pwm hardware_pio hardware_dma hardware_irq hardware_gpio hardware_vreg hardware_clocks hardware_flash
  tinyusb_device
)
pico_generate_pio_header(sprigos ${CMAKE_CURRENT_LIST_DIR}/src/sprig_i2s.pio)
# The USB port is now the Sprig drive (mass storage), so the CDC serial console is off.
pico_enable_stdio_usb(sprigos 0)
pico_enable_stdio_uart(sprigos 0)
pico_add_extra_outputs(sprigos)

# Sprig game engine (JerryScript + Spade). Needs libjerry-core.a: run tools/build_jerry.sh once.
# Without it SprigOS still builds and Sprig Games shows "JS ENGINE NOT LINKED".
set(JS_LIB ${CMAKE_CURRENT_LIST_DIR}/src/js/jerry/lib/libjerry-core.a)
if(EXISTS ${JS_LIB})
  message(STATUS "Sprig JS engine: ON")
  target_sources(sprigos PRIVATE src/sprig_js.c src/js/js_port.c)
  target_include_directories(sprigos PRIVATE ${CMAKE_CURRENT_LIST_DIR}/src/js ${CMAKE_CURRENT_LIST_DIR}/src/js/jerry/include)
  target_link_libraries(sprigos ${JS_LIB} m)
  set_source_files_properties(src/sprig_js.c PROPERTIES COMPILE_OPTIONS "-Wno-unused-function;-Wno-unused-variable;-Wno-unused-parameter")
else()
  message(WARNING "Sprig JS engine: OFF (run tools/build_jerry.sh to enable Sprig games)")
endif()

# Flash map (2 MB): the whole chip is firmware now (the USB drive / file browser use the microSD card).
#   0x000000-0x1FEFFF  firmware
#   0x1FF000-0x1FFFFF  saved settings: one 4 KB sector, survives re-flashing
# (FLASH_DRIVE 1 in src/flashdisk.h restores the old 1.25 MB flash drive at 0x0C0000.)
