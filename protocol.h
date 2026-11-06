#pragma once
#include <stdint.h>

#define KA_NAME_PREFIX "KA-P"

/*
* - Controllers will advertise with KA_NAME_PREFIX + the player number eg. KA-P1
* - Controllers pack the data as a msg_frame_t, and the console will read the data with the exact same struct type
*/

typedef struct __attribute__((packed)){
    uint8_t buttons;
}controller_input_t;