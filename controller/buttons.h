#include <stdint.h>

#define PIN_AMOUNT 5U
#define DEBOUNCE_MS 10U

void buttons_init(void);
uint8_t read_buttons(void);