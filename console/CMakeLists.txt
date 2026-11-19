# Main console (receiver): GATT client, connects to both controllers

add_executable(console main.c display.c sound.c game.c game_fight.c game_gfx.c game_art.c game_stages.c game_assets_data.c)

pico_set_program_name(console "Kardium Arcade Console")
pico_set_program_version(console "0.1")

pico_enable_stdio_uart(console 0)
pico_enable_stdio_usb(console 1)    # USB serial for debugging (switch back to UART if the display glitches)

target_link_libraries(console
        pico_stdlib
        pico_cyw43_arch_none     # radio chip driver
        pico_btstack_ble         # L2CAP, SMP, ATT, GATT client, GAP
        pico_btstack_cyw43       # HCI transport between the chips
        hardware_pwm             # buzzers (sound.c)
        hardware_dma             # display scanout
        pico_multicore           # display IRQ runs on core 1
)

# Core 1 (display) runs only from RAM after init, so BTstack's flash writes on core 0
# don't need to pause it (pausing it would break the video signal). See display.c.
target_compile_definitions(console PRIVATE PICO_FLASH_ASSUME_CORE1_SAFE=1)

target_compile_options(console    PRIVATE -Wall -Wextra)
target_include_directories(console PRIVATE ${CMAKE_CURRENT_LIST_DIR} ${CMAKE_SOURCE_DIR})

pico_add_extra_outputs(console)
