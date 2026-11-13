// console/game_stages.h
// Stage layouts and drawing. The layouts (g_stages) are generated together with the
// background art by console/assets/build_assets.py, so platforms always match the
// picture; edit the PLATFORMS lists in console/assets/stage_art.py, then rerun it.

#pragma once
#include <stdbool.h>
#include <stdint.h>

#define NUM_STAGES      3
#define MAX_PLATFORMS   10

enum { STAGE_ATRIUM, STAGE_ARCADE, STAGE_SKI_LODGE };

typedef struct {
    int16_t x, y, w;  // y = walkable top surface, in pixels
    bool    solid;    // true: floor, can't drop through. false: one-way platform
} platform_t;

typedef struct {
    const char *name;
    const char *tagline;
    platform_t  plats[MAX_PLATFORMS];   // plats[0] is always the solid floor
    uint8_t     num_plats;
    int16_t     spawn_x[2];             // feet x of each player's spawn on the floor
} stage_t;

extern const stage_t g_stages[NUM_STAGES];

// Full-screen background. lut (or NULL) remaps colors, e.g. dimmed for menus.
void stage_draw(int stage, uint32_t frame, const uint8_t *lut);
void stage_draw_thumbnail(int stage, int x, int y, const uint8_t *lut);   // 80x60 preview
