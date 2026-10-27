#include <stdio.h>
#include "pico/stdlib.h"
#include "pico/cyw43_arch.h"

#ifndef PLAYER_ID
#error "PLAYER_ID must be set by CMake (controller_p1 / controller_p2)"
#endif

int main()
{
    stdio_init_all();

    // Brings up the CYW43 radio chip (also drives the onboard LED)
    if (cyw43_arch_init()) {
        printf("controller P%d: cyw43 init failed\n", PLAYER_ID);
        return 1;
    }
    printf("controller P%d: up\n", PLAYER_ID);

    // Blink PLAYER_ID times, then pause, so you can tell the boards apart
    while (true) {
        for (int i = 0; i < PLAYER_ID; i++) {
            cyw43_arch_gpio_put(CYW43_WL_GPIO_LED_PIN, 1);
            sleep_ms(150);
            cyw43_arch_gpio_put(CYW43_WL_GPIO_LED_PIN, 0);
            sleep_ms(150);
        }
        sleep_ms(1000);
    }
}
