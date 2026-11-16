// console/main.c
// BLE GATT CLIENT (GAP central). Finds KA-P1 / KA-P2, connects to each,
// subscribes to their Input characteristic, and keeps the latest packet per player.
//
// Per-player flow (one state machine per controller):
//   scan sees advert with our service UUID + name "KA-Pn"  -> gap_connect()
//   connection complete            -> find our service            (W4_SERVICE)
//   service found                  -> find its characteristics    (W4_CHARS)
//   Input + Output found           -> listen + write CCCD = 1     (W4_CCCD)
//   CCCD written                   -> READY: notifications flow in
//   disconnect                     -> slot freed, scan again
//
// Each GATT query answers with zero or more *_RESULT events, then one
// GATT_EVENT_QUERY_COMPLETE. The next step always starts from QUERY_COMPLETE.

#include <stdio.h>
#include <string.h>
#include "pico/stdlib.h"
#include "pico/cyw43_arch.h"
#include "hardware/pwm.h"      // buzzer test: PWM tone
#include "hardware/clocks.h"   // buzzer test: clock_get_hz
#include "btstack.h"
#include "inputs.h"
#include "display.h"

// ---------------- Per-player state ----------------
typedef enum {
    PS_IDLE,         // slot free, nothing connected
    PS_CONNECTING,   // gap_connect() sent, waiting for connection complete
    PS_W4_SERVICE,   // waiting for service discovery
    PS_W4_CHARS,     // waiting for characteristic discovery
    PS_W4_CCCD,      // waiting for "notify on" write to finish
    PS_READY,        // receiving input
} player_state_t;

typedef struct {
    player_state_t               state;
    hci_con_handle_t             con;        // this controller's connection handle
    gatt_client_service_t        service;    // our service's handle range on that controller
    gatt_client_characteristic_t in_char;    // Input characteristic (value handle etc.)
    gatt_client_characteristic_t out_char;   // Output characteristic
    bool                         has_in, has_out;
    gatt_client_notification_t   listener;   // BTstack keeps a pointer: must be long-lived
    Controller_input_t           input;      // latest packet received
} player_t;

static player_t players[KA_MAX_PLAYERS];

static const uint8_t service_uuid[16] = KA_SERVICE_UUID;
static const uint8_t input_uuid[16]   = KA_INPUT_UUID;
static const uint8_t output_uuid[16]  = KA_OUTPUT_UUID;

static btstack_packet_callback_registration_t hci_event_cb;
static bool scanning   = false;
static bool connecting = false;   // only one gap_connect() at a time

// ---------------- Helpers ----------------

// Which player owns this connection? NULL if none.
static player_t *player_by_con(hci_con_handle_t con)
{
    for (int i = 0; i < KA_MAX_PLAYERS; i++) {
        if (players[i].state != PS_IDLE && players[i].con == con) return &players[i];
    }
    return NULL;
}

// Scan only while a slot is free and no connect is in progress.
static void update_scanning(void)
{
    bool slot_free = false;
    for (int i = 0; i < KA_MAX_PLAYERS; i++) {
        if (players[i].state == PS_IDLE) slot_free = true;
    }
    bool want = slot_free && !connecting;
    if (want && !scanning)  gap_start_scan();
    if (!want && scanning)  gap_stop_scan();
    scanning = want;
}

// Advert name "KA-Pn" -> player index n-1. Returns -1 if not one of ours.
static int player_from_advert(const uint8_t *data, uint8_t len)
{
    ad_context_t it;
    for (ad_iterator_init(&it, len, data); ad_iterator_has_more(&it); ad_iterator_next(&it)) {
        if (ad_iterator_get_data_type(&it) != BLUETOOTH_DATA_TYPE_COMPLETE_LOCAL_NAME) continue;
        const uint8_t *name = ad_iterator_get_data(&it);
        uint8_t name_len    = ad_iterator_get_data_len(&it);
        if (name_len != KA_NAME_PREFIX_LEN + 1) return -1;
        if (memcmp(name, KA_NAME_PREFIX, KA_NAME_PREFIX_LEN) != 0) return -1;
        int idx = name[KA_NAME_PREFIX_LEN] - '1';     // '1' -> 0, '2' -> 1
        return (idx >= 0 && idx < KA_MAX_PLAYERS) ? idx : -1;
    }
    return -1;
}

// ---------------- GATT events (discovery steps + notifications) ----------------

static void gatt_handler(uint8_t packet_type, uint16_t channel, uint8_t *packet, uint16_t size)
{
    UNUSED(channel);
    UNUSED(size);
    if (packet_type != HCI_EVENT_PACKET) return;

    switch (hci_event_packet_get_type(packet)) {

        // A controller pushed new input
        case GATT_EVENT_NOTIFICATION: {
            player_t *p = player_by_con(gatt_event_notification_get_handle(packet));
            if (!p) break;
            if (gatt_event_notification_get_value_handle(packet) != p->in_char.value_handle) break;
            if (gatt_event_notification_get_value_length(packet) < sizeof(Controller_input_t)) break;
            memcpy(&p->input, gatt_event_notification_get_value(packet), sizeof(Controller_input_t));
            break;
        }

        // Step 1 result: our service and its handle range
        case GATT_EVENT_SERVICE_QUERY_RESULT: {
            player_t *p = player_by_con(gatt_event_service_query_result_get_handle(packet));
            if (p) gatt_event_service_query_result_get_service(packet, &p->service);
            break;
        }

        // Step 2 results: one event per characteristic in the service
        case GATT_EVENT_CHARACTERISTIC_QUERY_RESULT: {
            player_t *p = player_by_con(gatt_event_characteristic_query_result_get_handle(packet));
            if (!p) break;
            gatt_client_characteristic_t c;
            gatt_event_characteristic_query_result_get_characteristic(packet, &c);
            if (memcmp(c.uuid128, input_uuid, 16) == 0)  { p->in_char  = c; p->has_in  = true; }
            if (memcmp(c.uuid128, output_uuid, 16) == 0) { p->out_char = c; p->has_out = true; }
            break;
        }

        // A query finished: move this player to its next step
        case GATT_EVENT_QUERY_COMPLETE: {
            player_t *p = player_by_con(gatt_event_query_complete_get_handle(packet));
            if (!p) break;
            int n = (int)(p - players) + 1;

            if (gatt_event_query_complete_get_att_status(packet) != ATT_ERROR_SUCCESS) {
                printf("P%d: GATT error, disconnecting\n", n);
                gap_disconnect(p->con);
                break;
            }

            switch (p->state) {
                case PS_W4_SERVICE:
                    if (p->service.start_group_handle == 0) {          // service not on this device
                        printf("P%d: service not found\n", n);
                        gap_disconnect(p->con);
                        break;
                    }
                    p->state = PS_W4_CHARS;
                    gatt_client_discover_characteristics_for_service(&gatt_handler, p->con, &p->service);
                    break;

                case PS_W4_CHARS:
                    if (!p->has_in) {
                        printf("P%d: input characteristic not found\n", n);
                        gap_disconnect(p->con);
                        break;
                    }
                    // Register the listener BEFORE enabling notify, so the first packet isn't missed
                    gatt_client_listen_for_characteristic_value_updates(&p->listener, &gatt_handler, p->con, &p->in_char);
                    p->state = PS_W4_CCCD;
                    gatt_client_write_client_characteristic_configuration(&gatt_handler, p->con, &p->in_char,
                        GATT_CLIENT_CHARACTERISTICS_CONFIGURATION_NOTIFICATION);
                    break;

                case PS_W4_CCCD:
                    p->state = PS_READY;
                    printf("P%d: ready\n", n);
                    if (p->has_out) {                            // light the controller's LED
                        Controller_output_t out = { .led = 1 };
                        gatt_client_write_value_of_characteristic_without_response(
                            p->con, p->out_char.value_handle, sizeof(out), (uint8_t *)&out);
                    }
                    break;

                default:
                    break;
            }
            break;
        }

        default:
            break;
    }
}

// ---------------- HCI / GAP events (stack ready, adverts, connect, disconnect) ----------------

static void packet_handler(uint8_t packet_type, uint16_t channel, uint8_t *packet, uint16_t size)
{
    UNUSED(channel);
    UNUSED(size);
    if (packet_type != HCI_EVENT_PACKET) return;

    switch (hci_event_packet_get_type(packet)) {

        case BTSTACK_EVENT_STATE:
            if (btstack_event_state_get_state(packet) != HCI_STATE_WORKING) break;
            // Scan: passive, interval = window = 48 * 0.625 ms = 30 ms (listen continuously)
            gap_set_scan_parameters(0, 48, 48);
            // Connections we create: 7.5-15 ms interval (6-12 * 1.25 ms), latency 0, timeout 2 s (200 * 10 ms)
            gap_set_connection_parameters(0x0060, 0x0030, 6, 12, 0, 200, 0, 0);
            printf("scanning for controllers\n");
            update_scanning();
            break;

        // Saw an advert from some device
        case GAP_EVENT_ADVERTISING_REPORT: {
            if (connecting) break;
            const uint8_t *data = gap_event_advertising_report_get_data(packet);
            uint8_t len         = gap_event_advertising_report_get_data_length(packet);
            if (!ad_data_contains_uuid128(len, data, service_uuid)) break;   // not a Kardium controller

            int idx = player_from_advert(data, len);
            if (idx < 0 || players[idx].state != PS_IDLE) break;            // unknown name, or slot taken

            bd_addr_t addr;
            gap_event_advertising_report_get_address(packet, addr);
            bd_addr_type_t type = (bd_addr_type_t)gap_event_advertising_report_get_address_type(packet);

            printf("P%d: found %s, connecting\n", idx + 1, bd_addr_to_str(addr));
            players[idx].state = PS_CONNECTING;
            connecting = true;
            update_scanning();                  // stop scanning while we connect
            gap_connect(addr, type);
            break;
        }

        // Connection finished (successfully or not)
        case HCI_EVENT_META_GAP: {
            if (hci_event_gap_meta_get_subevent_code(packet) != GAP_SUBEVENT_LE_CONNECTION_COMPLETE) break;

            player_t *p = NULL;                 // the slot we were connecting
            for (int i = 0; i < KA_MAX_PLAYERS; i++) {
                if (players[i].state == PS_CONNECTING) p = &players[i];
            }
            connecting = false;
            if (!p) { update_scanning(); break; }

            if (gap_subevent_le_connection_complete_get_status(packet) != ERROR_CODE_SUCCESS) {
                printf("P%d: connect failed\n", (int)(p - players) + 1);
                p->state = PS_IDLE;
                update_scanning();
                break;
            }

            // Fresh slot for this connection, then start discovery step 1
            p->con     = gap_subevent_le_connection_complete_get_connection_handle(packet);
            p->has_in  = p->has_out = false;
            memset(&p->service, 0, sizeof(p->service));
            memset(&p->input,   0, sizeof(p->input));
            p->state   = PS_W4_SERVICE;
            gatt_client_discover_primary_services_by_uuid128(&gatt_handler, p->con, service_uuid);

            update_scanning();                  // look for the other controller
            break;
        }

        // A controller dropped
        case HCI_EVENT_DISCONNECTION_COMPLETE: {
            player_t *p = player_by_con(hci_event_disconnection_complete_get_connection_handle(packet));
            if (!p) break;
            if (p->state >= PS_W4_CCCD) gatt_client_stop_listening_for_characteristic_value_updates(&p->listener);
            printf("P%d: disconnected\n", (int)(p - players) + 1);
            p->state = PS_IDLE;
            p->con   = HCI_CON_HANDLE_INVALID;
            memset(&p->input, 0, sizeof(p->input));   // release all buttons
            update_scanning();
            break;
        }

        default:
            break;
    }
}

// ---------------- Game-side access ----------------

// Copy one player's latest input. Takes BTstack's lock because the GATT handler
// writes p->input from the background. Returns false if that player isn't ready.
bool console_get_input(int player_idx, Controller_input_t *out)
{
    async_context_t *ctx = cyw43_arch_async_context();
    async_context_acquire_lock_blocking(ctx);
    bool ready = players[player_idx].state == PS_READY;
    *out = players[player_idx].input;
    async_context_release_lock(ctx);
    return ready;
}

// ---------------- TEMP: buzzer test helper ----------------

// Play a square wave of freq_hz on pin (0 = silence). Pin must be set to GPIO_FUNC_PWM first.
// PWM counter: clk_sys / 64 ticks per second. It counts 0..wrap, so one period = wrap + 1 ticks.
// Output is high for the first half of each period (level = wrap / 2) -> 50% duty square wave.
static void __unused buzzer_tone(uint pin, uint freq_hz)
{
    uint slice = pwm_gpio_to_slice_num(pin);      // which PWM block drives this pin
    if (freq_hz == 0) {
        pwm_set_enabled(slice, false);            // stop toggling = silence
        return;
    }
    uint32_t ticks_per_s = clock_get_hz(clk_sys) / 64;
    uint32_t wrap = ticks_per_s / freq_hz - 1;    // e.g. 150 MHz / 64 / 440 Hz - 1 = 5325
    pwm_set_clkdiv(slice, 64.0f);
    pwm_set_wrap(slice, wrap);
    pwm_set_gpio_level(pin, wrap / 2);
    pwm_set_enabled(slice, true);
}

// Play freq_hz for ms milliseconds (freq_hz = 0 -> rest). Blocks while it plays.
static void __unused buzzer_play(uint pin, uint freq_hz, uint ms)
{
    buzzer_tone(pin, freq_hz);
    sleep_ms(ms);
}

// Lobby: bouncy looping arpeggio (original pattern), repeated until duration_ms is up.
static void __unused sfx_lobby(uint pin, uint duration_ms)
{
    static const uint16_t melody_hz[] = {
        523, 659, 784, 659,   587, 740, 880, 740,   // C E G E | D F# A F#
        523, 659, 784, 1047,  988, 784, 659,   0,   // C E G C | B G E rest
    };
    absolute_time_t end = make_timeout_time_ms(duration_ms);
    uint i = 0;
    while (!time_reached(end)) {
        buzzer_play(pin, melody_hz[i], 110);       // note
        buzzer_play(pin, 0, 15);                   // tiny gap so notes sound separate
        i = (i + 1) % count_of(melody_hz);
    }
    buzzer_tone(pin, 0);
}

// Shooting: repeated "pew" = fast downward pitch sweep, then a short pause.
static void __unused sfx_shoot(uint pin, uint duration_ms)
{
    absolute_time_t end = make_timeout_time_ms(duration_ms);
    while (!time_reached(end)) {
        for (uint f = 2000; f > 300; f = f * 85 / 100) {   // drop 15% per step: ~12 steps
            buzzer_play(pin, f, 6);                         // 12 x 6 ms = ~70 ms per shot
        }
        buzzer_play(pin, 0, 140);                           // gap between shots
    }
    buzzer_tone(pin, 0);
}

// Death: warbling slide down, then three falling low notes.
static void __unused sfx_death(uint pin)
{
    bool high = false;
    for (uint f = 900; f > 120; f = f * 97 / 100) {         // ~66 steps x 25 ms = ~1.6 s slide
        buzzer_play(pin, high ? f + f / 8 : f, 25);         // alternate +12% = wobble
        high = !high;
    }
    buzzer_play(pin, 0, 120);
    buzzer_play(pin, 196, 250);  buzzer_play(pin, 0, 60);   // G3
    buzzer_play(pin, 165, 250);  buzzer_play(pin, 0, 60);   // E3
    buzzer_play(pin, 131, 600);                             // C3, held
    buzzer_tone(pin, 0);
}

// ---------------- TEMP: display test pattern (replace with game_draw) ----------------

// 8 vertical colour bars: black, blue, green, cyan, red, magenta, yellow, white.
// If the colours come out in a different order, the RGB332 bit layout in display.h is off.
static void draw_test_pattern(uint8_t *fb)
{
    for (int y = 0; y < DISPLAY_HEIGHT; y++) {
        for (int x = 0; x < DISPLAY_WIDTH; x++) {
            int bar = x / (DISPLAY_WIDTH / 8);
            fb[y * DISPLAY_WIDTH + x] = RGB332((bar & 4) ? 255 : 0, (bar & 2) ? 255 : 0, (bar & 1) ? 255 : 0);
        }
    }
}

// ---------------- main ----------------

int main(void)
{
    // ---- TEMP: passive piezo buzzer test. Set to 0 (or delete) when done. ----
    // Wiring: GP20 (physical pin 26) -> 100 ohm resistor -> buzzer -> GND (physical pin 28).
    // Plays lobby (5 s) -> shooting (5 s) -> death, pauses 2 s, repeats. Runs forever, so nothing below runs.
#if 0
    #define BUZZER_PIN 20
    gpio_set_function(BUZZER_PIN, GPIO_FUNC_PWM);         // hand the pin to the PWM hardware
    while (true) {
        sfx_lobby(BUZZER_PIN, 5000);
        sfx_shoot(BUZZER_PIN, 5000);
        sfx_death(BUZZER_PIN);
        sleep_ms(2000);
    }
#endif
    // -------------------------------------------------------------------------

    // ---- TEMP: pin continuity test. Set to 0 (or delete) when done. ----
    // Drives TEST_PIN high and stops, so display_init() never takes the pin over.
#if 0
    #define TEST_PIN 0                        // GP0 = physical pin 1. Set to 19 to test the DVI trace (GP19 = pin 25)
    gpio_init(TEST_PIN);
    gpio_set_dir(TEST_PIN, GPIO_OUT);
    gpio_put(TEST_PIN, 1);                    // 3.3 V on TEST_PIN
    while (true) { tight_loop_contents(); }   // stop here
#endif
    // ---------------------------------------------------------------------

    // 126 MHz -> HSTX 252 Mbps -> exact 640x480 @ 60 Hz. Must come first:
    // UART baud and the radio's SPI timing are calculated from this clock.
    set_sys_clock_khz(126000, true);

    stdio_init_all();   // console prints over UART (see console/CMakeLists.txt)

    display_init();     // start DVI output (runs in the background from the DMA IRQ)

    for (int i = 0; i < KA_MAX_PLAYERS; i++) players[i].con = HCI_CON_HANDLE_INVALID;

    if (cyw43_arch_init() != 0) {
        printf("radio init failed\n");
        return -1;
    }

    l2cap_init();
    sm_init();
    sm_set_io_capabilities(IO_CAPABILITY_NO_INPUT_NO_OUTPUT);
    att_server_init(NULL, NULL, NULL);   // empty server: answers if a controller ever asks us something
    gatt_client_init();                  // GATT client: discovery, CCCD write, notifications

    hci_event_cb.callback = &packet_handler;
    hci_add_event_handler(&hci_event_cb);

    hci_power_control(HCI_POWER_ON);

    // Game loop stand-in: print each player's buttons when they change, and draw a test pattern.
    // Replace with: game_update(); game_draw(display_back_buffer()); display_swap();
    Controller_input_t last[KA_MAX_PLAYERS] = {0};
    while (true) {
        for (int i = 0; i < KA_MAX_PLAYERS; i++) {
            Controller_input_t in;
            if (!console_get_input(i, &in)) continue;
            if (in.buttons == last[i].buttons) continue;

            printf("P%d:%s%s%s%s%s\n", i + 1,
                   (in.buttons & BTN_LEFT)   ? " LEFT"   : "",
                   (in.buttons & BTN_RIGHT)  ? " RIGHT"  : "",
                   (in.buttons & BTN_JUMP)   ? " JUMP"   : "",
                   (in.buttons & BTN_CROUCH) ? " CROUCH" : "",
                   (in.buttons & BTN_SHOOT)  ? " SHOOT"  : "");
            last[i] = in;
        }
        draw_test_pattern(display_back_buffer());
        display_swap();     // waits for vblank -> loop runs at 60 fps
    }
}
