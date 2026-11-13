// console/game_art.c
// Roster names and fighter drawing. Character order matches the reference sheets:
// 0 Makar, 1 Ryan, 2 Max, 3 Emma.

#include <stddef.h>
#include "game_art.h"
#include "game_colors.h"
#include "game_gfx.h"

const character_info_t g_characters[NUM_CHARACTERS] = {
    { "MAKAR", "BUTTER TARTS" },
    { "RYAN",  "DUCK BLASTER" },
    { "MAX",   "JOY-CON TOSS" },
    { "EMMA",  "MANGO SLUSH"  },
};

// 256-entry color remaps, built once at startup (1 KB of RAM)
static uint8_t lut_grey[256];
static uint8_t lut_dim[3][256];

void art_init(void)
{
    for (int c = 0; c < 256; c++) {
        int r = (c >> 5) & 7, g = (c >> 2) & 7, b = c & 3;
        // brightness on a 0..7 scale (blue has only 2 bits, so stretch it to 0..7)
        int lum = (r * 3 + g * 4 + b * 7 / 3) / 8;
        lut_grey[c] = (uint8_t)((lum << 5) | (lum << 2) | (lum >> 1));
        for (int lvl = 0; lvl < 3; lvl++) {
            int keep = 3 - lvl;                         // 3/4, 2/4, 1/4 of the brightness
            // round, not floor: blue only has 4 levels and would vanish first (yellow cast)
            lut_dim[lvl][c] = (uint8_t)((((r * keep + 2) / 4) << 5) | (((g * keep + 2) / 4) << 2) | ((b * keep + 2) / 4));
        }
    }
}

const uint8_t *art_lut_grey(void) { return lut_grey; }

const uint8_t *art_lut_dim(int level)
{
    if (level < 1) level = 1;
    if (level > 3) level = 3;
    return lut_dim[level - 1];
}

void art_draw_fighter(int feet_x, int feet_y, int character, anim_t anim,
                      bool facing_left, fighter_tint_t tint, uint8_t outline, int scale)
{
    if (character < 0 || character >= NUM_CHARACTERS) character = 0;
    if (anim >= NUM_ANIMS) anim = ANIM_IDLE;

    const sprite_t *s = &g_char_art[character].frames[anim];
    // Anchor the body center (ax) on feet_x; mirrored frames mirror the anchor too
    int x = feet_x - (facing_left ? (s->w - 1 - s->ax) : s->ax) * scale;
    int y = feet_y - s->h * scale;

    gfx_blit_solid(x - scale, y, s, facing_left, scale, outline);
    gfx_blit_solid(x + scale, y, s, facing_left, scale, outline);
    gfx_blit_solid(x, y - scale, s, facing_left, scale, outline);
    gfx_blit_solid(x, y + scale, s, facing_left, scale, outline);

    if (tint == FIGHTER_FLASH) gfx_blit_solid(x, y, s, facing_left, scale, COL_WHITE);
    else gfx_blit(x, y, s, facing_left, scale, tint == FIGHTER_DIM ? lut_grey : NULL);
}
