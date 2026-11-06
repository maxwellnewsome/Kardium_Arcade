# Controllers (senders): same source, built once per player

find_package(Python3 REQUIRED COMPONENTS Interpreter)
set(GATT_COMPILER ${PICO_SDK_PATH}/lib/btstack/tool/compile_gatt.py)
set(GATT_FILE ${CMAKE_CURRENT_LIST_DIR}/controller.gatt)
set(GATT_DIR ${CMAKE_CURRENT_BINARY_DIR}/generated)
set(GATT_HEADER ${GATT_DIR}/controller.h)

add_custom_command(
    OUTPUT ${GATT_HEADER}                                                                       #what will be output
    DEPENDS ${GATT_FILE}                                                                        #header depends on gatt file, so if it was edited, remake gatt file
    COMMAND ${CMAKE_COMMAND} -E make_directory ${GATT_DIR}
    COMMAND ${Python3_EXECUTABLE} ${GATT_COMPILER} ${GATT_FILE} ${GATT_HEADER}                 #create dir where I want 
    VERBATIM                                                                                    #pass everything exactly ass written. Always include it
)
add_custom_target(controller_gatt DEPENDS ${GATT_HEADER})                                       #creates a named job cmake can run. Also makes sure the .h exists + up to date

function(add_controller name player_id)
    add_executable(${name} main.c buttons.c)
    add_dependencies(${name} controller_gatt) # before building this controller, build controller_gatt

    pico_set_program_name(${name} "Kardium Arcade Controller P${player_id}")
    pico_set_program_version(${name} "0.1")

    target_compile_definitions(${name} PRIVATE PLAYER_ID=${player_id})

    pico_enable_stdio_uart(${name} 0)
    pico_enable_stdio_usb(${name} 1)

    target_link_libraries(${name}
            pico_stdlib
            pico_cyw43_arch_none
            pico_btstack_ble
            pico_btstack_cyw43
    )

    target_compile_options(${name} PRIVATE -Wall -Wextra)
    target_include_directories(${name} PRIVATE 
                        ${CMAKE_CURRENT_LIST_DIR} 
                        ${CMAKE_SOURCE_DIR}
                        ${GATT_DIR})

    pico_add_extra_outputs(${name})
endfunction()

add_controller(controller_p1 1)
add_controller(controller_p2 2)
