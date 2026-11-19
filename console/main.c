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
#include "hardware/clocks.h"    // set_sys_clock_khz
#include "btstack.h"
#include "inputs.h"
#include "display.h"
#include "game.h"
#include "sound.h"
#include "game_gfx.h"      // TEMP: draw benchmark
#include "game_art.h"
#include "game_stages.h"
#include "game_colors.h"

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

// gap_connect() has no timeout of its own. If the controller vanishes between its
// advert and the connect, we'd wait forever with scanning off. Cancel after this long.
#define CONNECT_TIMEOUT_MS 3000

// Print every button change received from a controller (USB serial). Set to 0 to silence.
#ifndef LOG_INPUTS
#define LOG_INPUTS 1
#endif
static btstack_timer_source_t connect_timer;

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

// Connect took too long: cancel it. BTstack then reports a LE connection complete
// with an error status, and the normal "connect failed" path frees the slot and rescans.
static void connect_timeout(btstack_timer_source_t *ts)
{
    UNUSED(ts);
    if (!connecting) return;
    printf("connect timeout, cancelling\n");
    gap_connect_cancel();
}

// Write "LED on" to a controller. Write-without-response needs a free send buffer;
// if there isn't one, BTstack fires GATT_EVENT_CAN_WRITE_WITHOUT_RESPONSE when there is,
// and gatt_handler calls this again.
static void gatt_handler(uint8_t packet_type, uint16_t channel, uint8_t *packet, uint16_t size);

static void send_led_on(player_t *p)
{
    Controller_output_t out = { .led = 1 };
    uint8_t status = gatt_client_write_value_of_characteristic_without_response(
        p->con, p->out_char.value_handle, sizeof(out), (uint8_t *)&out);
    if (status != ERROR_CODE_SUCCESS) {
        gatt_client_request_can_write_without_response_event(&gatt_handler, p->con);
    }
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
            uint8_t before = p->input.buttons;   // for LOG_INPUTS: what changed
            memcpy(&p->input, gatt_event_notification_get_value(packet), sizeof(Controller_input_t));
#if LOG_INPUTS
            // One line per button that changed, same format as the controller's logger
            static const char *const names[] = { "LEFT", "RIGHT", "JUMP", "CROUCH", "SHOOT" };
            uint8_t changed = before ^ p->input.buttons;
            for (int i = 0; i < 5; i++) {
                uint8_t mask = 1U << i;
                if (!(changed & mask)) continue;
                printf("[%7lu ms] P%d %-6s %s   (held: 0x%02X)\n", (unsigned long)to_ms_since_boot(get_absolute_time()),
                       (int)(p - players) + 1, names[i], (p->input.buttons & mask) ? "DOWN" : "up", p->input.buttons);
            }
#endif
            break;
        }

        // Send buffer freed up after send_led_on() found it full: retry the LED write
        case GATT_EVENT_CAN_WRITE_WITHOUT_RESPONSE: {
            player_t *p = player_by_con(gatt_event_can_write_without_response_get_handle(packet));
            if (p && p->state == PS_READY && p->has_out) send_led_on(p);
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
                    if (p->has_out) send_led_on(p);              // light the controller's LED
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
            // Passive scan 20 ms out of every 100 ms (units of 0.625 ms). Scanning 100% of the time
            // made the radio process every nearby BLE advert and stole a big share of the CPU.
            // Controllers advertise every 100 ms, so they are still found within about a second.
            gap_set_scan_parameters(0, 160, 32);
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

            btstack_run_loop_set_timer_handler(&connect_timer, &connect_timeout);
            btstack_run_loop_set_timer(&connect_timer, CONNECT_TIMEOUT_MS);
            btstack_run_loop_add_timer(&connect_timer);
            break;
        }

        // Connection finished (successfully or not)
        case HCI_EVENT_META_GAP: {
            if (hci_event_gap_meta_get_subevent_code(packet) != GAP_SUBEVENT_LE_CONNECTION_COMPLETE) break;
            btstack_run_loop_remove_timer(&connect_timer);   // connect resolved, no timeout needed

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

// ---------------- TEMP: display test pattern (replace with game_draw) ----------------

// 8 vertical colour bars: black, blue, green, cyan, red, magenta, yellow, white.
// If the colours come out in a different order, the RGB332 bit layout in display.h is off.
// To use it: in the main loop, call draw_test_pattern(display_back_buffer()) instead of game_draw().
static void __unused draw_test_pattern(uint8_t *fb)
{
    for (int y = 0; y < DISPLAY_HEIGHT; y++) {
        for (int x = 0; x < DISPLAY_WIDTH; x++) {
            int bar = x / (DISPLAY_WIDTH / 8);
            fb[y * DISPLAY_WIDTH + x] = RGB332((bar & 4) ? 255 : 0, (bar & 2) ? 255 : 0, (bar & 1) ? 255 : 0);
        }
    }
}

// ---------------- TEMP: draw benchmark ----------------

// Times each kind of drawing once, into the back buffer, and prints microseconds.
// Runs at boot with the display IRQ already going, so the numbers match the real game.
static void bench_draw(void)
{
    uint8_t *fb = display_back_buffer();
    gfx_begin(fb);
    uint32_t t;
#define BENCH(label, code) do { t = time_us_32(); code; \
        printf("  %-34s %7lu us\n", label, (unsigned long)(time_us_32() - t)); } while (0)

    display_debug();                         // TEMP: measured clocks + HSTX/DMA state
    printf("draw benchmark (budget for a whole frame: 16667 us):\n");
    BENCH("memset 76.8 KB in RAM (gfx_clear)",  gfx_clear(0));
    BENCH("background copy from flash",         stage_draw(STAGE_ATRIUM, 0, NULL));
    BENCH("background copy again (cache warm)", stage_draw(STAGE_ATRIUM, 0, NULL));
    BENCH("background + dim LUT",               stage_draw(STAGE_ATRIUM, 0, art_lut_dim(2)));
    BENCH("one fighter at 4x",                  art_draw_fighter(160, 200, 0, ANIM_IDLE, false, FIGHTER_NORMAL, COL_OUTLINE, 4));
    BENCH("one fighter at 1x",                  art_draw_fighter(160, 200, 0, ANIM_IDLE, false, FIGHTER_NORMAL, COL_OUTLINE, 1));
    BENCH("16 chars of text, scale 2",          gfx_text(10, 10, "PRESS ANY BUTTON", COL_WHITE, 2));
    BENCH("whole game_draw (title screen)",     game_draw(fb));
    BENCH("whole game_draw again",              game_draw(fb));
#undef BENCH
}

// ---------------- main ----------------

int main(void)
{
    // ---- TEMP: pin continuity test. Set to 0 (or delete) when done. ----
    // Drives TEST_PIN high and stops, so nothing below runs.
#if 0
    #define TEST_PIN 21                       // GP21 = physical pin 27. LED: pin 27 -> 220-330 ohm -> LED long leg, short leg -> GND
    gpio_init(TEST_PIN);
    gpio_set_dir(TEST_PIN, GPIO_OUT);
    gpio_put(TEST_PIN, 1);                    // 3.3 V on TEST_PIN
    while (true) { tight_loop_contents(); }   // stop here
#endif
    // ---------------------------------------------------------------------

    // 126 MHz -> HSTX 252 Mbps -> exact 640x480 @ 60 Hz. Must come first:
    // UART baud and the radio's SPI timing are calculated from this clock.
    set_sys_clock_khz(126000, true);

    stdio_init_all();   // console prints over USB serial (see console/CMakeLists.txt)
    for (int i = 0; i < 200 && !stdio_usb_connected(); i++) sleep_ms(10);  // wait up to 2 s for the serial monitor

    printf("\nKardium Arcade console booting\n");

    sound_init();       // buzzers on GP20/21/22/26/27, played from a 2 ms timer in the background

    // DVI output runs on core 1 (its DMA IRQ has that core to itself, see display.c).
    // Start it BEFORE the radio: once BTstack runs it may write flash at any time, and core 1
    // must already be running from RAM by then.
    display_init();
    printf("display running on core 1\n");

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

    // TEMP experiment: 1 = Bluetooth never turns on (no scanning, no controllers).
    // Compare the "draw" time printed below with it 1 and 0 to see if BLE scanning is what slows drawing.
#define TEST_BLE_OFF 0
#if !TEST_BLE_OFF
    hci_power_control(HCI_POWER_ON);
#else
    printf("TEST: Bluetooth left off\n");
#endif

    printf("radio started, entering game loop\n");

    // Game loop. BTstack (radio) and the display IRQ keep running in the background.
    game_init();
    uint32_t frame = 0;
    uint32_t t_update = 0, t_draw = 0, t_swap = 0, n = 0;   // TEMP: profiling, microseconds
    uint32_t last_us = time_us_32(), last_frames = 0, last_irq = 0;
    while (true) {
        uint32_t t0 = time_us_32();
        game_update();                       // reads both controllers via console_get_input()
        uint32_t t1 = time_us_32();
        game_draw(display_back_buffer());    // draws the whole frame into the back buffer
        uint32_t t2 = time_us_32();
        display_swap();                      // waits for vblank, shows it -> 60 fps
        uint32_t t3 = time_us_32();
        t_update += t1 - t0;  t_draw += t2 - t1;  t_swap += t3 - t2;  n++;

        // TEMP heartbeat: beep now, then every 600 frames (10 s at 60 fps).
        // Steady beeps = game loop + display timing running. See SOUND_HEARTBEAT in sound.c.
        if (frame % 600 == 0) sound_heartbeat();

        // TEMP: once per 60 frames, print average time per frame for each part.
        // At 60 fps: update + draw must be under 16667 us; swap = time left waiting for vblank.
        if (frame % 60 == 0) {
            printf("[%7lu ms] frame %lu  update %lu us  draw %lu us  swap-wait %lu us\n",
                   (unsigned long)to_ms_since_boot(get_absolute_time()), (unsigned long)frame,
                   (unsigned long)(t_update / n), (unsigned long)(t_draw / n), (unsigned long)(t_swap / n));
            t_update = t_draw = t_swap = n = 0;

            // Display health: scanout should be 60 Hz, and the IRQ should use a small % of the CPU
            uint32_t now_us = time_us_32(), frames, irq_us;
            display_stats(&frames, &irq_us);
            uint32_t span = now_us - last_us;
            printf("           display %lu.%lu Hz   display IRQ uses %lu%% of core 1\n",
                   (unsigned long)((frames - last_frames) * 1000000ull / span),
                   (unsigned long)((frames - last_frames) * 10000000ull / span % 10),
                   (unsigned long)((irq_us - last_irq) * 100ull / span));
            last_us = now_us;  last_frames = frames;  last_irq = irq_us;
        }
        if (frame % 600 == 300) bench_draw();   // TEMP: draw benchmark every 10 s (first one ~5 s after boot)
        frame++;
    }
}
