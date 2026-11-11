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
static Controller_input_t input;
static btstack_packet_callback_registration_t hci_event_cb;  //struct from btstack_defines.h
static att_service_handler_t service_handler;                //connects rows to a range to (start to end handle (UUID))
static btstack_context_callback_registration_t send_request; //filled when request should be sent, added to function that will send when ready

static const uint8_t adv_data[] = { //a byte array broadcasted while controller is waiting to be found
    0x02, BLUETOOTH_DATA_TYPE_FLAGS, 0x06, //block 1: flags
    0x08, BLUETOOTH_DATA_TYPE_COMPLETE_LOCAL_NAME, 'C', 'T', 'R', 'L', '_', '0' + PLAYER_ID, //block 2: the name
    0x11, BLUETOOTH_DATA_TYPE_COMPLETE_LIST_OF_128_BIT_SERVICE_CLASS_UUIDS, 0xEC, 0xFE, 0x4D, //block 3: the UUID of the controller service
    0x25, 0x76, 0x9A, 0xB3, 0x8A, 0x94, 0x42, 0x57, 0xD3, 0xFF, 0x06, 0xE6, 0xDF //UUID in little endian (lowest byte read first)
};

static void packet_handler(uint8_t packet_type, uint16_t channel, uint8_t *packet, uint16_t size){
    if(packet_type != HCI_EVENT_PACKET) return;

    switch(hci_event_packet_get_type(packet)){
        case BTSTACK_EVENT_STATE : {
            if(hci_event_packet_get_state(packet) ==  HCI_STATE_WORKING){
                //todo : start advertising
                bd_addr_t null_addr = {0}; //6 byte array
                gap_advertisements_set_params(160, 160, 0, 0, null_addr, 0x07, 0); 
                /*
                    160*0.0625ms = 100ms, same, anyone may connect, 
                    unused, bits 0,1,2 advertise all 3 channels (37,38,39), accepts all
                */
               gap_advertisements_set_data(sizeof(adv_data), (uint8_t *)adv_data);
               gap_advertisements_enable(1);
            }
        }
            break;
        case ATT_EVENT_CONNECTED : 
            con_handle = att_event_connected_get_handle(packet); //current connection
            break;
        case ATT_EVENT_DISCONNECTED :
            con_handle = HCI_CON_HANDLE_INVALID; //nobody connected anymore
            notify_enabled = false;
            break;
    }
}


int main()
{
    cyw43_arch_init(); //boots wireless chip
    l2cap_init();
    sm_init(); //initializes security manager
    att_server_init(profile_data, NULL, NULL);
    att_server_register_service_handler(&service_handler);
    hci_add_event_handler(&send_request);
    att_server_register_packet_handler(&hci_event_cb);
    hci_power_control(HCI_POWER_ON);

}
