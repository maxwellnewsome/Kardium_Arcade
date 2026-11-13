// console/game_assets.h
// Pixel art generated from console/assets/ref/ by console/assets/build_assets.py.
// The data itself lives in game_assets_data.c (const, so it stays in flash).
//
// Every pixel is one RGB332 byte, like the framebuffer. Sprites use SPR_TRANSPARENT
// for empty pixels; backgrounds are full 320x240 images with no transparency.

#pragma once
#include <stdint.h>

#define NUM_CHARACTERS   4
#define SPR_TRANSPARENT  0xE3

typedef struct {
    uint8_t        w, h;
    int8_t         ax;       // fighter frames: body center column (feet anchor x)
    int8_t         mx, my;   // fighter frames: muzzle point, where projectiles spawn
    const uint8_t *px;       // w * h bytes, row-major
} sprite_t;

typedef enum {
    ANIM_IDLE,
    ANIM_RUN1,
    ANIM_RUN2,
    ANIM_JUMP_UP,
    ANIM_JUMP_DOWN,
    ANIM_SHOOT,
    NUM_ANIMS,
} anim_t;

typedef struct {
    sprite_t frames[NUM_ANIMS];  // all face right; bottom row is the feet
    sprite_t portrait;           // 40x40 headshot, opaque
    sprite_t face;               // 20x20 headshot for the HUD, opaque
    sprite_t item;               // held weapon icon
    sprite_t projectile;         // flies to the right; mirror for left
} character_art_t;

extern const character_art_t g_char_art[NUM_CHARACTERS];
extern const sprite_t        g_spr_muzzle_flash;
extern const sprite_t        g_spr_logo;          // Kardium wordmark

#define STAGE_THUMB_W 80
#define STAGE_THUMB_H 60
extern const uint8_t *const g_stage_bg[];          // NUM_STAGES x (320 * 240)
extern const uint8_t *const g_stage_thumb[];       // NUM_STAGES x (80 * 60)
