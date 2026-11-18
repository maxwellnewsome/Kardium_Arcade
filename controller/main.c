// controller/main.c
// BLE GATT SERVER (GAP peripheral). Advertises as KA-P<id>, waits for the
// console, then pushes button state as notifications whenever it changes.
//
// Event flow:
//   boot -> HCI_STATE_WORKING          -> start advertising
//   console connects                   -> ATT_EVENT_CONNECTED
//   console writes CCCD = 1            -> write_cb sets notify_enabled
//   buttons change (poll timer)        -> request a send slot
//   send slot free                     -> send_input() -> att_server_notify()
//   console disconnects                -> reset, BTstack resumes advertising

#include <stdio.h>
#include "pico/stdlib.h"
#include "pico/cyw43_arch.h"   // cyw43_arch_init(), onboard LED
#include "btstack.h"           // all BTstack APIs
#include "controller.h"        // GENERATED from controller.gatt: profile_data[] + handles
#include "protocol.h"          // shared packet structs + UUIDs
#include "buttons.h"

#ifndef PLAYER_ID
#error "PLAYER_ID must be set by CMake (controller_p1 / controller_p2)"
#endif

// ---------------- Handles (short names for the generated macros) ----------------
#define SERVICE_START   ATT_SERVICE_dfe606ff_d357_4294_8ab3_9a76254dfeec_START_HANDLE
#define SERVICE_END     ATT_SERVICE_dfe606ff_d357_4294_8ab3_9a76254dfeec_END_HANDLE
#define INPUT_VALUE     ATT_CHARACTERISTIC_dfe607ff_d357_4294_8ab3_9a76254dfeec_01_VALUE_HANDLE
#define INPUT_CCCD      ATT_CHARACTERISTIC_dfe607ff_d357_4294_8ab3_9a76254dfeec_01_CLIENT_CONFIGURATION_HANDLE
#define OUTPUT_VALUE    ATT_CHARACTERISTIC_dfe608ff_d357_4294_8ab3_9a76254dfeec_01_VALUE_HANDLE

#define POLL_MS 2   // how often buttons are read

// Button logger: prints every debounced press/release over USB serial.
// Works with or without the console connected. Set to 0 to silence.
#ifndef LOG_BUTTONS
#define LOG_BUTTONS 1
#endif

#if LOG_BUTTONS
static const char *const BTN_NAMES[PIN_AMOUNT] = { "LEFT", "RIGHT", "JUMP", "CROUCH", "SHOOT" };

// changed = bits that flipped this poll, state = new button state
static void log_buttons(uint8_t changed, uint8_t state)
{
    for (uint8_t i = 0U; i < PIN_AMOUNT; i++) {
        uint8_t mask = 1U << i;
        if (changed & mask) {
            printf("[%7lu ms] %-6s %s   (held: 0x%02X)\n",
                   (unsigned long)to_ms_since_boot(get_absolute_time()),
                   BTN_NAMES[i], (state & mask) ? "DOWN" : "up", state);
        }
    }
}
#endif

static uint32_t last_press_time[PIN_AMOUNT] = {0};

// ---------------- State ----------------
static hci_con_handle_t   con_handle     = HCI_CON_HANDLE_INVALID; // who to notify (INVALID = nobody)
static bool               notify_enabled = false;  // console wrote CCCD = 1?
static bool               send_pending   = false;  // already waiting for a send slot?
static Controller_input_t input;                   // packet we send (button bits)

// BTstack keeps pointers to these, so they must live forever (global, not local)
static btstack_packet_callback_registration_t  hci_event_cb;    // HCI events -> packet_handler
static att_service_handler_t                   service_handler; // our rows -> read_cb / write_cb
static btstack_context_callback_registration_t send_request;    // "call send_input when I can send"
static btstack_timer_source_t                  poll_timer;      // periodic button read

// ---------------- Advert (max 31 bytes): [len][type][data] blocks ----------------
static const uint8_t adv_data[] = {
    // flags: general discoverable, BLE only
    0x02, BLUETOOTH_DATA_TYPE_FLAGS, 0x06,
    // name: "KA-P1" / "KA-P2" (KA_NAME_PREFIX + player)   len 6 = 1 type + 5 chars
    0x06, BLUETOOTH_DATA_TYPE_COMPLETE_LOCAL_NAME, 'K','A','-','P', '0' + PLAYER_ID,
    // service UUID, REVERSED (little-endian). Must match the service in controller.gatt
    0x11, BLUETOOTH_DATA_TYPE_COMPLETE_LIST_OF_128_BIT_SERVICE_CLASS_UUIDS,
    0xEC, 0xFE, 0x4D, 0x25, 0x76, 0x9A, 0xB3, 0x8A,
    0x94, 0x42, 0x57, 0xD3, 0xFF, 0x06, 0xE6, 0xDF,
};

// ---------------- Sending ----------------

// Called by BTstack when a send slot is free (never call att_server_notify elsewhere).
// Sends the CURRENT value of input, so changes made while waiting are included.
static void send_input(void *context)
{
    UNUSED(context);
    send_pending = false;
    if (!notify_enabled) return;          // console unsubscribed while we waited
    att_server_notify(con_handle, INPUT_VALUE, (uint8_t *)&input, sizeof(input));
}

// Ask BTstack to call send_input as soon as it can. One request at a time.
static void request_send(void)
{
    if (!notify_enabled || send_pending) return;
    send_pending = true;
    send_request.callback = &send_input;
    att_server_register_can_send_now_callback(&send_request, con_handle);
}

// Runs every POLL_MS inside BTstack's context, so it can call BTstack directly (no lock).
static void poll_buttons(btstack_timer_source_t *ts)
{
    uint8_t now = read_buttons();
    uint32_t time_now = to_ms_since_boot(get_absolute_time());
    bool can_send = false;
    uint8_t before = input.buttons;
    if (now != input.buttons) {           // only go through loop if anything changed
        for(uint8_t i = 0U; i < PIN_AMOUNT; i++){
            uint8_t mask = 1U << i;
            uint8_t bit_now = now & mask;
            
            if(bit_now != (input.buttons & mask)){
                if(time_now - last_press_time[i] >= DEBOUNCE_MS){
                    last_press_time[i] = time_now;
                    input.buttons ^= mask; //flip bit
                    can_send = true; //only send on acceptable change
                }
            }
        }
#if LOG_BUTTONS
        if(can_send) log_buttons(before ^ input.buttons, input.buttons);
#endif
        if(can_send) request_send();
        can_send = false;
    }
    btstack_run_loop_set_timer(ts, POLL_MS);   // re-arm: timers are one-shot
    btstack_run_loop_add_timer(ts);
}

// ---------------- ATT callbacks (console touches one of our dynamic rows) ----------------

// Console READS a row. Use the helpers: they handle offset and the "how long?" query (buffer == NULL).
static uint16_t read_cb(hci_con_handle_t con, uint16_t attribute_handle,
                        uint16_t offset, uint8_t *buffer, uint16_t buffer_size)
{
    UNUSED(con);
    if (attribute_handle == INPUT_VALUE) {
        return att_read_callback_handle_blob((const uint8_t *)&input, sizeof(input), offset, buffer, buffer_size);
    }
    if (attribute_handle == INPUT_CCCD) {
        uint16_t cccd = notify_enabled ? GATT_CLIENT_CHARACTERISTICS_CONFIGURATION_NOTIFICATION : 0;
        return att_read_callback_handle_little_endian_16(cccd, offset, buffer, buffer_size);
    }
    return 0;
}

// Console WRITES a row. Return 0 = success.
static int write_cb(hci_con_handle_t con, uint16_t attribute_handle, uint16_t transaction_mode,
                    uint16_t offset, uint8_t *buffer, uint16_t buffer_size)
{
    UNUSED(transaction_mode);
    UNUSED(offset);

    if (attribute_handle == INPUT_CCCD && buffer_size >= 2) {
        // Console turned notifications on (1) or off (0)
        notify_enabled = (little_endian_read_16(buffer, 0) == GATT_CLIENT_CHARACTERISTICS_CONFIGURATION_NOTIFICATION);
        con_handle = con;                 // remember who to send to
        printf("notify %s\n", notify_enabled ? "ON" : "OFF");
        if (notify_enabled) request_send(); // send current state right away
    }
    else if (attribute_handle == OUTPUT_VALUE && buffer_size >= sizeof(Controller_output_t)) {
        // Console sent a command
        const Controller_output_t *out = (const Controller_output_t *)buffer;
        cyw43_arch_gpio_put(CYW43_WL_GPIO_LED_PIN, out->led);
    }
    return 0;
}

// ---------------- Events (HCI + ATT) ----------------

static void packet_handler(uint8_t packet_type, uint16_t channel, uint8_t *packet, uint16_t size)
{
    UNUSED(channel);
    UNUSED(size);
    if (packet_type != HCI_EVENT_PACKET) return;

    switch (hci_event_packet_get_type(packet)) {

        case BTSTACK_EVENT_STATE: {
            // Fires several times during startup; act only once the radio is ready
            if (btstack_event_state_get_state(packet) != HCI_STATE_WORKING) break;

            bd_addr_t null_addr = {0};    // unused (only for directed adverts)
            // 160 * 0.625 ms = 100 ms interval, connectable undirected, channels 37/38/39, accept anyone
            gap_advertisements_set_params(160, 160, 0, 0, null_addr, 0x07, 0);
            gap_advertisements_set_data(sizeof(adv_data), (uint8_t *)adv_data);
            gap_advertisements_enable(1);
            printf("advertising as " KA_NAME_PREFIX "%d\n", PLAYER_ID);
            break;
        }

        case ATT_EVENT_CONNECTED:
            con_handle = att_event_connected_get_handle(packet);
            printf("connected\n");
            break;

        case ATT_EVENT_DISCONNECTED:
            // Notify setting belongs to the old connection: wipe everything
            con_handle     = HCI_CON_HANDLE_INVALID;
            notify_enabled = false;
            send_pending   = false;
            cyw43_arch_gpio_put(CYW43_WL_GPIO_LED_PIN, 0);
            printf("disconnected\n");
            // BTstack resumes advertising on its own after a disconnect
            break;

        default:
            break;
    }
}

// ---------------- main ----------------

int main(void)
{
    stdio_init_all();
    for (int i = 0; i < 200 && !stdio_usb_connected(); i++) sleep_ms(10);  // wait up to 2 s for serial
    buttons_init();
    printf("controller P%d boot, buttons idle = 0x%02X (expect 0x00)\n", PLAYER_ID, read_buttons());

    // PHY + link layer: boot the CYW43439 (also hooks BTstack to it)
    if (cyw43_arch_init() != 0) {
        printf("radio init failed\n");
        return -1;
    }

    l2cap_init();                                 // L2CAP: message sorter
    sm_init();                                    // SMP: present, unused
    att_server_init(profile_data, NULL, NULL);    // ATT: load our table

    // GATT: send reads/writes on our service's rows to our callbacks
    service_handler.start_handle   = SERVICE_START;
    service_handler.end_handle     = SERVICE_END;
    service_handler.read_callback  = &read_cb;
    service_handler.write_callback = &write_cb;
    att_server_register_service_handler(&service_handler);

    // Events -> packet_handler
    hci_event_cb.callback = &packet_handler;
    hci_add_event_handler(&hci_event_cb);         // HCI events (stack ready)
    att_server_register_packet_handler(&packet_handler); // ATT events (connect/disconnect)

    // Button polling runs as a BTstack timer, so all BLE code runs in one context
    btstack_run_loop_set_timer_handler(&poll_timer, &poll_buttons);
    btstack_run_loop_set_timer(&poll_timer, POLL_MS);
    btstack_run_loop_add_timer(&poll_timer);

    hci_power_control(HCI_POWER_ON);              // HCI: start the radio (LAST)

    // BTstack runs in the background; nothing to do here
    while (true) {
        sleep_ms(1000);
    }
}
