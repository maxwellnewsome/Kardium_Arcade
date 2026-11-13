// console/game_stages.c
// Stage drawing: copy the pre-rendered background, plus a little live weather.
// Layout data (g_stages) and the pixels live in game_assets_data.c.

#include <stddef.h>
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

void stage_draw(int stage, uint32_t frame, const uint8_t *lut)
{
    if (stage < 0 || stage >= NUM_STAGES) stage = 0;
    gfx_image(g_stage_bg[stage], lut);
    if (stage == STAGE_SKI_LODGE && !lut) draw_snow(frame);
}

void stage_draw_thumbnail(int stage, int x, int y, const uint8_t *lut)
{
    if (stage < 0 || stage >= NUM_STAGES) stage = 0;
    const sprite_t thumb = { STAGE_THUMB_W, STAGE_THUMB_H, 0, 0, 0, g_stage_thumb[stage] };
    gfx_blit(x, y, &thumb, false, 1, lut);
}
