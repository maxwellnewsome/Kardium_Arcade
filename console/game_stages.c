// console/game_stages.c
// Stage drawing: copy the pre-rendered background, plus a little live weather.
// Layout data (g_stages) and the pixels live in game_assets_data.c.

#include <stddef.h>
#include <string.h>
#include "display.h"
#include "game_assets.h"
#include "game_colors.h"
#include "game_gfx.h"
#include "game_stages.h"

#define NUM_FLAKES 48

// Falling snow for the ski lodge. Stateless: each flake's position is a function of
// the frame number, so there's nothing to reset between rounds.
static void draw_snow(uint32_t frame)
{
    for (uint32_t i = 0; i < NUM_FLAKES; i++) {
        uint32_t h = (i + 1) * 2654435761u;
        uint32_t speed = 1 + (h >> 28) % 3;                    // px per 2 frames
        int y = (int)((h >> 8) % DISPLAY_HEIGHT + frame * speed / 2) % DISPLAY_HEIGHT;
        int sway = (int)((frame / 16 + i) % 4);
        int x = (int)((h >> 16) % DISPLAY_WIDTH) + (sway == 3 ? 1 : sway);
        gfx_pixel(x, y, COL_SNOW);
        if (speed == 3) gfx_pixel(x + 1, y, COL_SNOW);         // near flakes are bigger
    }
}

// The background never changes, so keep the last one drawn (stage + color remap) in RAM.
// Re-drawing it from flash (and through the LUT) every frame took most of the frame time;
// copying it from RAM is a plain memcpy. Costs 76.8 KB of RAM.
static uint8_t bg_cache[DISPLAY_WIDTH * DISPLAY_HEIGHT];
static int            bg_cache_stage = -1;
static const uint8_t *bg_cache_lut   = NULL;

void stage_draw(int stage, uint32_t frame, const uint8_t *lut)
{
    if (stage < 0 || stage >= NUM_STAGES) stage = 0;
    if (stage != bg_cache_stage || lut != bg_cache_lut) {   // first frame of a new screen: build it once
        uint8_t *screen = gfx_set_target(bg_cache);
        gfx_image(g_stage_bg[stage], lut);
        gfx_set_target(screen);
        bg_cache_stage = stage;
        bg_cache_lut   = lut;
    }
    gfx_image(bg_cache, NULL);                               // RAM -> framebuffer copy
    if (stage == STAGE_SKI_LODGE && !lut) draw_snow(frame);
}

void stage_draw_thumbnail(int stage, int x, int y, const uint8_t *lut)
{
    if (stage < 0 || stage >= NUM_STAGES) stage = 0;
    const sprite_t thumb = { STAGE_THUMB_W, STAGE_THUMB_H, 0, 0, 0, g_stage_thumb[stage] };
    gfx_blit(x, y, &thumb, false, 1, lut);
}
