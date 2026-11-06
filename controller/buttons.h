#include <stdint.h>

#define PIN_AMOUNT (sizeof INPUT_PINS / sizeof INPUT_PINS[0])

void buttons_init(void);
uint8_t read_buttons(void);