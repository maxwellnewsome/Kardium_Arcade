# Controllers (senders): same source, built once per player

function(add_controller name player_id)
    add_executable(${name} main.c)

    pico_set_program_name(${name} "Kardium Arcade Controller P${player_id}")
    pico_set_program_version(${name} "0.1")

    target_compile_definitions(${name} PRIVATE PLAYER_ID=${player_id})

    pico_enable_stdio_uart(${name} 0)
    pico_enable_stdio_usb(${name} 1)

    target_link_libraries(${name}
            pico_stdlib
            pico_cyw43_arch_none
    )

    pico_add_extra_outputs(${name})
endfunction()

add_controller(controller_p1 1)
add_controller(controller_p2 2)
