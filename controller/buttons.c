#include <stdio.h>
#include "pico/stdlib.h"
#include "pico/cyw43_arch.h"
#include "pico/btstack_cyw43.h"
#include "btstack.h"
#include "protocol.h"
#include "buttons.h"

static const uint8_t INPUT_PINS[] = {2,5,4,3,18}; //left, right, jump, crouch, shoot


void buttons_init(void){
    for(uint i = 0; i < PIN_AMOUNT; i++){
        gpio_init(INPUT_PINS[i]);
        gpio_set_dir(INPUT_PINS[i], GPIO_IN); //make it an input
        gpio_pull_down(INPUT_PINS[i]); //0 at rest
        gpio_set_input_enabled(INPUT_PINS[i], false); //input off between reads (RP2350-E9: pin sticks high otherwise)

    }
}

uint8_t read_buttons(void){
    uint8_t bits = 0;
    for(uint i = 0; i < PIN_AMOUNT; i++) gpio_set_input_enabled(INPUT_PINS[i], true);   //input on just to read
    busy_wait_us(1); //let the input settle
    for(uint i = 0; i < PIN_AMOUNT; i++){
        if(gpio_get(INPUT_PINS[i])){
            bits |= 1U << i;
        }
    }
    for(uint i = 0; i < PIN_AMOUNT; i++) gpio_set_input_enabled(INPUT_PINS[i], false);  //off again so the pull-down can drain the pin
    return bits;
}



