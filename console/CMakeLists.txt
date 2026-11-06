# Main console (receiver)

add_executable(console main.c)

pico_set_program_name(console "Kardium Arcade Console")
pico_set_program_version(console "0.1")

pico_enable_stdio_uart(console 1)
pico_enable_stdio_usb(console 0)

target_link_libraries(console
        pico_stdlib
        pico_cyw43_arch_none
)

target_compile_options(console    PRIVATE -Wall -Wextra)
target_include_directories(console PRIVATE ${CMAKE_CURRENT_LIST_DIR} ${CMAKE_SOURCE_DIR})

pico_add_extra_outputs(console)
