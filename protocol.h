// protocol.h
// The contract between controllers and console. Both programs include this file,
// so anything both sides must agree on lives here.
//
// controller.gatt can't #include this (Python reads it, not the C compiler).
// If you change a UUID here, change it in controller/controller.gatt too.

#pragma once
#include <stdint.h>

// ---------------- Advert name ----------------
// Controllers advertise as KA_NAME_PREFIX + player number, e.g. "KA-P1".
// The console reads the digit to pick the player slot.
#define KA_NAME_PREFIX     "KA-P"
#define KA_NAME_PREFIX_LEN 4
#define KA_MAX_PLAYERS     2

// ---------------- UUIDs (normal/big-endian order, same as controller.gatt) ----------------
// Service:                           dfe606ff-d357-4294-8ab3-9a76254dfeec
#define KA_SERVICE_UUID { 0xDF,0xE6,0x06,0xFF, 0xD3,0x57, 0x42,0x94, 0x8A,0xB3, 0x9A,0x76,0x25,0x4D,0xFE,0xEC }
// Input  (controller -> console):    dfe607ff-d357-4294-8ab3-9a76254dfeec
#define KA_INPUT_UUID   { 0xDF,0xE6,0x07,0xFF, 0xD3,0x57, 0x42,0x94, 0x8A,0xB3, 0x9A,0x76,0x25,0x4D,0xFE,0xEC }
// Output (console -> controller):    dfe608ff-d357-4294-8ab3-9a76254dfeec
#define KA_OUTPUT_UUID  { 0xDF,0xE6,0x08,0xFF, 0xD3,0x57, 0x42,0x94, 0x8A,0xB3, 0x9A,0x76,0x25,0x4D,0xFE,0xEC }

// ---------------- Button bits ----------------
// Bit i = INPUT_PINS[i] in controller/buttons.c (left, right, jump, crouch, shoot).
enum {
    BTN_LEFT   = 1u << 0,
    BTN_RIGHT  = 1u << 1,
    BTN_JUMP   = 1u << 2,
    BTN_CROUCH = 1u << 3,
    BTN_SHOOT  = 1u << 4,
};

// ---------------- Packets ----------------
// Controller -> console. Both sides use this exact struct, so the bytes line up.
typedef struct __attribute__((packed)) {
    uint8_t buttons;   // OR of BTN_* bits currently held
} Controller_input_t;  // 1 byte

// Console -> controller.
typedef struct __attribute__((packed)) {
    uint8_t led;       // 1 = onboard LED on ("you're connected")
} Controller_output_t;
