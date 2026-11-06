#include <stdio.h>
#include "pico/stdlib.h"
#include "pico/cyw43_arch.h"
#include "protocol.h"

int main()
{
    stdio_init_all();

    // Brings up the CYW43 radio chip (also drives the onboard LED)
    if (cyw43_arch_init()) {
        printf("console: cyw43 init failed\n");
        return 1;
    }
    printf("console: up\n");

    bool led = false;
    while (true) {
        led = !led;
        cyw43_arch_gpio_put(CYW43_WL_GPIO_LED_PIN, led);
        sleep_ms(500);
    }
}
