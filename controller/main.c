#include <stdio.h>
#include "pico/stdlib.h"
#include "btstack.h"
#include "protocol.h"
#include "buttons.h"
#include "controller.h"

#ifndef PLAYER_ID
#error "PLAYER_ID must be set by CMake (controller_p1 / controller_p2)"
#endif

// ------------ GLOBALS --------------//

static hci_con_handle_t con_handle = HCI_CON_HANDLE_INVALID; // connection handle (4 byte handle). No connection = 0xFFFF
static bool notify_enabled = false;                          //this var is modified in a write callback


int main()
{
    stdio_init_all(); //initializes standard IO channels labeled in CMake (USB - allows printing to terminal)
    if(!stdio_usb_connected()) sleep_ms(10);
    buttons_init();
   
}
