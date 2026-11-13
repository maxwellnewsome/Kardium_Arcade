// console/game_stages.h
// Stage layouts (gameplay data) and stage drawing (placeholder art).

#pragma once
#include <stdbool.h>
#include <stdint.h>

#define NUM_STAGES      3
#define MAX_PLATFORMS   8
#define STAGE_FLOOR_Y   216   // top of the solid floor every stage has
#define PLATFORM_THICK  7     // drawn thickness of a floating platform

typedef struct {
    int16_t x, y, w;  // y = walkable top surface, in pixels
    bool    solid;    // true: floor, can't drop through. false: one-way platform
} platform_t;

typedef struct {
    const char      *name;
    const char      *tagline;
    platform_t       plats[MAX_PLATFORMS];
    uint8_t          num_plats;
    int16_t          spawn_x[2];  // player hitbox left edge; both spawn on the floor
} stage_t;

extern const stage_t g_stages[NUM_STAGES];

void stage_draw(int stage, uint32_t frame);                // full-screen background + platforms
void stage_draw_thumbnail(int stage, int x, int y);       // 80x60 preview (quarter scale)
