// console/game_art.h
// The character roster and how fighters are drawn. Pixels come from game_assets.h.

#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "game_assets.h"

typedef enum {
    FIGHTER_NORMAL,  // regular colors
    FIGHTER_FLASH,   // solid white (just got hit)
    FIGHTER_DIM,     // grey (knocked out)
} fighter_tint_t;

typedef struct {
    const char *name;     // shown on HUD and menus
    const char *weapon;   // what they throw
} character_info_t;

extern const character_info_t g_characters[NUM_CHARACTERS];

void art_init(void);                     // builds the color lookup tables below
const uint8_t *art_lut_grey(void);       // color -> grey of the same brightness
const uint8_t *art_lut_dim(int level);   // color -> darker; level 1 (slight) .. 3 (very dark)

// Draw a fighter standing with its feet at (feet_x, feet_y). Every frame faces right;
// facing_left mirrors it. outline is the border color around the silhouette (one sprite
// pixel thick). scale 1 in the fight; menus draw the same pixel sprite bigger.
void art_draw_fighter(int feet_x, int feet_y, int character, anim_t anim,
                      bool facing_left, fighter_tint_t tint, uint8_t outline, int scale);
