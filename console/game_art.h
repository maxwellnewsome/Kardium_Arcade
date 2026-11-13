// console/game_art.h
// Character roster and fighter sprites. Placeholder art: swap the sprite rows and
// palettes in game_art.c without touching game logic.

#pragma once
#include <stdbool.h>
#include <stdint.h>

#define NUM_CHARACTERS 4

// Sprite size in pixels (at scale 1). Gameplay hitboxes live in game_internal.h.
#define FIGHTER_SPR_W 16
#define FIGHTER_SPR_H 20
// Where the blaster muzzle sits in the (right-facing) sprite, for spawning bullets
#define FIGHTER_MUZZLE_X 16
#define FIGHTER_MUZZLE_Y 8

typedef enum {
    POSE_STAND,
    POSE_RUN1,
    POSE_RUN2,
    POSE_JUMP,
    NUM_POSES,
} pose_t;

typedef enum {
    FIGHTER_NORMAL,  // regular colors
    FIGHTER_FLASH,   // solid white (just got hit)
    FIGHTER_DIM,     // grey (knocked out)
} fighter_tint_t;

typedef struct {
    const char *name;    // short, shown on HUD
    const char *title;   // one-line description on the select screen
} character_info_t;

extern const character_info_t g_characters[NUM_CHARACTERS];

// Draw a fighter with its top-left at (x, y). facing_left mirrors the sprite.
// alt picks the second palette (used for player 2 in a mirror match).
void art_draw_fighter(int x, int y, int character, bool alt, pose_t pose,
                      bool facing_left, int scale, fighter_tint_t tint);
